#include "page_ha_calendar_runtime.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstring>
#include <new>

namespace espcontrol::pages {
namespace {
constexpr size_t PER_CARD = ha_calendar::MAX_ENTITIES_PER_CARD;
constexpr uint8_t NO_SOURCE = UINT8_MAX;
static_assert(PageHaCalendarRuntime::MAX_SOURCES < NO_SOURCE);
struct Depth {
  size_t& depth;
  explicit Depth(size_t& value) : depth(value) { ++depth; }
  ~Depth() { --depth; }
};
struct Preparing {
  bool& value;
  explicit Preparing(bool& v) : value(v) { value = true; }
  ~Preparing() { value = false; }
};
bool same(PageHaCalendarToken a, PageHaCalendarToken b) {
  return a.request && a.request == b.request && a.configuration == b.configuration &&
         a.connection == b.connection && a.source == b.source;
}
bool due(uint32_t now, uint32_t when) { return static_cast<int32_t>(now - when) >= 0; }
}  // namespace

bool PageHaCalendarRuntime::supported(const PageStore& store, CardId id) {
  const auto* card = store.card(id);
  return card && store.field(*card, CardField::TYPE) == "ha_calendar";
}
PageHaCalendarRuntime::~PageHaCalendarRuntime() {
  assert(depth_ == 0);
  discard_prepared();
  retire_active();
  if (cancel_.request) {
    const auto token = cancel_;
    cancel_ = {};
    requests_.cancel(this, token);
  }
  collect();
}
void PageHaCalendarRuntime::release(int index) {
  if (index < 0) return;
  auto& slot = slots_[index];
  if (slot.arena) {
    for (size_t i = 0; i < slot.count; ++i) slot.sources[i].~Source();
    allocator_.release(slot.arena, slot.bytes);
  }
  slot = {};
}
void PageHaCalendarRuntime::collect() {
  if (depth_ == 0)
    for (int i = 0; i < 2; ++i)
      if (retired_[i]) {
        retired_[i] = false;
        release(i);
      }
}
bool PageHaCalendarRuntime::prepare(const PageStore& store) {
  if (preparing_ || !store.source_document()) return false;
  Preparing guard(preparing_);
  collect();
  discard_prepared();
  int free = -1;
  for (int i = 0; i < 2; ++i)
    if (i != active_ && !retired_[i]) {
      free = i;
      break;
    }
  if (free < 0) return false;
  // Distinct entities across navigable Calendar cards. Extra calendars beyond
  // MAX_SOURCES are skipped: their cards still render from entity state.
  std::array<std::string_view, MAX_SOURCES> entities{};
  std::array<CardId, MAX_SOURCES> owners{};
  size_t count = 0, names = 0;
  bool any_card = false;
  for (PageId id = 0; id < store.page_count(); ++id) {
    const auto* page = store.page(id);
    if (!page->navigable) continue;
    for (CardId card : page->runtime_cards()) {
      if (!supported(store, card)) continue;
      any_card = true;
      ha_calendar::for_each_entity(store.field(*store.card(card), CardField::ENTITY), [&](std::string_view entity) {
        for (size_t i = 0; i < count; ++i)
          if (entities[i] == entity) return;
        if (count == entities.size()) return;
        owners[count] = card;
        entities[count++] = entity;
        names += entity.size() + 1;
      });
    }
  }
  const size_t records = count * sizeof(Source);
  const size_t mapping = any_card && count ? static_cast<size_t>(store.card_count()) * PER_CARD : 0;
  const size_t bytes = records + mapping + names;
  void* memory = bytes ? allocator_.allocate(bytes) : nullptr;
  if (bytes && !memory) return false;
  auto& slot = slots_[free];
  slot = {memory, static_cast<Source*>(memory), bytes, count, store.generation()};
  slot.cards = mapping ? static_cast<uint8_t*>(memory) + records : nullptr;
  slot.card_count = mapping ? store.card_count() : 0;
  if (mapping) std::memset(slot.cards, NO_SOURCE, mapping);
  char* text = bytes ? static_cast<char*>(memory) + records + mapping : nullptr;
  for (size_t i = 0; i < count; ++i) {
    auto* source = new (slot.sources + i) Source{};
    std::memcpy(text, entities[i].data(), entities[i].size());
    text[entities[i].size()] = '\0';
    source->entity = {text, entities[i].size()};
    source->card = owners[i];
    text += entities[i].size() + 1;
    // Keep the last known events across a configuration change.
    if (active_ >= 0)
      for (size_t old = 0; old < slots_[active_].count; ++old) {
        const auto& previous = slots_[active_].sources[old];
        if (previous.entity != source->entity) continue;
        std::memcpy(source->events, previous.events, sizeof(source->events));
        source->event_count = previous.event_count;
        source->done = previous.done;
        break;
      }
  }
  if (mapping)
    for (PageId id = 0; id < store.page_count(); ++id) {
      const auto* page = store.page(id);
      if (!page->navigable) continue;
      for (CardId card : page->runtime_cards()) {
        if (!supported(store, card) || card >= slot.card_count) continue;
        uint8_t* map = slot.cards + static_cast<size_t>(card) * PER_CARD;
        size_t used = 0;
        ha_calendar::for_each_entity(store.field(*store.card(card), CardField::ENTITY), [&](std::string_view entity) {
          for (size_t source = 0; source < count; ++source)
            if (slot.sources[source].entity == entity) {
              for (size_t i = 0; i < used; ++i)
                if (map[i] == source) return;
              map[used++] = static_cast<uint8_t>(source);
              return;
            }
        });
      }
    }
  staged_ = free;
  size_t retained = 0;
  for (const auto& s : slots_) retained += s.bytes;
  memory_.peak_bytes = std::max(memory_.peak_bytes, retained);
  return true;
}
void PageHaCalendarRuntime::discard_prepared() {
  if (staged_ >= 0) {
    const auto old = staged_;
    staged_ = -1;
    release(old);
  }
}
void PageHaCalendarRuntime::invalidate_pending() {
  if (pending_.request) {
    assert(cancel_.request == 0);
    cancel_ = pending_;
    pending_ = {};
  }
}
void PageHaCalendarRuntime::activate_prepared(const PageStore& store) {
  if (staged_ < 0 || !page_prepared_generation_matches(slots_[staged_].generation, store.generation())) return;
  invalidate_pending();
  if (active_ >= 0) retired_[active_] = true;
  active_ = staged_;
  slots_[active_].generation = store.generation();
  staged_ = -1;
  connected_ = requests_.connected();
  connection_ = requests_.connection_generation();
  ready_at_ = requests_.now_ms() + READY_DELAY_MS;
  day_end_ = 0;
  auto& slot = slots_[active_];
  for (size_t i = 0; i < slot.count; ++i) {
    auto& source = slot.sources[i];
    source.due = requests_.now_ms();
    source.wanted = true;
    source.loading = false;
    source.failed = false;
    source.state = states_ && source.card != NO_CARD ? states_->revision({slot.generation, source.card}, source.entity)
                                                     : 0;
  }
  ++revision_;
  collect();
}
void PageHaCalendarRuntime::retire_active() {
  if (active_ < 0) return;
  invalidate_pending();
  retired_[active_] = true;
  active_ = -1;
  ++revision_;
  collect();
}
bool PageHaCalendarRuntime::current(PageHaCalendarToken token) const {
  return same(token, pending_) && active_ >= 0 && slots_[active_].generation == token.configuration &&
         token.source < slots_[active_].count && requests_.connected() &&
         requests_.connection_generation() == token.connection;
}
void PageHaCalendarRuntime::mark_all_due() {
  if (active_ < 0) return;
  for (size_t i = 0; i < slots_[active_].count; ++i) {
    auto& source = slots_[active_].sources[i];
    source.wanted = true;
    source.due = requests_.now_ms();
  }
}
void PageHaCalendarRuntime::synchronize() {
  const auto connection = requests_.connection_generation();
  const bool connected = requests_.connected();
  if (connection == connection_ && connected == connected_) return;
  invalidate_pending();
  connection_ = connection;
  connected_ = connected;
  ready_at_ = requests_.now_ms() + READY_DELAY_MS;
  if (active_ >= 0)
    for (size_t i = 0; i < slots_[active_].count; ++i) slots_[active_].sources[i].loading = false;
  mark_all_due();
  ++revision_;
}
void PageHaCalendarRuntime::fail(PageHaCalendarToken token, bool timeout) {
  if (!current(token)) return;
  pending_ = {};
  auto& source = slots_[active_].sources[token.source];
  source.loading = false;
  source.failed = true;
  if (!source.wanted) source.due = requests_.now_ms() + RETRY_MS;
  source.wanted = true;
  ++memory_.failures;
  if (timeout) ++memory_.timeouts;
  ++revision_;
}
void PageHaCalendarRuntime::receive(void* owner, PageHaCalendarToken token, std::string_view payload, bool success) {
  static_cast<PageHaCalendarRuntime*>(owner)->accept(token, payload, success);
}
void PageHaCalendarRuntime::accept(PageHaCalendarToken token, std::string_view payload, bool success) {
  Depth guard(depth_);
  if (!current(token)) {
    ++memory_.stale_responses;
    return;
  }
  if (requests_.now_ms() - started_ >= TIMEOUT_MS) {
    fail(token, true);
    return;
  }
  if (!success || payload.size() > ha_calendar::RESPONSE_MAX_LEN) {
    fail(token);
    return;
  }
  auto& source = slots_[active_].sources[token.source];
  source.event_count =
      static_cast<uint8_t>(ha_calendar::parse_events(payload, source.events, EVENTS_PER_SOURCE));
  ha_calendar::sort_events(source.events, source.event_count);
  source.loading = false;
  source.failed = false;
  source.done = true;
  // A state change during the request already asked for a follow-up poll.
  if (!source.wanted) source.due = requests_.now_ms() + REFRESH_MS;
  source.wanted = true;
  pending_ = {};
  ++memory_.completed;
  ++revision_;
}
void PageHaCalendarRuntime::refresh(ConfigurationHandle card) {
  const auto* map = card_sources(card);
  if (!map) return;
  for (size_t i = 0; i < PER_CARD && map[i] != NO_SOURCE; ++i) {
    auto& source = slots_[active_].sources[map[i]];
    source.wanted = true;
    source.due = requests_.now_ms();
  }
}
void PageHaCalendarRuntime::loop(bool allow_new_requests) {
  if (depth_ > 0) return;
  collect();
  {
    Depth guard(depth_);
    synchronize();
    if (cancel_.request) {
      const auto token = cancel_;
      cancel_ = {};
      ++memory_.cancellations;
      requests_.cancel(this, token);
    }
    if (pending_.request && requests_.now_ms() - started_ >= TIMEOUT_MS) {
      const auto token = pending_;
      fail(token, true);
      cancel_ = token;
    }
    if (active_ >= 0) {
      auto& slot = slots_[active_];
      const int64_t now = requests_.epoch();
      if (ha_calendar::epoch_valid(now)) {
        // Countdowns advance every 30 seconds without any HA traffic.
        const int64_t tick = now / TICK_SECONDS;
        if (tick != tick_) {
          tick_ = tick;
          ++revision_;
          // A new local day, or a local timezone change (for example the Home
          // Assistant timezone being applied after boot), needs a fresh window.
          const time_t day_end = ha_calendar::tomorrow_midnight(static_cast<time_t>(now));
          if (day_end_ == 0) {
            day_end_ = day_end;
          } else if (day_end != 0 && day_end != day_end_) {
            day_end_ = day_end;
            mark_all_due();
          }
        }
      }
      // An entity state change (event started, ended or moved) re-polls it.
      if (states_)
        for (size_t i = 0; i < slot.count; ++i) {
          auto& source = slot.sources[i];
          if (source.card == NO_CARD) continue;
          const auto stamp = states_->revision({slot.generation, source.card}, source.entity);
          if (stamp == source.state) continue;
          source.state = stamp;
          source.wanted = true;
          source.due = requests_.now_ms();
        }
    }
    if (!allow_new_requests || active_ < 0 || !connected_ || pending_.request || cancel_.request ||
        next_request_ == 0 || !due(requests_.now_ms(), ready_at_) ||
        !ha_calendar::epoch_valid(requests_.epoch()))
      return;
    for (size_t i = 0; i < slots_[active_].count; ++i) {
      auto& source = slots_[active_].sources[i];
      if (!source.wanted || !due(requests_.now_ms(), source.due)) continue;
      const PageHaCalendarToken token{slots_[active_].generation, connection_, next_request_++,
                                      static_cast<uint8_t>(i)};
      pending_ = token;
      started_ = requests_.now_ms();
      source.loading = true;
      source.wanted = false;
      ++memory_.requests;
      ++revision_;
      if (!requests_.start(this, token, source.entity, receive) && current(token)) fail(token);
      break;
    }
  }
  collect();
}
const uint8_t* PageHaCalendarRuntime::card_sources(ConfigurationHandle card) const {
  if (active_ < 0 || slots_[active_].generation != card.generation) return nullptr;
  const auto& slot = slots_[active_];
  if (!slot.cards || card.index >= slot.card_count) return nullptr;
  const uint8_t* map = slot.cards + static_cast<size_t>(card.index) * PER_CARD;
  return map[0] == NO_SOURCE ? nullptr : map;
}
bool PageHaCalendarRuntime::snapshot(ConfigurationHandle card, PageHaCalendarSnapshot& output) const {
  output = {};
  output.now = requests_.epoch();
  const auto* map = card_sources(card);
  if (!map) return false;
  const auto& slot = slots_[active_];
  const bool connected = requests_.connected() && requests_.connection_generation() == connection_;
  output.connected = connected;
  ha_calendar::PollSummary summary;
  bool done = true;
  for (size_t i = 0; i < PER_CARD && map[i] != NO_SOURCE; ++i) {
    const auto& source = slot.sources[map[i]];
    done &= source.done;
    output.loading |= source.loading && connected;
    output.failed |= source.failed;
    ha_calendar::fold_summary(summary, source.events, source.event_count, static_cast<time_t>(output.now));
  }
  output.fetch_done = done;
  output.next_valid = summary.next_valid;
  output.next_start = summary.next_start;
  if (summary.next_valid) {
    const size_t size = std::min(summary.next_title.size(), ha_calendar::TITLE_MAX_LEN);
    std::memcpy(output.next_title, summary.next_title.data(), size);
    output.next_title[size] = '\0';
  }
  output.active_valid = summary.active_valid;
  output.active_start = summary.active_start;
  output.active_end = summary.active_end;
  return true;
}
size_t PageHaCalendarRuntime::events(ConfigurationHandle card, ha_calendar::Event* output, size_t capacity) const {
  const auto* map = card_sources(card);
  if (!map || !output) return 0;
  capacity = std::min(capacity, MAX_MERGED_EVENTS);
  size_t count = 0;
  const auto& slot = slots_[active_];
  const int64_t now = requests_.epoch();
  const bool skip_ended = ha_calendar::epoch_valid(now);
  // Keep the earliest not-yet-ended events across every source of the card,
  // in start order, so later calendars are not dropped once the output fills.
  for (size_t i = 0; i < PER_CARD && map[i] != NO_SOURCE; ++i) {
    const auto& source = slot.sources[map[i]];
    for (size_t e = 0; e < source.event_count; ++e) {
      const auto& event = source.events[e];
      if (skip_ended && event.end > 0 && event.end <= now) continue;
      if (count == capacity && (capacity == 0 || event.start >= output[count - 1].start)) continue;
      size_t at = count < capacity ? count++ : capacity - 1;
      while (at > 0 && output[at - 1].start > event.start) {
        output[at] = output[at - 1];
        --at;
      }
      output[at] = event;
    }
  }
  return count;
}
PageHaCalendarMemory PageHaCalendarRuntime::memory() const {
  auto result = memory_;
  if (active_ >= 0) {
    result.active_bytes = slots_[active_].bytes;
    result.sources = slots_[active_].count;
  }
  if (staged_ >= 0) result.staged_bytes = slots_[staged_].bytes;
  for (int i = 0; i < 2; ++i)
    if (retired_[i]) result.retired_bytes += slots_[i].bytes;
  result.pending = pending_.request ? 1 : 0;
  return result;
}
}  // namespace espcontrol::pages

#include "page_ha_calendar_runtime.h"

#include <array>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

#include "panel_config_document.h"
using namespace espcontrol;
using namespace espcontrol::pages;
using namespace espcontrol::configuration;
static size_t cpp_allocations = 0;
void* operator new(size_t size) {
  ++cpp_allocations;
  if (void* p = std::malloc(size ? size : 1)) return p;
  std::abort();
}
void* operator new[](size_t size) { return ::operator new(size); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }
namespace {
constexpr int64_t T = 1800000000;  // 2027-01-15 08:00:00 UTC
struct Arena : PageArenaAllocator {
  std::unordered_map<void*, size_t> live;
  size_t allocations = 0;
  bool fail = false;
  void* allocate(size_t size) override {
    ++allocations;
    if (fail) return nullptr;
    void* p = std::malloc(size);
    assert(p);
    live[p] = size;
    return p;
  }
  void release(void* p, size_t size) override {
    assert(live.at(p) == size);
    live.erase(p);
    std::free(p);
  }
};
struct Transport : PageHaCalendarRequests {
  struct Delivery {
    void* owner = nullptr;
    PageHaCalendarToken token;
    Receive receive = nullptr;
  };
  Delivery delivery;
  std::string entity;
  std::vector<std::string> history;
  bool active = false, online = true, accepted = true, cancel_delivers = true;
  uint32_t clock = 100, connection = 1;
  int64_t wall = T;
  size_t starts = 0, cancels = 0;
  bool connected() const override { return online; }
  uint32_t connection_generation() const override { return connection; }
  uint32_t now_ms() const override { return clock; }
  int64_t epoch() const override { return wall; }
  bool start(void* owner, PageHaCalendarToken token, std::string_view value, Receive receive) override {
    assert(!active);
    ++starts;
    delivery = {owner, token, receive};
    entity = value;
    history.emplace_back(value);
    active = accepted;
    return accepted;
  }
  void cancel(void* owner, PageHaCalendarToken token) override {
    ++cancels;
    if (active && delivery.owner == owner && delivery.token.request == token.request) {
      const auto old = take();
      if (cancel_delivers) old.receive(old.owner, old.token, {}, false);
    }
  }
  Delivery take() {
    assert(active);
    active = false;
    return delivery;
  }
  void reply(std::string_view payload, bool success = true) {
    const auto old = take();
    old.receive(old.owner, old.token, payload, success);
  }
  void advance(uint32_t ms) {
    clock += ms;
  }
};
struct States : PageHaCalendarStates {
  std::map<std::string, uint32_t> stamps;
  uint32_t revision(ConfigurationHandle, std::string_view entity) override {
    const auto found = stamps.find(std::string(entity));
    return found == stamps.end() ? 0 : found->second;
  }
};
const DeviceUiLimits& large_profile() {
  for (const auto& limits : DEVICE_UI_PROFILES)
    if (limits.slot_count == 20) return limits;
  std::abort();
}
struct Fixture {
  explicit Fixture(const std::vector<std::string>& cards, uint32_t generation = 17) {
    const auto& limits = large_profile();
    PanelConfigWriter writer(document.data(), document.size());
    assert(writer.begin() == PanelConfigStatus::OK);
    assert(writer.append_device_profile(reinterpret_cast<const uint8_t*>(limits.device_profile),
                                        std::strlen(limits.device_profile)) == PanelConfigStatus::OK);
    for (size_t i = 0; i < cards.size(); ++i) {
      const std::string text = cards[i].find(';') == std::string::npos ? cards[i] + ";;;;;;ha_calendar;;" : cards[i];
      assert(writer.append_button(i + 1, reinterpret_cast<const uint8_t*>(text.data()), text.size()) ==
             PanelConfigStatus::OK);
    }
    assert(writer.finish(&size) == PanelConfigStatus::OK);
    assert(PageStore::stage_v1(document.data(), size, limits, generation, storage.data(), storage.size(),
                               &store) == PageStoreStatus::OK);
  }
  std::array<uint8_t, 8192> document{};
  size_t size = 0;
  alignas(std::max_align_t) std::array<uint8_t, 65536> storage{};
  PageStore store;
};
std::string line(int64_t start, int64_t end, const char* title) {
  return std::to_string(start) + "|" + std::to_string(end) + "|" + title + "\n";
}
// Drive until the first poll has been started.
void ready(PageHaCalendarRuntime& runtime, Transport& transport) {
  transport.advance(PageHaCalendarRuntime::READY_DELAY_MS);
  runtime.loop();
}

void lifecycle_and_dedupe() {
  Fixture fixture({"calendar.work,calendar.home", "calendar.work", "sensor.x;;;;;;sensor;;"});
  Arena arena;
  Transport transport;
  {
    PageHaCalendarRuntime runtime(arena, transport);
    assert(runtime.prepare(fixture.store));
    assert(transport.starts == 0 && arena.live.size() == 1);
    const auto before = cpp_allocations;
    const auto arena_before = arena.allocations;
    runtime.activate_prepared(fixture.store);
    assert(cpp_allocations == before && arena.allocations == arena_before);
    assert(runtime.memory().sources == 2);
    runtime.loop();
    assert(transport.starts == 0);  // waits for the ready delay
    ready(runtime, transport);
    assert(transport.starts == 1 && transport.entity == "calendar.work" && runtime.memory().pending == 1);
    // One request in flight.
    runtime.loop();
    assert(transport.starts == 1);
    PageHaCalendarSnapshot snapshot;
    assert(runtime.snapshot({17, 0}, snapshot) && snapshot.loading && !snapshot.fetch_done);
    assert(!runtime.snapshot({17, 2}, snapshot));
    assert(!runtime.snapshot({18, 0}, snapshot));
    transport.reply(line(T + 600, T + 1200, "Standup") + line(T - 300, T + 300, "Review"));
    assert(runtime.snapshot({17, 1}, snapshot) && snapshot.fetch_done && !snapshot.loading);
    assert(snapshot.next_valid && snapshot.next_start == T + 600 && std::string(snapshot.next_title) == "Standup");
    assert(snapshot.active_valid && snapshot.active_end == T + 300);
    // Card 0 also needs calendar.home before it counts as fetched.
    assert(runtime.snapshot({17, 0}, snapshot) && !snapshot.fetch_done);
    runtime.loop();
    assert(transport.starts == 2 && transport.entity == "calendar.home");
    transport.reply(line(T + 60, T + 120, "Call"));
    assert(runtime.snapshot({17, 0}, snapshot) && snapshot.fetch_done && snapshot.next_start == T + 60);
    ha_calendar::Event events[8];
    assert(runtime.events({17, 0}, events, 8) == 3);
    assert(events[0].start == T - 300 && events[1].start == T + 60 && events[2].start == T + 600);
    assert(runtime.events({17, 1}, events, 8) == 2);
    assert(runtime.events({17, 0}, events, 1) == 1);
    // No allocation in loop, snapshot or tick.
    const auto loop_before = cpp_allocations;
    transport.wall += 60;
    runtime.loop();
    assert(runtime.snapshot({17, 0}, snapshot));
    assert(cpp_allocations == loop_before && arena.allocations == arena_before);
  }
  assert(arena.live.empty());
}

void refresh_retry_and_timeout() {
  Fixture fixture({"calendar.work"});
  Arena arena;
  Transport transport;
  PageHaCalendarRuntime runtime(arena, transport);
  assert(runtime.prepare(fixture.store));
  runtime.activate_prepared(fixture.store);
  ready(runtime, transport);
  assert(transport.starts == 1);
  transport.reply("", false);
  PageHaCalendarSnapshot snapshot;
  assert(runtime.snapshot({17, 0}, snapshot) && snapshot.failed && !snapshot.fetch_done);
  assert(runtime.memory().failures == 1);
  transport.advance(PageHaCalendarRuntime::RETRY_MS - 1);
  runtime.loop();
  assert(transport.starts == 1);
  transport.advance(1);
  runtime.loop();
  assert(transport.starts == 2);
  transport.reply(line(T + 600, T + 1200, "Later"));
  assert(runtime.snapshot({17, 0}, snapshot) && !snapshot.failed && snapshot.fetch_done);
  transport.advance(PageHaCalendarRuntime::REFRESH_MS - 1);
  runtime.loop();
  assert(transport.starts == 2);
  transport.advance(1);
  runtime.loop();
  assert(transport.starts == 3);
  // Timeout cancels and retries later; the old cache survives.
  transport.cancel_delivers = false;
  transport.advance(PageHaCalendarRuntime::TIMEOUT_MS);
  runtime.loop();
  assert(runtime.memory().timeouts == 1 && runtime.memory().pending == 0);
  runtime.loop();
  assert(transport.cancels == 1);
  assert(runtime.snapshot({17, 0}, snapshot) && snapshot.next_valid && snapshot.failed);
  // Explicit refresh re-polls immediately.
  transport.active = false;
  runtime.refresh({17, 0});
  runtime.loop();
  assert(transport.starts == 4);
  transport.reply(line(T + 600, T + 1200, "Later"));
  // A rejected start fails without leaving a pending request.
  transport.accepted = false;
  runtime.refresh({17, 0});
  runtime.loop();
  assert(transport.starts == 5 && runtime.memory().pending == 0);
  transport.accepted = true;
  // Malformed payloads simply contribute no events; oversized payloads fail.
  runtime.refresh({17, 0});
  runtime.loop();
  transport.reply(std::string(ha_calendar::RESPONSE_MAX_LEN + 1, 'x'));
  assert(runtime.snapshot({17, 0}, snapshot) && snapshot.failed);
  runtime.retire_active();
}

void stale_responses_and_retirement() {
  Fixture first({"calendar.work"}, 17), second({"calendar.work"}, 18);
  Arena arena;
  Transport transport;
  PageHaCalendarRuntime runtime(arena, transport);
  assert(runtime.prepare(first.store));
  runtime.activate_prepared(first.store);
  ready(runtime, transport);
  auto stale = transport.take();
  // A configuration replacement invalidates and cancels the pending request.
  assert(runtime.prepare(second.store));
  runtime.activate_prepared(second.store);
  stale.receive(stale.owner, stale.token, line(T + 60, T + 120, "Old"), true);
  assert(runtime.memory().stale_responses == 1);
  runtime.loop();
  assert(transport.cancels == 1);
  PageHaCalendarSnapshot snapshot;
  assert(!runtime.snapshot({17, 0}, snapshot));
  assert(runtime.snapshot({18, 0}, snapshot) && !snapshot.next_valid);
  // Connection change: stale response ignored, re-polled after the ready delay.
  ready(runtime, transport);
  assert(transport.starts == 2);
  stale = transport.take();
  transport.connection = 2;
  runtime.loop();
  stale.receive(stale.owner, stale.token, line(T + 60, T + 120, "Old"), true);
  assert(runtime.memory().stale_responses == 2);
  assert(transport.starts == 2);
  ready(runtime, transport);
  assert(transport.starts == 3);
  // Disconnected: no polling until back online.
  transport.reply(line(T + 60, T + 120, "New"));
  transport.online = false;
  runtime.refresh({18, 0});
  runtime.loop();
  ready(runtime, transport);
  assert(transport.starts == 3);
  transport.online = true;
  runtime.loop();
  ready(runtime, transport);
  assert(transport.starts == 4);
  // Retirement cancels the pending request.
  runtime.retire_active();
  runtime.loop();
  assert(transport.cancels >= 2 && !transport.active);
  assert(arena.live.empty());
}

void tick_midnight_and_clock() {
  setenv("TZ", "UTC0", 1);
  tzset();
  Fixture fixture({"calendar.work"});
  Arena arena;
  Transport transport;
  transport.wall = 1000;  // clock not synchronised yet
  PageHaCalendarRuntime runtime(arena, transport);
  assert(runtime.prepare(fixture.store));
  runtime.activate_prepared(fixture.store);
  ready(runtime, transport);
  assert(transport.starts == 0);  // no day window before the clock is valid
  transport.wall = T;
  runtime.loop();
  assert(transport.starts == 1);
  transport.reply("");
  // 30 second tick bumps the revision without HA traffic.
  auto revision = runtime.revision();
  runtime.loop();
  assert(runtime.revision() == revision);
  transport.wall = T - T % 30 + 30;
  runtime.loop();
  assert(runtime.revision() == revision + 1);
  revision = runtime.revision();
  transport.wall += 29;
  runtime.loop();
  assert(runtime.revision() == revision);
  // Local midnight re-polls today's events.
  const auto end = ha_calendar::tomorrow_midnight(static_cast<time_t>(T));
  transport.wall = end - 1;
  runtime.loop();
  assert(transport.starts == 1);
  transport.wall = end;
  runtime.loop();
  assert(transport.starts == 2);
  transport.reply("");
  PageHaCalendarSnapshot snapshot;
  assert(runtime.snapshot({17, 0}, snapshot) && snapshot.now == end && snapshot.fetch_done && !snapshot.next_valid);
  runtime.retire_active();
}

void state_changes_trigger_repoll() {
  Fixture fixture({"calendar.work", "calendar.home"});
  Arena arena;
  Transport transport;
  States states;
  states.stamps["calendar.work"] = 5;
  PageHaCalendarRuntime runtime(arena, transport, &states);
  assert(runtime.prepare(fixture.store));
  runtime.activate_prepared(fixture.store);
  ready(runtime, transport);
  transport.reply("");
  runtime.loop();
  transport.reply("");
  assert(transport.starts == 2);
  runtime.loop();
  assert(transport.starts == 2);
  states.stamps["calendar.home"] = 1;
  runtime.loop();
  assert(transport.starts == 3 && transport.entity == "calendar.home");
  // A change while that calendar is loading polls once more afterwards.
  states.stamps["calendar.home"] = 2;
  runtime.loop();
  transport.reply("");
  runtime.loop();
  assert(transport.starts == 4 && transport.entity == "calendar.home");
  transport.reply("");
  runtime.loop();
  assert(transport.starts == 4);
  runtime.retire_active();
}

void caps_never_fail_and_allocation_failure() {
  // Nine distinct calendars across cards: eight sources, never a failed prepare.
  std::vector<std::string> cards;
  for (int i = 0; i < 9; ++i) cards.push_back("calendar.c" + std::to_string(i));
  cards.push_back("calendar.a,calendar.b,calendar.c,calendar.d,calendar.e,calendar.f,calendar.g");
  cards.push_back("calendar.Bad, ,sensor.x");
  Fixture fixture(cards);
  Arena arena;
  Transport transport;
  {
    PageHaCalendarRuntime runtime(arena, transport);
    assert(runtime.prepare(fixture.store));
    runtime.activate_prepared(fixture.store);
    assert(runtime.memory().sources == PageHaCalendarRuntime::MAX_SOURCES);
    PageHaCalendarSnapshot snapshot;
    assert(runtime.snapshot({17, 7}, snapshot));
    assert(!runtime.snapshot({17, 8}, snapshot));   // ninth calendar skipped
    assert(!runtime.snapshot({17, 10}, snapshot));  // only invalid ids
    runtime.retire_active();
  }
  {
    // A configuration without calendars allocates nothing.
    Fixture none({"sensor.x;;;;;;sensor;;"});
    PageHaCalendarRuntime runtime(arena, transport);
    const auto before = arena.allocations;
    assert(runtime.prepare(none.store));
    runtime.activate_prepared(none.store);
    assert(arena.allocations == before && runtime.memory().sources == 0);
    runtime.loop();
    ready(runtime, transport);
    assert(transport.starts == 0);
    runtime.retire_active();
  }
  {
    PageHaCalendarRuntime runtime(arena, transport);
    arena.fail = true;
    assert(!runtime.prepare(fixture.store));
    arena.fail = false;
    assert(runtime.memory().staged_bytes == 0);
  }
  assert(arena.live.empty());
}

void carry_over() {
  Fixture first({"calendar.work,calendar.old"}, 17), second({"calendar.work,calendar.new"}, 18);
  Arena arena;
  Transport transport;
  PageHaCalendarRuntime runtime(arena, transport);
  assert(runtime.prepare(first.store));
  runtime.activate_prepared(first.store);
  ready(runtime, transport);
  transport.reply(line(T + 600, T + 900, "Kept"));
  runtime.loop();
  transport.reply(line(T + 60, T + 90, "Dropped"));
  assert(runtime.prepare(second.store));
  runtime.activate_prepared(second.store);
  PageHaCalendarSnapshot snapshot;
  assert(runtime.snapshot({18, 0}, snapshot));
  assert(snapshot.next_valid && std::string(snapshot.next_title) == "Kept" && !snapshot.fetch_done);
  assert(arena.live.size() == 1);  // the old slot was released after activation
  runtime.retire_active();
  assert(arena.live.empty());
}
}  // namespace

int main() {
  lifecycle_and_dedupe();
  refresh_retry_and_timeout();
  stale_responses_and_retirement();
  tick_midnight_and_clock();
  state_changes_trigger_repoll();
  caps_never_fail_and_allocation_failure();
  carry_over();
  std::puts("page_ha_calendar_runtime_test passed");
  return 0;
}

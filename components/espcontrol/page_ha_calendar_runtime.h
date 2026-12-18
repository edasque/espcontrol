#pragma once
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "ha_calendar_logic.h"
#include "page_entity_state_runtime.h"
#include "page_runtime_resources.h"
#include "page_store_runtime.h"

namespace espcontrol::pages {
struct PageHaCalendarToken {
  uint32_t configuration{0}, connection{0}, request{0};
  uint8_t source{0};
};
// Transport for calendar.get_events. Same contract as PageForecastRequests:
// every call and delivery runs on the application loop, cancellation may
// synchronously deliver failure, and the transport never retains the entity
// view. start() requests today's events (local midnight to midnight) for the
// day containing epoch().
class PageHaCalendarRequests {
 public:
  using Receive = void (*)(void*, PageHaCalendarToken, std::string_view, bool);
  virtual ~PageHaCalendarRequests() = default;
  virtual bool connected() const = 0;
  virtual uint32_t connection_generation() const = 0;
  virtual uint32_t now_ms() const = 0;
  // Wall clock seconds; values before ha_calendar::MIN_VALID_EPOCH mean unsynchronised.
  virtual int64_t epoch() const = 0;
  virtual bool start(void*, PageHaCalendarToken, std::string_view entity, Receive) = 0;
  virtual void cancel(void*, PageHaCalendarToken) = 0;
};
// Change stamp for one calendar entity as seen by one card that declared it.
// A change re-polls that calendar (an event started, ended or moved).
class PageHaCalendarStates {
 public:
  virtual ~PageHaCalendarStates() = default;
  virtual uint32_t revision(ConfigurationHandle card, std::string_view entity) = 0;
};
// Reads the configuration-owned HA cache without adding an observer.
class PageHaCalendarGraphStates final : public PageHaCalendarStates {
 public:
  explicit PageHaCalendarGraphStates(PageEntityStateRuntime& graph) : graph_(graph) {}
  uint32_t revision(ConfigurationHandle card, std::string_view entity) override {
    uint32_t result = 0;
    for (const auto* attribute : {"", "start_time"}) {
      const auto value = graph_.read_attribute(card, entity, attribute);
      if (value.status == PageEntityStatus::EXHAUSTED || value.entity != entity) continue;
      result = result * 31u + value.revision;
    }
    return result;
  }

 private:
  PageEntityStateRuntime& graph_;
};
// Poll facts for one card: its calendars' merged events reduced to what the
// face needs. Copied out, so callers never hold pointers into the runtime.
struct PageHaCalendarSnapshot {
  int64_t now{0};
  bool fetch_done{false}, loading{false}, failed{false};
  bool connected{false};  // the request channel is up on the runtime's current connection
  bool next_valid{false};
  time_t next_start{0};
  char next_title[ha_calendar::TITLE_MAX_LEN + 1]{};
  bool active_valid{false};
  time_t active_start{0}, active_end{0};
  ha_calendar::PollSummary summary() const {
    ha_calendar::PollSummary result;
    result.next_valid = next_valid;
    result.next_start = next_start;
    result.next_title = next_title;
    result.active_valid = active_valid;
    result.active_start = active_start;
    result.active_end = active_end;
    return result;
  }
};
struct PageHaCalendarMemory {
  size_t active_bytes{0}, staged_bytes{0}, retired_bytes{0}, peak_bytes{0}, sources{0}, pending{0};
  size_t requests{0}, completed{0}, failures{0}, stale_responses{0}, cancellations{0}, timeouts{0};
};
// One compact source per distinct calendar entity across every navigable
// Calendar card, in arena storage owned per configuration generation. Polls
// run one at a time from loop(); nothing here owns LVGL timers.
class PageHaCalendarRuntime final : public PageRuntimeResources {
 public:
  static constexpr size_t MAX_SOURCES = 8, EVENTS_PER_SOURCE = 12, MAX_MERGED_EVENTS = 24;
  static constexpr uint32_t READY_DELAY_MS = 1000, TIMEOUT_MS = 15000, RETRY_MS = 60000, REFRESH_MS = 300000,
                            TICK_SECONDS = 30;
  PageHaCalendarRuntime(PageArenaAllocator& allocator, PageHaCalendarRequests& requests,
                        PageHaCalendarStates* states = nullptr)
      : allocator_(allocator), requests_(requests), states_(states) {}
  ~PageHaCalendarRuntime() override;
  PageHaCalendarRuntime(const PageHaCalendarRuntime&) = delete;
  PageHaCalendarRuntime& operator=(const PageHaCalendarRuntime&) = delete;
  bool prepare(const PageStore&) override;
  void discard_prepared() override;
  void activate_prepared(const PageStore&) override;
  void retire_active() override;
  void loop(bool allow_new_requests = true);
  // Mark every calendar of this card due for an immediate re-poll.
  void refresh(ConfigurationHandle card);
  bool snapshot(ConfigurationHandle card, PageHaCalendarSnapshot& output) const;
  // Copy this card's merged, start-sorted events (at most `capacity`).
  size_t events(ConfigurationHandle card, ha_calendar::Event* output, size_t capacity) const;
  uint64_t revision() const { return revision_; }
  PageHaCalendarMemory memory() const;
  static bool supported(const PageStore&, CardId);

 private:
  struct Source {
    std::string_view entity;
    ha_calendar::Event events[EVENTS_PER_SOURCE];
    uint8_t event_count{0};
    uint32_t due{0}, state{0};
    CardId card{NO_CARD};  // a card that declared this entity (for state stamps)
    bool loading{false}, failed{false}, done{false}, wanted{true};
  };
  struct Slot {
    void* arena{nullptr};
    Source* sources{nullptr};
    size_t bytes{0}, count{0};
    uint32_t generation{0};
    uint8_t* cards{nullptr};  // card_count * MAX_ENTITIES_PER_CARD source indices
    size_t card_count{0};
  };
  static void receive(void*, PageHaCalendarToken, std::string_view, bool);
  void accept(PageHaCalendarToken, std::string_view, bool);
  bool current(PageHaCalendarToken) const;
  void fail(PageHaCalendarToken, bool timeout = false);
  void invalidate_pending();
  void synchronize();
  void collect();
  void release(int);
  void mark_all_due();
  const uint8_t* card_sources(ConfigurationHandle) const;
  PageArenaAllocator& allocator_;
  PageHaCalendarRequests& requests_;
  PageHaCalendarStates* states_;
  Slot slots_[2];
  int active_{-1}, staged_{-1};
  bool retired_[2]{};
  PageHaCalendarToken pending_{}, cancel_{};
  uint32_t started_{0}, next_request_{1}, connection_{0}, ready_at_{0};
  int64_t tick_{-1}, day_end_{0};
  uint64_t revision_{0};
  size_t depth_{0};
  bool connected_{false}, preparing_{false};
  PageHaCalendarMemory memory_;
};
}  // namespace espcontrol::pages

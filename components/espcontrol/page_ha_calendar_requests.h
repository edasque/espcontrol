#pragma once
// Include after the existing HA request helpers (button_grid_ha.h).
#include <cassert>
#include <cstring>
#include <ctime>

#include "ha_calendar_logic.h"
#include "page_ha_calendar_runtime.h"
namespace espcontrol::pages {
inline uint32_t next_native_ha_calendar_call_id() {
#ifdef ESPCONTROL_SDK_HA_ACTION_IDS
  return ha_next_sdk_action_response_call_id();
#else
  // Separate from the legacy card's 430000 range and media/playlist ranges.
  static uint32_t call_id = 460000;
  if (call_id >= 499999) call_id = 460000;
  return call_id++;
#endif
}
// calendar.get_events for one entity, one request at a time. The response
// template reduces the reply to "start|end|title" lines (ha_calendar_logic.h).
class PageHaCalendarRequestsImpl final : public PageHaCalendarRequests {
 public:
  ~PageHaCalendarRequestsImpl() override { assert(pending_.call_id == 0); }
  PageHaCalendarRequestsImpl() = default;
  PageHaCalendarRequestsImpl(const PageHaCalendarRequestsImpl&) = delete;
  PageHaCalendarRequestsImpl& operator=(const PageHaCalendarRequestsImpl&) = delete;
  bool connected() const override { return ha_api_state_connected(); }
  uint32_t connection_generation() const override { return ha_read_coordinator().connection_generation(); }
  uint32_t now_ms() const override { return esphome::millis(); }
  int64_t epoch() const override { return static_cast<int64_t>(std::time(nullptr)); }
  bool start(void* owner, PageHaCalendarToken token, std::string_view entity, Receive receive) override {
    const int64_t now = epoch();
    if (pending_.call_id || !owner || !receive || !token.request || !connected() ||
        !ha_calendar::entity_id_valid(entity) || !ha_calendar::epoch_valid(now) ||
        !ha_internal_heap_available("calendar request", HA_ACTION_INTERNAL_FREE_MIN_BYTES,
                                    HA_ACTION_INTERNAL_LARGEST_MIN_BYTES))
      return false;
    const time_t from = ha_calendar::today_midnight(static_cast<time_t>(now));
    const time_t until = ha_calendar::tomorrow_midnight(static_cast<time_t>(now));
    if (from == 0 || until <= from) return false;
    char start_text[32], end_text[32];
    ha_calendar::local_datetime_string(from, start_text, sizeof(start_text));
    ha_calendar::local_datetime_string(until, end_text, sizeof(end_text));
    const auto call_id = next_native_ha_calendar_call_id();
    if (call_id == 0) return false;
    esphome::api::HomeassistantActionRequest request;
    if (!ha_action_begin(request, "calendar.get_events", false, 3, call_id)) return false;
    request.wants_response = true;
    const std::string name(entity), response_template = ha_calendar::response_template(name);
    request.response_template = decltype(request.response_template)(response_template);
    ha_action_add_entity(request, name);
    ha_action_add_data(request, "start_date_time", start_text);
    ha_action_add_data(request, "end_date_time", end_text);
    pending_ = {owner, token, receive, call_id};
    if (!ha_register_action_response_callback(
            call_id, [this, call_id](const esphome::api::ActionResponse& response) { complete(call_id, response); })) {
      pending_ = {};
      return false;
    }
    if (!ha_action_send(request)) {
      if (pending_.call_id == call_id) pending_ = {};
      ha_cancel_action_response_callback(call_id, "send failed");
      return false;
    }
    return true;
  }
  void cancel(void* owner, PageHaCalendarToken token) override {
    if (!pending_.call_id || pending_.owner != owner || pending_.token.configuration != token.configuration ||
        pending_.token.connection != token.connection || pending_.token.request != token.request ||
        pending_.token.source != token.source)
      return;
    const auto call_id = pending_.call_id;
    pending_ = {};
    ha_cancel_action_response_callback(call_id, "calendar owner retired");
  }

 private:
  struct Pending {
    void* owner{nullptr};
    PageHaCalendarToken token;
    Receive receive{nullptr};
    uint32_t call_id{0};
  };
  void complete(uint32_t call_id, const esphome::api::ActionResponse& response) {
    if (pending_.call_id != call_id) return;
    const auto pending = pending_;
    pending_ = {};
    if (!response.is_success()) {
      pending.receive(pending.owner, pending.token, {}, false);
      return;
    }
    auto json = response.get_json();
    const char* payload = json["response"].as<const char*>();
    if (!payload) {
      // An empty day renders as an empty string; treat a missing value as no events.
      pending.receive(pending.owner, pending.token, {}, true);
      return;
    }
    const auto size = strnlen(payload, ha_calendar::RESPONSE_MAX_LEN + 1);
    pending.receive(pending.owner, pending.token, {payload, size}, true);
  }
  Pending pending_;
};
}  // namespace espcontrol::pages

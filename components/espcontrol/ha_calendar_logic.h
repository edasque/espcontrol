#pragma once

// Home Assistant calendar card logic shared by the legacy grid card
// (button_grid_ha_calendar.h) and the native page renderer. Standard library
// only: no LVGL, ESPHome or Home Assistant API types.

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>
#include <string_view>

#include "bounded_display_text.h"
#include "media_playback_clock.h"

namespace espcontrol::ha_calendar {

constexpr size_t MAX_ENTITIES_PER_CARD = 6;
constexpr size_t TITLE_MAX_LEN = 64;
constexpr size_t RESPONSE_MAX_LEN = 2048;
constexpr int DEFAULT_URGENT_MINUTES = 5;
// Fixed "just started" window used by both display modes.
constexpr int64_t JUST_STARTED_SECS = 300;
// Any wall clock before 2020-01-01 means SNTP/HA time has not synchronised yet.
constexpr int64_t MIN_VALID_EPOCH = 1577836800;

inline bool epoch_valid(int64_t now) { return now >= MIN_VALID_EPOCH; }

// Calendar entity IDs are interpolated into a get_events response template,
// so only accept plain calendar.<object_id> values.
inline bool entity_id_valid(std::string_view entity_id) {
  constexpr std::string_view PREFIX = "calendar.";
  if (entity_id.size() <= PREFIX.size() || entity_id.substr(0, PREFIX.size()) != PREFIX) return false;
  for (size_t i = PREFIX.size(); i < entity_id.size(); i++) {
    const char c = entity_id[i];
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return false;
  }
  return true;
}

// Walk a comma separated entity list. Each item is trimmed of spaces; empty
// items are skipped silently and invalid ids are counted in *invalid. At most
// `cap` valid ids reach fn(std::string_view). Returns the number delivered.
template <typename Fn>
size_t for_each_entity(std::string_view list, size_t cap, Fn&& fn, size_t* invalid = nullptr) {
  size_t delivered = 0;
  if (invalid) *invalid = 0;
  size_t start = 0;
  while (start <= list.size()) {
    size_t comma = list.find(',', start);
    if (comma == std::string_view::npos) comma = list.size();
    std::string_view item = list.substr(start, comma - start);
    const size_t first = item.find_first_not_of(' ');
    item = first == std::string_view::npos ? std::string_view{}
                                           : item.substr(first, item.find_last_not_of(' ') - first + 1);
    if (!item.empty()) {
      if (!entity_id_valid(item)) {
        if (invalid) ++*invalid;
      } else if (delivered < cap) {
        ++delivered;
        fn(item);
      }
    }
    if (comma >= list.size()) break;
    start = comma + 1;
  }
  return delivered;
}
template <typename Fn>
size_t for_each_entity(std::string_view list, Fn&& fn) {
  return for_each_entity(list, MAX_ENTITIES_PER_CARD, static_cast<Fn&&>(fn));
}

// Clamp the configurable "minutes before an event counts as imminent" option
// to its choice list, defaulting to 5 minutes when unset or invalid.
inline int normalize_urgent_minutes(std::string_view value) {
  size_t i = 0;
  while (i < value.size() && (value[i] == ' ' || value[i] == '\t')) ++i;
  bool negative = false;
  if (i < value.size() && (value[i] == '+' || value[i] == '-')) negative = value[i++] == '-';
  if (i >= value.size() || value[i] < '0' || value[i] > '9') return DEFAULT_URGENT_MINUTES;
  long parsed = 0;
  while (i < value.size() && value[i] >= '0' && value[i] <= '9' && parsed < 100000) parsed = parsed * 10 + (value[i++] - '0');
  if (negative) parsed = -parsed;
  if (parsed != 1 && parsed != 2 && parsed != 3 && parsed != 5 && parsed != 10) return DEFAULT_URGENT_MINUTES;
  return static_cast<int>(parsed);
}

// HA calendar entity attributes (start_time/end_time) are naive *local*
// strings like "2026-06-04 10:30:00". Interpret those in the device's local
// timezone; defer to the offset-aware parser when an explicit offset/Z exists.
inline bool parse_local_timestamp(std::string_view value, time_t& epoch) {
  const std::string_view text = value.substr(0, 40);
  const char* s = text.data();
  const size_t len = text.size();
  if (len < 19 || s[4] != '-' || s[7] != '-' || (s[10] != 'T' && s[10] != ' ')) return false;
  size_t tz_pos = 19;
  while (tz_pos < len && s[tz_pos] != 'Z' && s[tz_pos] != '+' && s[tz_pos] != '-') tz_pos++;
  if (tz_pos < len) {
    int64_t parsed = 0;
    if (!media::parse_timestamp(text, parsed)) return false;
    epoch = static_cast<time_t>(parsed);
    return true;
  }
  int year, month, day, hour, minute, second;
  if (!media::parse_fixed_int(s, len, 0, 4, year) || !media::parse_fixed_int(s, len, 5, 2, month) ||
      !media::parse_fixed_int(s, len, 8, 2, day) || !media::parse_fixed_int(s, len, 11, 2, hour) ||
      !media::parse_fixed_int(s, len, 14, 2, minute) || !media::parse_fixed_int(s, len, 17, 2, second))
    return false;
  struct tm tmv = {};
  tmv.tm_year = year - 1900;
  tmv.tm_mon = month - 1;
  tmv.tm_mday = day;
  tmv.tm_hour = hour;
  tmv.tm_min = minute;
  tmv.tm_sec = second;
  tmv.tm_isdst = -1;  // let mktime resolve DST for the local zone
  const time_t e = std::mktime(&tmv);
  if (e == static_cast<time_t>(-1)) return false;
  epoch = e;
  return true;
}

// Single number + unit countdown: "1 min" (under a minute), "42 min", "5 hr",
// "3 days".
inline void format_countdown(int64_t secs, char* num_buf, size_t num_len, char* unit_buf, size_t unit_len) {
  if (!num_buf || !unit_buf || num_len == 0 || unit_len == 0) return;
  const char* unit = "min";
  long long number = 1;
  if (secs < 60) {
    number = 1;
  } else if (secs < 3600) {
    number = secs / 60;
  } else if (secs < 48LL * 3600) {
    number = secs / 3600;
    unit = "hr";
  } else {
    number = secs / 86400;
    unit = "days";
  }
  std::snprintf(num_buf, num_len, "%lld", number);
  std::snprintf(unit_buf, unit_len, "%s", unit);
}

// Compact single-string countdown for list rows: "1h 51m", "2h", "42 min",
// "3 days". The 1h-48h range uses the dual hour/minute format.
inline void countdown_text(int64_t secs, char* buf, size_t len) {
  if (!buf || len == 0) return;
  if (secs >= 3600 && secs < 48LL * 3600) {
    const int hrs = static_cast<int>(secs / 3600);
    const int mins = static_cast<int>((secs % 3600) / 60);
    if (mins > 0)
      std::snprintf(buf, len, "%dh %dm", hrs, mins);
    else
      std::snprintf(buf, len, "%dh", hrs);
    return;
  }
  char num_buf[16] = {}, unit_buf[8] = {};
  format_countdown(secs, num_buf, sizeof(num_buf), unit_buf, sizeof(unit_buf));
  std::snprintf(buf, len, "%s %s", num_buf, unit_buf);
}

// Card-face countdown split into a large number and a small suffix. In the
// 1h-48h range the suffix carries the minutes ("1" + "h 51m", "2" + "h");
// otherwise this matches format_countdown.
inline void face_countdown(int64_t secs, char* num_buf, size_t num_len, char* unit_buf, size_t unit_len) {
  if (!num_buf || !unit_buf || num_len == 0 || unit_len == 0) return;
  if (secs >= 3600 && secs < 48LL * 3600) {
    const int hrs = static_cast<int>(secs / 3600);
    const int mins = static_cast<int>((secs % 3600) / 60);
    std::snprintf(num_buf, num_len, "%d", hrs);
    if (mins > 0)
      std::snprintf(unit_buf, unit_len, "h %dm", mins);
    else
      std::snprintf(unit_buf, unit_len, "h");
    return;
  }
  format_countdown(secs, num_buf, num_len, unit_buf, unit_len);
}

// "H:MM" honoring the clock format (24h: 14:00 / 12h: 2:00).
inline void format_hm(char* buf, size_t len, int hour, int minute, bool use_12h) {
  if (!buf || len == 0) return;
  if (use_12h) {
    int h12 = hour % 12;
    if (h12 == 0) h12 = 12;
    std::snprintf(buf, len, "%d:%02d", h12, minute);
  } else {
    std::snprintf(buf, len, "%d:%02d", hour, minute);
  }
}

// Local wall time "YYYY-MM-DD HH:MM:SS" (calendar.get_events accepts naive
// local datetimes). Writes an empty string when the epoch cannot be converted.
inline void local_datetime_string(time_t epoch, char* buf, size_t len) {
  if (!buf || len == 0) return;
  buf[0] = '\0';
  struct tm local = {};
  if (!localtime_r(&epoch, &local)) return;
  std::snprintf(buf, len, "%04d-%02d-%02d %02d:%02d:%02d", local.tm_year + 1900, local.tm_mon + 1, local.tm_mday,
                local.tm_hour, local.tm_min, local.tm_sec);
}
inline std::string local_datetime_string(time_t epoch) {
  char buf[32];
  local_datetime_string(epoch, buf, sizeof(buf));
  return std::string(buf);
}

// Local midnight at the start of the day containing `now`; 0 on failure.
inline time_t today_midnight(time_t now) {
  struct tm local = {};
  if (!localtime_r(&now, &local)) return 0;
  local.tm_hour = 0;
  local.tm_min = 0;
  local.tm_sec = 0;
  local.tm_isdst = -1;
  const time_t result = std::mktime(&local);
  return result == static_cast<time_t>(-1) ? 0 : result;
}

// Local midnight at the end of the day containing `now`; 0 on failure.
inline time_t tomorrow_midnight(time_t now) {
  const time_t today = today_midnight(now);
  if (today == 0) return 0;
  struct tm local = {};
  if (!localtime_r(&today, &local)) return 0;
  local.tm_mday += 1;
  local.tm_hour = 0;
  local.tm_min = 0;
  local.tm_sec = 0;
  local.tm_isdst = -1;
  const time_t result = std::mktime(&local);
  return result == static_cast<time_t>(-1) ? 0 : result;
}

// Response template for one entity: emits "start_epoch|end_epoch|title" lines
// for events that have not yet ended. Epoch seconds are timezone-independent.
inline std::string response_template(std::string_view entity_id) {
  const std::string max_t = std::to_string(TITLE_MAX_LEN);
  const std::string max_r = std::to_string(RESPONSE_MAX_LEN - 10);
  std::string out;
  out.reserve(720 + entity_id.size());
  out += "{% set e='";
  out.append(entity_id.data(), entity_id.size());
  out +=
      "' %}"
      "{% set evts=response.get(e,{}).get('events',[]) %}"
      "{% set now_ts=utcnow()|as_timestamp|int %}"
      "{% set ns=namespace(out='') %}"
      "{% for ev in evts %}"
      "{% set end_ts=ev.end|as_datetime|as_timestamp|int %}"
      "{% if end_ts>now_ts %}"
      "{% set start_ts=ev.start|as_datetime|as_timestamp|int %}"
      "{% set title=(ev.summary|default('')|string)[:" +
      max_t +
      "] %}"
      "{% set line=start_ts|string+'|'+end_ts|string+'|'+title %}"
      "{% if ns.out|length+line|length+1<=" +
      max_r +
      " %}"
      "{% set ns.out=ns.out+('\\n' if ns.out else '')+line %}"
      "{% endif %}"
      "{% endif %}"
      "{% endfor %}"
      "{{ ns.out }}";
  return out;
}

struct Event {
  time_t start{0}, end{0};
  char title[TITLE_MAX_LEN + 1]{};
};

namespace detail {
inline bool parse_integer(std::string_view text, long long& out) {
  size_t i = 0;
  while (i < text.size() && (text[i] == ' ' || text[i] == '\t')) ++i;
  bool negative = false;
  if (i < text.size() && (text[i] == '-' || text[i] == '+')) negative = text[i++] == '-';
  if (i >= text.size() || text[i] < '0' || text[i] > '9') return false;
  long long value = 0;
  for (; i < text.size() && text[i] >= '0' && text[i] <= '9'; ++i) {
    if (value > (INT64_MAX - 9) / 10) return false;
    value = value * 10 + (text[i] - '0');
  }
  out = negative ? -value : value;
  return true;
}
}  // namespace detail

// Parse "start|end|title" lines (as produced by response_template) into at
// most `cap` events. Input beyond RESPONSE_MAX_LEN bytes is ignored, malformed
// lines are skipped and titles are truncated on a UTF-8 boundary. Returns the
// number of events written.
inline size_t parse_events(std::string_view payload, Event* out, size_t cap) {
  if (!out || cap == 0) return 0;
  payload = payload.substr(0, RESPONSE_MAX_LEN);
  size_t count = 0;
  size_t pos = 0;
  while (pos < payload.size() && count < cap) {
    while (pos < payload.size() && (payload[pos] == '\n' || payload[pos] == '\r')) ++pos;
    if (pos >= payload.size()) break;
    size_t end = pos;
    while (end < payload.size() && payload[end] != '\n' && payload[end] != '\r' && payload[end] != '\0') ++end;
    const std::string_view line = payload.substr(pos, end - pos);
    pos = end;
    // A NUL ends the payload like the legacy C-string parser.
    if (pos < payload.size() && payload[pos] == '\0') payload = payload.substr(0, pos);
    const size_t sep1 = line.find('|');
    if (sep1 == std::string_view::npos) continue;
    const size_t sep2 = line.find('|', sep1 + 1);
    if (sep2 == std::string_view::npos) continue;
    long long start = 0, finish = 0;
    if (!detail::parse_integer(line.substr(0, sep1), start) ||
        !detail::parse_integer(line.substr(sep1 + 1, sep2 - sep1 - 1), finish))
      continue;
    // Ignore negative or implausibly large epochs (past ~year 2100) so countdown
    // and progress arithmetic cannot overflow on garbage data.
    constexpr long long MAX_VALID_EPOCH = 4102444800LL;
    if (start < 0 || start > MAX_VALID_EPOCH || finish < 0 || finish > MAX_VALID_EPOCH) continue;
    Event& event = out[count++];
    event.start = static_cast<time_t>(start);
    event.end = static_cast<time_t>(finish);
    pages::copy_display_text(event.title, sizeof(event.title), line.substr(sep2 + 1), TITLE_MAX_LEN);
  }
  return count;
}

// Stable insertion sort by start time (small N).
inline void sort_events(Event* events, size_t count) {
  if (!events) return;
  for (size_t i = 1; i < count; i++) {
    Event key = events[i];
    size_t j = i;
    while (j > 0 && events[j - 1].start > key.start) {
      events[j] = events[j - 1];
      j--;
    }
    events[j] = key;
  }
}

// Poll-derived facts the card face needs: the earliest event that starts
// after `now`, and the running event that ends last.
struct PollSummary {
  bool next_valid{false};
  time_t next_start{0};
  std::string_view next_title;  // borrows the folded event's title
  bool active_valid{false};
  time_t active_start{0}, active_end{0};
};
inline void fold_summary(PollSummary& summary, const Event* events, size_t count, time_t now) {
  if (!events) return;
  for (size_t i = 0; i < count; ++i) {
    const Event& event = events[i];
    if (event.start > now) {
      if (!summary.next_valid || event.start < summary.next_start) {
        summary.next_valid = true;
        summary.next_start = event.start;
        summary.next_title = event.title;
      }
    } else if (event.end > now) {
      if (!summary.active_valid || event.end > summary.active_end) {
        summary.active_valid = true;
        summary.active_start = event.start;
        summary.active_end = event.end;
      }
    }
  }
}
inline PollSummary summarize(const Event* events, size_t count, time_t now) {
  PollSummary summary;
  fold_summary(summary, events, count, now);
  return summary;
}

struct EntityInput {
  bool available{false}, active{false};
  std::string_view title;  // "message" attribute
  time_t start{0}, end{0};  // start_time/end_time attributes, 0 when unknown
};
struct FaceInput {
  const EntityInput* entities{nullptr};
  size_t entity_count{0};
  bool fetch_done{false};  // a calendar.get_events poll has completed
  PollSummary poll;
  bool current_mode{false};  // "current" display mode, otherwise "next"
  int64_t urgent_secs{DEFAULT_URGENT_MINUTES * 60};
};
enum class Phase : uint8_t {
  NO_DATA,                // no calendar available or no valid clock: "--"
  NO_EVENT,               // available but no event known
  FREE,                   // current mode, nothing running
  CURRENT_PENDING_EPOCH,  // current mode, running but times unreliable: "In progress"
  CURRENT_WORD,           // current mode, running: "Just started" / "In progress"
  CURRENT_COUNTDOWN,      // current mode, about to end: minutes left
  NEXT_COUNTDOWN,         // next mode, countdown to the next event
  NEXT_URGENT,            // next mode, countdown within the urgent window
  NOW_JUST_STARTED,       // next mode, nothing upcoming, event just started
  NOW,                    // next mode, nothing upcoming, event running
  DONE,                   // next mode, poll found nothing more today
};
struct Face {
  Phase phase{Phase::NO_DATA};
  std::string_view title;   // borrows the input's titles; empty for the card label
  int64_t seconds{0};       // countdown seconds for *_COUNTDOWN / NEXT_URGENT
  uint8_t progress{0};      // elapsed percent of the running event (current mode)
  bool dim{false};          // no calendar entity is available
  bool just_started{false}; // CURRENT_WORD within the first five minutes
};

// Pure port of the legacy card face decision (ha_calendar_apply_card_face).
inline Face compute_face(const FaceInput& input, int64_t now_epoch) {
  Face face;
  bool any_available = false;
  for (size_t i = 0; i < input.entity_count; ++i) any_available |= input.entities[i].available;
  if (!any_available || !epoch_valid(now_epoch)) {
    face.phase = Phase::NO_DATA;
    face.dim = !any_available;
    return face;
  }
  const time_t now = static_cast<time_t>(now_epoch);
  const EntityInput* best = nullptr;
  for (size_t i = 0; i < input.entity_count; ++i) {
    const EntityInput& e = input.entities[i];
    if (!e.available || e.start == 0) continue;
    if (best == nullptr) { best = &e; continue; }
    if (e.active && !best->active) { best = &e; continue; }
    if (!e.active && best->active) continue;
    if (e.start < best->start) best = &e;
  }
  if (best == nullptr) {
    face.phase = Phase::NO_EVENT;
    return face;
  }
  time_t event_start = best->start;
  time_t event_end = best->end;
  const bool event_active = best->active || (event_end > 0 && event_start <= now && event_end > now);

  if (input.current_mode) {
    if (!event_active) {
      face.phase = Phase::FREE;
      return face;
    }
    face.title = best->title;
    if (input.poll.active_valid) {
      event_start = input.poll.active_start;
      event_end = input.poll.active_end;
    } else if (event_end <= now) {
      face.phase = Phase::CURRENT_PENDING_EPOCH;
      return face;
    }
    const int64_t remaining = event_end > now ? static_cast<int64_t>(event_end - now) : 0;
    const int64_t into = now > event_start ? static_cast<int64_t>(now - event_start) : 0;
    const int64_t total = event_end > event_start ? static_cast<int64_t>(event_end - event_start) : 0;
    int64_t percent = total > 0 ? (into * 100) / total : 0;
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    face.progress = static_cast<uint8_t>(percent);
    if (remaining <= input.urgent_secs) {
      face.phase = Phase::CURRENT_COUNTDOWN;
      face.seconds = remaining;
    } else {
      face.phase = Phase::CURRENT_WORD;
      face.just_started = into < JUST_STARTED_SECS;
    }
    return face;
  }

  if (input.poll.next_valid && input.poll.next_start > now) {
    face.seconds = static_cast<int64_t>(input.poll.next_start - now);
    face.title = input.poll.next_title;
    face.phase = face.seconds <= input.urgent_secs ? Phase::NEXT_URGENT : Phase::NEXT_COUNTDOWN;
    return face;
  }
  if (event_active) {
    const int64_t into = now > event_start ? static_cast<int64_t>(now - event_start) : 0;
    face.phase = into < JUST_STARTED_SECS ? Phase::NOW_JUST_STARTED : Phase::NOW;
    face.title = best->title;
    return face;
  }
  if (input.fetch_done && !input.poll.next_valid) {
    face.phase = Phase::DONE;
    return face;
  }
  face.seconds = event_start > now ? static_cast<int64_t>(event_start - now) : 0;
  face.title = best->title;
  face.phase = face.seconds <= input.urgent_secs ? Phase::NEXT_URGENT : Phase::NEXT_COUNTDOWN;
  return face;
}

// Darken an RGB colour by reducing each channel toward black by `percent`.
constexpr uint32_t darken(uint32_t rgb, int percent) {
  if (percent <= 0) return rgb;
  if (percent > 100) percent = 100;
  const uint32_t r = (rgb >> 16) & 0xFF, g = (rgb >> 8) & 0xFF, b = rgb & 0xFF;
  return ((r - r * percent / 100) << 16) | ((g - g * percent / 100) << 8) | (b - b * percent / 100);
}

}  // namespace espcontrol::ha_calendar

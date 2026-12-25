#pragma once

// Combined Presence card logic shared by the legacy and native renderers.
// Pure C++: no LVGL, no ESPHome, no allocation. Everything here works on
// caller-owned buffers so it can run from paint code.

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string_view>

#include "bounded_display_text.h"
#include "ha_calendar_logic.h"

namespace espcontrol::combined_presence {

constexpr size_t MAX_PEOPLE = 4;
// Bytes for one badge's text: two UTF-8 characters of at most 4 bytes, plus NUL.
constexpr size_t BADGE_TEXT_MAX = 9;
// input_datetime values outside 2020..2100 are treated as "never".
constexpr int64_t MAX_VALID_EPOCH = 4102444800;
constexpr const char* NO_TIME = "\xE2\x80\x94";  // em dash

using Translate = const char* (*)(const char*);

namespace detail {
inline std::string_view trim(std::string_view s) {
  const size_t first = s.find_first_not_of(" \t");
  if (first == std::string_view::npos) return {};
  return s.substr(first, s.find_last_not_of(" \t") - first + 1);
}
inline const char* tr(Translate fn, const char* key) {
  if (fn == nullptr) return key;
  const char* out = fn(key);
  return out != nullptr ? out : key;
}
inline size_t utf8_length(unsigned char lead) {
  if (lead < 0x80) return 1;
  if (lead >= 0xC2 && lead <= 0xDF) return 2;
  if (lead >= 0xE0 && lead <= 0xEF) return 3;
  if (lead >= 0xF0 && lead <= 0xF4) return 4;
  return 0;
}
}  // namespace detail

// Walk a comma separated entity list: entries are trimmed, blanks skipped and
// at most MAX_PEOPLE reach fn(std::string_view). Returns the number delivered.
template <typename Fn>
size_t for_each_entity(std::string_view list, Fn&& fn) {
  size_t delivered = 0;
  size_t start = 0;
  while (start <= list.size() && delivered < MAX_PEOPLE) {
    size_t comma = list.find(',', start);
    if (comma == std::string_view::npos) comma = list.size();
    const std::string_view item = detail::trim(list.substr(start, comma - start));
    if (!item.empty()) {
      ++delivered;
      fn(item);
    }
    if (comma >= list.size()) break;
    start = comma + 1;
  }
  return delivered;
}

inline size_t count_entities(std::string_view list) {
  return for_each_entity(list, [](std::string_view) {});
}

// The index-th entity kept by for_each_entity, or an empty view.
inline std::string_view entity_at(std::string_view list, size_t index) {
  std::string_view found;
  size_t at = 0;
  for_each_entity(list, [&](std::string_view e) {
    if (at++ == index) found = e;
  });
  return found;
}

// The index-th comma separated name, trimmed; empty when absent or blank.
inline std::string_view name_at(std::string_view names, size_t index) {
  size_t start = 0;
  for (size_t i = 0; start <= names.size(); ++i) {
    size_t comma = names.find(',', start);
    if (comma == std::string_view::npos) comma = names.size();
    if (i == index) return detail::trim(names.substr(start, comma - start));
    if (comma >= names.size()) break;
    start = comma + 1;
  }
  return {};
}

// Badge text: the first two characters of the name; when the name is blank,
// the upper-cased first letter of the entity's object id ("?" if none).
inline void badge_text(std::string_view name, std::string_view entity, char* out, size_t cap) {
  if (out == nullptr || cap == 0) return;
  out[0] = '\0';
  name = detail::trim(name);
  if (!name.empty()) {
    size_t bytes = 0;
    for (size_t chars = 0; chars < 2 && bytes < name.size(); ++chars) {
      const size_t len = detail::utf8_length(static_cast<unsigned char>(name[bytes]));
      if (len == 0 || bytes + len > name.size()) break;
      bytes += len;
    }
    if (bytes == 0) bytes = 1;  // invalid lead byte: copy_display_text drops it
    pages::copy_display_text(out, cap, name.substr(0, bytes));
    if (out[0] != '\0') return;
  }
  const size_t dot = entity.find('.');
  std::string_view object = dot == std::string_view::npos ? entity : entity.substr(dot + 1);
  if (cap < 2) return;
  char c = object.empty() ? '?' : object[0];
  if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
  if (static_cast<unsigned char>(c) >= 0x80 || c < 0x20) c = '?';
  out[0] = c;
  out[1] = '\0';
}

enum class Presence : uint8_t { HOME, AWAY, UNAVAILABLE };

inline Presence presence_from_state(std::string_view state) {
  if (state == "on" || state == "home" || state == "detected") return Presence::HOME;
  if (state.empty() || state == "unavailable" || state == "unknown") return Presence::UNAVAILABLE;
  return Presence::AWAY;
}

// One person as the panel shows them: presence plus the history helper times
// (0 = unknown / never).
struct Person {
  Presence presence{Presence::UNAVAILABLE};
  time_t arrived{0}, left{0};
};

struct Summary {
  uint8_t home{0}, known{0}, total{0};
};

inline Summary summarize(const Presence* people, size_t count) {
  Summary s;
  if (people == nullptr) return s;
  if (count > MAX_PEOPLE) count = MAX_PEOPLE;
  s.total = static_cast<uint8_t>(count);
  for (size_t i = 0; i < count; ++i) {
    if (people[i] == Presence::UNAVAILABLE) continue;
    ++s.known;
    if (people[i] == Presence::HOME) ++s.home;
  }
  return s;
}

// i18n key for the summary line; nullptr means "--" (nobody's state known).
inline const char* summary_key(const Summary& s) {
  if (s.known == 0) return nullptr;
  if (s.home == 0) return "Nobody home";
  if (s.home == s.total) return "All home";
  return "%d home";
}

// Summary line text. "%d" in the (translated) key is replaced by the number
// of people home; no printf formatting is applied to translated text.
inline void summary_text(const Summary& s, char* out, size_t cap, Translate tr = nullptr) {
  if (out == nullptr || cap == 0) return;
  const char* key = summary_key(s);
  if (key == nullptr) {
    std::snprintf(out, cap, "--");
    return;
  }
  const char* text = detail::tr(tr, key);
  char number[4];
  std::snprintf(number, sizeof(number), "%u", static_cast<unsigned>(s.home));
  size_t used = 0;
  for (const char* p = text; *p != '\0' && used + 1 < cap;) {
    if (p[0] == '%' && p[1] == 'd') {
      for (const char* n = number; *n != '\0' && used + 1 < cap; ++n) out[used++] = *n;
      p += 2;
    } else {
      out[used++] = *p++;
    }
  }
  out[used] = '\0';
}

struct BadgeSlot {
  int16_t cx{0}, cy{0}, r{0};
};

// Badge circles for n people in a w x h tile. The bottom 22% of the tile is
// left free for the summary text. Returns the number of slots written.
inline size_t badge_layout(size_t n, int16_t w, int16_t h, BadgeSlot* out) {
  if (out == nullptr || n == 0 || w < 8 || h < 8) return 0;
  if (n > MAX_PEOPLE) n = MAX_PEOPLE;
  const float W = w, CH = h * 0.78f;
  const float m = w < h ? W : static_cast<float>(h);
  auto min3 = [](float a, float b, float c) { return a < b ? (a < c ? a : c) : (b < c ? b : c); };
  auto px = [](float v) { return static_cast<int16_t>(v + 0.5f); };
  auto put = [&](size_t i, float cx, float cy, float r) {
    out[i].cx = px(cx);
    out[i].cy = px(cy);
    out[i].r = static_cast<int16_t>(r < 1.0f ? 1.0f : r + 0.01f);
  };
  if (n == 1) {
    put(0, W / 2, CH / 2, min3(0.30f * m, 0.42f * CH, 0.42f * W));
    return 1;
  }
  // A strip of n badges when the tile is much wider (or taller) than square.
  const bool row = W >= 1.1f * n * CH;
  const bool column = !row && CH >= 1.1f * n * W;
  if (n == 2 && !column) {
    if (W >= CH) {  // side by side
      const float r = min3(0.22f * W, 0.40f * CH, 0.40f * CH);
      put(0, W / 4, CH / 2, r);
      put(1, 3 * W / 4, CH / 2, r);
    } else {  // stacked in a tall tile
      const float r = min3(0.20f * CH, 0.40f * W, 0.40f * W);
      put(0, W / 2, CH / 4, r);
      put(1, W / 2, 3 * CH / 4, r);
    }
    return 2;
  }
  if (row || column) {
    const float step = (row ? W : CH) / n;
    const float r = min3(0.40f * step, 0.40f * (row ? CH : W), 0.40f * step);
    for (size_t i = 0; i < n; ++i) {
      const float along = step * (i + 0.5f);
      if (row) put(i, along, CH / 2, r);
      else put(i, W / 2, along, r);
    }
    return n;
  }
  // Triangle (3) or 2x2 square (4) on two rows.
  const float r = min3(0.18f * m, 0.22f * CH, 0.19f * W);
  const float top = 0.27f * CH, bottom = 0.73f * CH;
  const float left = W / 2 - 0.2f * W, right = W / 2 + 0.2f * W;
  put(0, left, top, r);
  put(1, right, top, r);
  if (n == 3) {
    put(2, W / 2, bottom, r);
  } else {
    put(2, left, bottom, r);
    put(3, right, bottom, r);
  }
  return n;
}

// input_datetime.<object_id>_last_arrived / _last_away for a presence entity.
inline bool history_entity(std::string_view entity, bool arrived, char* out, size_t cap) {
  if (out == nullptr || cap == 0) return false;
  out[0] = '\0';
  const size_t dot = entity.find('.');
  if (dot == std::string_view::npos || dot + 1 >= entity.size()) return false;
  const std::string_view object = entity.substr(dot + 1);
  const int written = std::snprintf(out, cap, "input_datetime.%.*s%s", static_cast<int>(object.size()), object.data(),
                                    arrived ? "_last_arrived" : "_last_away");
  if (written < 0 || static_cast<size_t>(written) >= cap) {
    out[0] = '\0';
    return false;
  }
  return true;
}

// An input_datetime state ("YYYY-MM-DD HH:MM:SS", local time) as an epoch.
inline bool parse_history(std::string_view state, time_t& out) {
  time_t parsed = 0;
  if (!ha_calendar::parse_local_timestamp(state, parsed)) return false;
  if (static_cast<int64_t>(parsed) < ha_calendar::MIN_VALID_EPOCH || static_cast<int64_t>(parsed) >= MAX_VALID_EPOCH)
    return false;
  out = parsed;
  return true;
}

namespace detail {
inline time_t shift_days(time_t midnight, int days) {
  struct tm t = {};
  if (!localtime_r(&midnight, &t)) return 0;
  t.tm_mday += days;
  t.tm_hour = 0;
  t.tm_min = 0;
  t.tm_sec = 0;
  t.tm_isdst = -1;
  const time_t r = std::mktime(&t);
  return r == static_cast<time_t>(-1) ? 0 : r;
}
}  // namespace detail

// "8:42" today, "yest. 8:42", "Sat 8:42" within the last week, else "22 Nov".
// With use_12h the times carry " AM" / " PM" ("yest. 11:42 PM").
// when == 0 (never) gives an em dash. tr translates "yest." and weekday keys.
inline void format_when(time_t when, time_t now, bool use_12h, char* out, size_t cap, Translate tr = nullptr) {
  static constexpr const char* WEEKDAYS[7] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
  static constexpr const char* MONTHS[12] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                             "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
  if (out == nullptr || cap == 0) return;
  out[0] = '\0';
  struct tm local = {};
  if (when <= 0 || !localtime_r(&when, &local)) {
    std::snprintf(out, cap, "%s", NO_TIME);
    return;
  }
  char hm[16];
  ha_calendar::format_hm(hm, sizeof(hm), local.tm_hour, local.tm_min, use_12h);
  if (use_12h) {
    // Unlike the Calendar, there is no separate unit label to carry AM / PM.
    const size_t len = std::strlen(hm);
    std::snprintf(hm + len, sizeof(hm) - len, "%s", local.tm_hour < 12 ? " AM" : " PM");
  }
  const time_t today = ha_calendar::today_midnight(now);
  const time_t tomorrow = today != 0 ? detail::shift_days(today, 1) : 0;
  const time_t yesterday = today != 0 ? detail::shift_days(today, -1) : 0;
  const time_t week = today != 0 ? detail::shift_days(today, -6) : 0;
  if (today != 0 && when >= today && when < tomorrow) {
    std::snprintf(out, cap, "%s", hm);
  } else if (yesterday != 0 && when >= yesterday && when < today) {
    std::snprintf(out, cap, "%s %s", detail::tr(tr, "yest."), hm);
  } else if (week != 0 && when >= week && when < today && local.tm_wday >= 0 && local.tm_wday < 7) {
    std::snprintf(out, cap, "%s %s", detail::tr(tr, WEEKDAYS[local.tm_wday]), hm);
  } else if (local.tm_mon >= 0 && local.tm_mon < 12) {
    std::snprintf(out, cap, "%d %s", local.tm_mday, MONTHS[local.tm_mon]);
  } else {
    std::snprintf(out, cap, "%s", NO_TIME);
  }
}

}  // namespace espcontrol::combined_presence

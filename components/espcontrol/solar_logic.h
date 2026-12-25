#pragma once

// Solar card logic shared by the legacy grid card (button_grid_solar.h,
// button_grid_solar_flow.h), native dependency reservation
// (page_card_dependencies.cpp) and the native page renderer. Standard library
// only: no LVGL, ESPHome or Home Assistant API types, and no allocation
// outside the std::string convenience wrappers used by the legacy card.

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>

namespace espcontrol::solar {

enum class Mode : uint8_t { LIVE, TODAY, FLOW };
// Order of the six optional sensors. Also the order the dependency graph
// reserves them in (state, then unit_of_measurement, per configured field).
enum Field : uint8_t { PRODUCTION, CONSUMPTION, NET, BATTERY, FROM_GRID, TO_GRID };
constexpr size_t FIELD_COUNT = 6;
struct FieldKey {
  const char *short_key, *long_key;
};
// Short keys keep saved configs inside the 255 character limit; long keys are
// read for configs saved before the abbreviation.
inline constexpr FieldKey FIELD_KEYS[FIELD_COUNT] = {{"p", "production"}, {"c", "consumption"},
                                                     {"n", "net"},        {"b", "battery"},
                                                     {"fg", "from_grid"}, {"tg", "to_grid"}};
// Matches the legacy card's string_ref_limited() caps.
constexpr size_t VALUE_MAX_LEN = 32;
constexpr size_t UNIT_MAX_LEN = 16;
// A stored entity is at most one 255 byte config field, plus "sensor.".
constexpr size_t ENTITY_BUFFER = 7 + 255 + 1;
constexpr size_t FLOW_TEXT_MAX = VALUE_MAX_LEN + 1 + UNIT_MAX_LEN;

constexpr uint32_t HERO_POSITIVE_COLOR = 0x5BD17A;
constexpr uint32_t HERO_NEGATIVE_COLOR = 0xFF6B6B;
constexpr uint32_t FLOW_COLOR_SOLAR = 0x50C878;
constexpr uint32_t FLOW_COLOR_HOME = 0x6699BB;
constexpr uint32_t FLOW_COLOR_BATTERY = 0x22C55E;
constexpr uint32_t FLOW_COLOR_EXPORT = 0x22C55E;
constexpr uint32_t FLOW_COLOR_IMPORT = 0xF87171;
constexpr uint32_t FLOW_COLOR_JUNCTION = 0x666666;
constexpr uint32_t FLOW_COLOR_SUBTEXT = 0x888888;
constexpr int FLOW_CENTER_R = 7;
constexpr int FLOW_LINE_WIDTH = 6;
constexpr int FLOW_ARC_WIDTH = 7;
// Ring sweep: 270 degrees from 135 to 45 (LVGL angles, 0 = 3 o'clock).
constexpr int FLOW_ARC_START = 135;
constexpr int FLOW_ARC_SWEEP = 270;

// Darken a colour by mixing with black (factor 0-100, 100 = black).
inline uint32_t darken(uint32_t c, int factor) {
  const int r = static_cast<int>((c >> 16) & 0xFF) * (100 - factor) / 100;
  const int g = static_cast<int>((c >> 8) & 0xFF) * (100 - factor) / 100;
  const int b = static_cast<int>(c & 0xFF) * (100 - factor) / 100;
  return (static_cast<uint32_t>(r) << 16) | (static_cast<uint32_t>(g) << 8) | static_cast<uint32_t>(b);
}

// ── Options ─────────────────────────────────────────────────────────────────

// First "name=value" item of a comma separated option string, undecoded.
// Entity ids never contain percent escapes, so the raw view is the value.
inline std::string_view option_raw(std::string_view options, std::string_view name) {
  if (name.empty()) return {};
  size_t start = 0;
  while (start < options.size()) {
    size_t end = options.find(',', start);
    if (end == std::string_view::npos) end = options.size();
    const auto item = options.substr(start, end - start);
    if (item.size() > name.size() && item[name.size()] == '=' && item.substr(0, name.size()) == name)
      return item.substr(name.size() + 1);
    start = end + 1;
  }
  return {};
}
// Short key first, then the long key when the short one is missing or empty.
inline std::string_view option(std::string_view options, const char *short_key, const char *long_key) {
  const auto value = option_raw(options, short_key);
  return value.empty() ? option_raw(options, long_key) : value;
}
// A flag is either a bare token ("inv") or a non-empty, non-"0" value
// ("invert_production=1", which is what the web editor writes).
inline bool option_flag(std::string_view options, std::string_view name) {
  if (name.empty()) return false;
  size_t start = 0;
  while (start <= options.size()) {
    size_t end = options.find(',', start);
    if (end == std::string_view::npos) end = options.size();
    if (options.substr(start, end - start) == name) return true;
    if (end >= options.size()) break;
    start = end + 1;
  }
  const auto value = option_raw(options, name);
  return !value.empty() && value != "0";
}
inline Mode parse_mode(std::string_view value) {
  return value == "today" ? Mode::TODAY : value == "flow" ? Mode::FLOW : Mode::LIVE;
}
inline Mode mode(std::string_view options) { return parse_mode(option(options, "m", "mode")); }
inline bool invert_production(std::string_view options) {
  return option_flag(options, "inv") || option_flag(options, "invert_production");
}

// strtod-compatible prefix parse of at most VALUE_MAX_LEN bytes (the legacy
// card stores no more). Non-finite results count as not numeric.
inline bool parse_number(std::string_view text, double &out) {
  char buffer[VALUE_MAX_LEN + 1];
  const size_t n = text.size() < VALUE_MAX_LEN ? text.size() : VALUE_MAX_LEN;
  std::memcpy(buffer, text.data(), n);
  buffer[n] = '\0';
  char *end = nullptr;
  const double value = std::strtod(buffer, &end);
  if (end == buffer || !std::isfinite(value)) return false;
  out = value;
  return true;
}
// Rated maximum output in kW; 0 when unset, invalid or not positive.
inline double max_power_kw(std::string_view options) {
  double value = 0.0;
  if (!parse_number(option(options, "mp", "max_power"), value) || value <= 0.0) return 0.0;
  return value;
}

// ── Entities ────────────────────────────────────────────────────────────────

// Entity ids may be stored without the "sensor." prefix to save config space;
// restore it when the value has no domain separator. Returns the length
// written to out (always NUL terminated), or 0 when raw is empty.
inline size_t expand_entity(std::string_view raw, char *out, size_t capacity) {
  if (!out || capacity == 0) return 0;
  out[0] = '\0';
  if (raw.empty()) return 0;
  const bool prefix = raw.find('.') == std::string_view::npos;
  const size_t needed = (prefix ? 7 : 0) + raw.size();
  if (needed + 1 > capacity) return 0;
  size_t n = 0;
  if (prefix) {
    std::memcpy(out, "sensor.", 7);
    n = 7;
  }
  std::memcpy(out + n, raw.data(), raw.size());
  n += raw.size();
  out[n] = '\0';
  return n;
}
inline std::string expand_entity(std::string_view raw) {
  if (raw.empty()) return {};
  if (raw.find('.') != std::string_view::npos) return std::string(raw);
  return "sensor." + std::string(raw);
}
struct EntityBuffer {
  char text[ENTITY_BUFFER]{};
  size_t size{0};
  std::string_view view() const { return {text, size}; }
};
inline std::string_view field_option(std::string_view options, Field field) {
  return option(options, FIELD_KEYS[field].short_key, FIELD_KEYS[field].long_key);
}
inline bool field_entity(std::string_view options, Field field, EntityBuffer &out) {
  out.size = expand_entity(field_option(options, field), out.text, sizeof(out.text));
  return out.size > 0;
}
inline bool field_configured(std::string_view options, Field field) {
  return !field_option(options, field).empty();
}
// Calls fn(Field, std::string_view entity) for each configured field, in
// FIELD_KEYS order. The view is only valid during the call.
template <typename Fn>
void for_each_entity(std::string_view options, Fn &&fn) {
  EntityBuffer buffer;
  for (size_t i = 0; i < FIELD_COUNT; ++i) {
    const auto field = static_cast<Field>(i);
    if (field_entity(options, field, buffer)) fn(field, buffer.view());
  }
}

// ── Values and formatting ───────────────────────────────────────────────────

// One sensor as the card sees it. Views are borrowed from the caller.
struct FieldValue {
  bool configured{false}, available{false};
  std::string_view value, unit;
};
using Fields = FieldValue[FIELD_COUNT];

// Copy at most max bytes (and capacity-1) without splitting a UTF-8 sequence.
inline void copy_text(char *out, size_t capacity, std::string_view text, size_t max = SIZE_MAX) {
  if (!out || capacity == 0) return;
  size_t n = text.size();
  if (n > max) n = max;
  if (n > capacity - 1) n = capacity - 1;
  if (n < text.size())
    while (n > 0 && (static_cast<unsigned char>(text[n]) & 0xC0) == 0x80) --n;
  std::memcpy(out, text.data(), n);
  out[n] = '\0';
}

// Format a solar quantity for modal rows, Today cards and Flow nodes:
//   - W/Wh with |v| >= 1000 → kW/kWh, exactly one decimal
//     (16823 W → "16.8" kW, 1500 Wh → "1.5" kWh, 1000 W → "1.0" kW)
//   - otherwise keep the unit, at most one decimal with trailing zeros
//     stripped (950 W → "950" W, 16.82 kWh → "16.8", 0.834 kW → "0.8").
inline void format_qty(double v, std::string_view unit, char *text, size_t text_capacity, char *out_unit,
                       size_t unit_capacity) {
  if ((unit == "W" || unit == "Wh") && (v >= 1000.0 || v <= -1000.0)) {
    copy_text(out_unit, unit_capacity, unit == "W" ? "kW" : "kWh");
    std::snprintf(text, text_capacity, "%.1f", v / 1000.0);
    return;
  }
  copy_text(out_unit, unit_capacity, unit, UNIT_MAX_LEN);
  char buffer[48];
  std::snprintf(buffer, sizeof(buffer), "%.1f", v);
  std::string_view s(buffer);
  const size_t dot = s.find('.');
  if (dot != std::string_view::npos) {
    const size_t last = s.find_last_not_of('0');
    if (last == dot)
      s = s.substr(0, dot);
    else if (last != std::string_view::npos)
      s = s.substr(0, last + 1);
  }
  copy_text(text, text_capacity, s);
}
inline std::string format_qty(double v, const std::string &unit, std::string &out_unit) {
  char text[48], converted[UNIT_MAX_LEN + 1];
  format_qty(v, unit, text, sizeof(text), converted, sizeof(converted));
  // Units longer than the cap only reach here from the legacy card, which
  // already limits them; keep them whole when unconverted.
  out_unit = (unit == "W" || unit == "Wh") && (v >= 1000.0 || v <= -1000.0) ? std::string(converted) : unit;
  return text;
}
// Live card "smart precision": one decimal when |v| < 10, none otherwise. No
// "+" prefix: the colour carries the sign and the number font lacks "+".
inline void format_value(double v, char *text, size_t capacity) {
  const double magnitude = v < 0 ? -v : v;
  std::snprintf(text, capacity, magnitude < 10.0 ? "%.1f" : "%.0f", v);
}

// ── Card face (Live / Today) ────────────────────────────────────────────────

struct Hero {
  bool has{false};
  int sign{1};  // 1 = surplus (green), -1 = importing (red)
  char text[48]{};
  char unit[UNIT_MAX_LEN + 1]{};
  const char *label{nullptr};  // translation key: "Live" or "Today"
};
inline const char *hero_label(Mode mode) { return mode == Mode::TODAY ? "Today" : "Live"; }
// Bottom label when nothing can be shown.
inline const char *placeholder_label(Mode mode) { return mode == Mode::TODAY ? "Solar Today" : "Solar"; }

// When scale_units is true, apply the kW/kWh + decimal rule (modal and Today
// cards); otherwise keep Live card smart precision with the raw unit.
inline void hero_set_value(Hero &h, double v, std::string_view unit, bool scale_units) {
  if (scale_units) {
    format_qty(v, unit, h.text, sizeof(h.text), h.unit, sizeof(h.unit));
  } else {
    format_value(v, h.text, sizeof(h.text));
    copy_text(h.unit, sizeof(h.unit), unit, UNIT_MAX_LEN);
  }
  h.sign = v >= 0 ? 1 : -1;
}
inline void hero_set_text(Hero &h, const FieldValue &f, int sign) {
  copy_text(h.text, sizeof(h.text), f.value, VALUE_MAX_LEN);
  copy_text(h.unit, sizeof(h.unit), f.unit, UNIT_MAX_LEN);
  h.sign = sign;
}

// Net cascade: the net sensor, else production − consumption (same unit),
// else production alone, else the first other available sensor.
inline Hero compute_hero(const Fields &f, Mode mode, bool invert_production, bool scale_units) {
  Hero h;
  const auto &production = f[PRODUCTION];
  double prod_v = 0.0;
  const bool prod_parsed = parse_number(production.value, prod_v);
  if (prod_parsed && invert_production) prod_v = -prod_v;
  const auto finish = [&]() {
    h.label = hero_label(mode);
    h.has = true;
    return h;
  };

  const auto &net = f[NET];
  if (net.available && !net.value.empty()) {
    double v = 0.0;
    if (parse_number(net.value, v))
      hero_set_value(h, v, net.unit, scale_units);
    else
      hero_set_text(h, net, net.value.substr(0, VALUE_MAX_LEN).find('-') == std::string_view::npos ? 1 : -1);
    return finish();
  }

  const auto &consumption = f[CONSUMPTION];
  double cons = 0.0;
  if (production.available && consumption.available && prod_parsed && parse_number(consumption.value, cons) &&
      production.unit.substr(0, UNIT_MAX_LEN) == consumption.unit.substr(0, UNIT_MAX_LEN)) {
    hero_set_value(h, prod_v - cons, production.unit, scale_units);
    return finish();
  }

  if (production.available && prod_parsed) {
    hero_set_value(h, prod_v, production.unit, scale_units);
    return finish();
  }

  for (const Field i : {CONSUMPTION, BATTERY, FROM_GRID, TO_GRID}) {
    const auto &field = f[i];
    if (!field.available || field.value.empty()) continue;
    double v = 0.0;
    if (parse_number(field.value, v))
      hero_set_value(h, v, field.unit, scale_units);
    else
      hero_set_text(h, field, 1);
    return finish();
  }
  return h;
}

// Battery corner text: raw state with the unit appended ("85%").
inline void battery_corner(const FieldValue &battery, char *out, size_t capacity) {
  if (!out || capacity == 0) return;
  out[0] = '\0';
  if (!battery.available || battery.value.empty()) return;
  char value[VALUE_MAX_LEN + 1], unit[UNIT_MAX_LEN + 1];
  copy_text(value, sizeof(value), battery.value, VALUE_MAX_LEN);
  copy_text(unit, sizeof(unit), battery.unit, UNIT_MAX_LEN);
  std::snprintf(out, capacity, "%s%s", value, unit);
}

// ── Breakdown modal rows ────────────────────────────────────────────────────

struct Row {
  Field field;
  const char *icon;   // icon name for find_icon()
  const char *label;  // translation key
  bool invert;        // only Production honours invert_production
};
// Net first, then Production, Consumption, To/From grid and Battery.
inline constexpr Row MODAL_ROWS[FIELD_COUNT] = {
    {NET, "Transmission Tower", "Net", false},
    {PRODUCTION, "Solar Power", "Production", true},
    {CONSUMPTION, "Home Lightning Bolt", "Consumption", false},
    {TO_GRID, "Arrow Up", "To Grid", false},
    {FROM_GRID, "Arrow Down", "From Grid", false},
    {BATTERY, "Battery", "Battery", false},
};
// "--" when unavailable, the raw value when not numeric, otherwise the
// scaled quantity followed by " unit" when there is a unit.
inline void row_text(const FieldValue &f, bool invert, char *out, size_t capacity) {
  if (!out || capacity == 0) return;
  if (!f.available) {
    copy_text(out, capacity, "--");
    return;
  }
  double v = 0.0;
  char value[48], unit[UNIT_MAX_LEN + 1];
  if (parse_number(f.value, v)) {
    if (invert) v = -v;
    format_qty(v, f.unit, value, sizeof(value), unit, sizeof(unit));
  } else {
    copy_text(value, sizeof(value), f.value, VALUE_MAX_LEN);
    copy_text(unit, sizeof(unit), f.unit, UNIT_MAX_LEN);
  }
  if (unit[0])
    std::snprintf(out, capacity, "%s %s", value, unit);
  else
    copy_text(out, capacity, value);
}
inline const char *modal_title(Mode mode) { return mode == Mode::TODAY ? "Solar Today" : "Solar Now"; }

// ── Flow diagram ────────────────────────────────────────────────────────────

// Value in kW: W is divided by 1000, any other unit is used as is; 0 when
// unavailable or not numeric.
inline double to_kw(const FieldValue &f, bool invert = false) {
  if (!f.available || f.value.empty()) return 0.0;
  double v = 0.0;
  if (!parse_number(f.value, v)) return 0.0;
  if (invert) v = -v;
  if (f.unit == "W") v /= 1000.0;
  return v;
}
// Node text: "--", the raw value, or "<qty> <unit>" (always with the space,
// as the legacy diagram drew it).
inline void flow_text(const FieldValue &f, bool invert, char *out, size_t capacity) {
  if (!out || capacity == 0) return;
  if (!f.available || f.value.empty()) {
    copy_text(out, capacity, "--");
    return;
  }
  double v = 0.0;
  if (!parse_number(f.value, v)) {
    copy_text(out, capacity, f.value, VALUE_MAX_LEN);
    return;
  }
  if (invert) v = -v;
  char value[48], unit[UNIT_MAX_LEN + 1];
  format_qty(v, f.unit, value, sizeof(value), unit, sizeof(unit));
  std::snprintf(out, capacity, "%s %s", value, unit);
}
inline int clamp_percent(int pct) { return pct < 0 ? 0 : pct > 100 ? 100 : pct; }

struct FlowNode {
  char text[FLOW_TEXT_MAX + 1]{};
  uint8_t percent{0};  // arc fill, 0..100
};
struct FlowFace {
  FlowNode solar, home, battery, grid;
  bool has_battery{false}, has_grid{false};
  bool exporting{false}, importing{false};
  uint32_t grid_text_color{FLOW_COLOR_EXPORT};
  const char *grid_label{"From Grid"};  // "To Grid" while exporting
};
// Rounds a percentage ratio to int after clamping in floating point, so huge
// or garbage sensor values never overflow the integer conversion.
inline int ratio_percent(double numerator, double denominator) {
  if (!(denominator > 0.0)) return 0;
  double pct = numerator / denominator * 100.0 + 0.5;
  if (!(pct > 0.0)) return 0;
  if (pct > 1000.0) pct = 1000.0;
  return static_cast<int>(pct);
}

inline FlowFace compute_flow(const Fields &f, bool invert_production, double max_power_kw) {
  FlowFace out;
  out.has_battery = f[BATTERY].configured;
  out.has_grid = f[FROM_GRID].configured || f[TO_GRID].configured;
  const double solar_kw = to_kw(f[PRODUCTION], false);
  const auto of_solar = [&](double kw) {
    if (solar_kw <= 0.001) return 0;
    return ratio_percent(std::fabs(kw), solar_kw);
  };
  // Solar: % of rated max when configured, otherwise a full ring.
  int solar_pct = 100;
  if (max_power_kw > 0.001) solar_pct = ratio_percent(std::fabs(solar_kw), max_power_kw);
  flow_text(f[PRODUCTION], false, out.solar.text, sizeof(out.solar.text));
  out.solar.percent = static_cast<uint8_t>(clamp_percent(solar_pct));
  // Home: share of the house's demand met by production right now.
  const double home_kw = to_kw(f[CONSUMPTION], false);
  int home_pct = 0;
  if (std::fabs(home_kw) > 0.001) {
    const double prod_abs = std::fabs(solar_kw), home_abs = std::fabs(home_kw);
    const double met = prod_abs < home_abs ? prod_abs : home_abs;
    home_pct = ratio_percent(met, home_abs);
  }
  flow_text(f[CONSUMPTION], false, out.home.text, sizeof(out.home.text));
  out.home.percent = static_cast<uint8_t>(clamp_percent(home_pct));
  // Battery: relative to production (the legacy diagram inverts it with production).
  if (out.has_battery) {
    flow_text(f[BATTERY], invert_production, out.battery.text, sizeof(out.battery.text));
    out.battery.percent = static_cast<uint8_t>(clamp_percent(of_solar(to_kw(f[BATTERY], invert_production))));
  }
  // Grid: export wins over import if both read positive (sensor glitch).
  if (out.has_grid) {
    const double to_kw_v = to_kw(f[TO_GRID], false), from_kw_v = to_kw(f[FROM_GRID], false);
    out.exporting = to_kw_v > 0.0;
    out.importing = !out.exporting && from_kw_v > 0.0;
    int pct = 0;
    if (out.exporting)
      pct = of_solar(to_kw_v);
    else if (out.importing && std::fabs(home_kw) > 0.001)
      pct = ratio_percent(std::fabs(from_kw_v), std::fabs(home_kw));
    out.grid.percent = static_cast<uint8_t>(clamp_percent(pct));
    if (out.exporting) {
      flow_text(f[TO_GRID], false, out.grid.text, sizeof(out.grid.text));
      out.grid_text_color = FLOW_COLOR_EXPORT;
    } else if (out.importing) {
      flow_text(f[FROM_GRID], false, out.grid.text, sizeof(out.grid.text));
      out.grid_text_color = FLOW_COLOR_IMPORT;
    }
    out.grid_label = out.exporting ? "To Grid" : "From Grid";
  }
  return out;
}

// Geometry of the diagram inside a W×H card (content-area coordinates, as the
// legacy card positioned its children).
struct FlowPoint {
  int x{0}, y{0};
};
struct FlowLine {
  int x{0}, y{0}, w{0}, h{0};
  bool used{false};
};
enum class FlowLabelSide : uint8_t { BELOW, ABOVE };
struct FlowLayout {
  bool two_by_two{false}, battery{false}, grid{false};
  int node_size{44};
  FlowPoint solar, home, battery_node, grid_node, center;
  bool center_used{false};
  FlowLine line_top, line_bot, line_left, line_right;
};
inline bool flow_two_by_two(int width, int height, bool has_battery, bool has_grid) {
  return width >= 180 && height >= 180 && (has_battery || has_grid);
}
inline FlowLine flow_line(int x1, int y1, int x2, int y2) {
  FlowLine line;
  line.used = true;
  if (x1 == x2) {
    line.x = x1 - FLOW_LINE_WIDTH / 2;
    line.y = y1;
    line.w = FLOW_LINE_WIDTH;
    line.h = y2 - y1;
  } else {
    line.x = x1;
    line.y = y1 - FLOW_LINE_WIDTH / 2;
    line.w = x2 - x1;
    line.h = FLOW_LINE_WIDTH;
  }
  return line;
}
inline FlowLayout flow_layout(int width, int height, bool two_by_two, bool has_battery) {
  FlowLayout l;
  l.two_by_two = two_by_two;
  const int offset_x = -static_cast<int>(width * 0.05f);
  int node = two_by_two ? static_cast<int>(width * 0.264f) : static_cast<int>(width * 0.432f);
  if (node < 44) node = 44;
  if (node > 90) node = 90;
  l.node_size = node;
  const int r = node / 2, cd = FLOW_CENTER_R * 2;
  const int cx = width / 2 + offset_x, cy = height / 2;
  const int grid_x = static_cast<int>(width * 0.18f) + offset_x;
  const int home_x = static_cast<int>(width * 0.82f) + offset_x;
  if (!two_by_two) {
    const int solar_y = static_cast<int>(height * 0.22f), home_y = static_cast<int>(height * 0.75f);
    l.line_top = flow_line(cx, solar_y + r, cx, home_y - r);
    l.solar = {cx, solar_y};
    l.home = {cx, home_y};
    return l;
  }
  l.grid = true;
  const int solar_y = static_cast<int>(height * 0.18f) + 10;
  const int bus_y = cy + 40;
  l.center_used = true;
  if (has_battery) {
    l.battery = true;
    const int solar_x = (cx + grid_x) / 2 + 15, junction = solar_x;
    l.line_top = flow_line(solar_x, solar_y + r, solar_x, bus_y - cd);
    l.line_bot = flow_line(home_x, solar_y + r, home_x, bus_y - r - cd);
    l.line_left = flow_line(grid_x + r, bus_y, junction - cd, bus_y);
    l.line_right = flow_line(junction + cd, bus_y, home_x - r, bus_y);
    l.center = {junction, bus_y};
    l.solar = {solar_x, solar_y};
    l.home = {home_x, bus_y};
    l.battery_node = {home_x, solar_y};
    l.grid_node = {grid_x, bus_y};
  } else {
    l.line_top = flow_line(cx, solar_y + r, cx, bus_y - cd);
    l.line_left = flow_line(grid_x + r, bus_y, cx - cd, bus_y);
    l.line_right = flow_line(cx + cd, bus_y, home_x - r, bus_y);
    l.center = {cx, bus_y};
    l.solar = {cx, solar_y};
    l.home = {home_x, bus_y};
    l.grid_node = {grid_x, bus_y};
  }
  return l;
}

}  // namespace espcontrol::solar

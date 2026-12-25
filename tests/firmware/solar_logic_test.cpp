// Shared Solar card logic: options, entity expansion, formatting, the Net
// cascade, modal rows and the Flow diagram maths.
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "solar_logic.h"

using namespace espcontrol::solar;

namespace {
bool eq(const char* a, const char* b) { return std::strcmp(a, b) == 0; }

FieldValue field(const char* value, const char* unit, bool available = true) {
  FieldValue f;
  f.configured = true;
  f.available = available;
  f.value = value;
  f.unit = unit;
  return f;
}

void options() {
  const std::string_view o = "m=today,p=solar_power,production=sensor.old,c=,consumption=sensor.home,inv";
  assert(option_raw(o, "m") == "today");
  assert(option_raw(o, "p") == "solar_power");
  assert(option_raw(o, "x").empty() && option_raw(o, "").empty());
  // Short key first; an empty short key falls back to the long key.
  assert(option(o, "p", "production") == "solar_power");
  assert(option(o, "c", "consumption") == "sensor.home");
  assert(mode(o) == Mode::TODAY);
  assert(mode("mode=flow") == Mode::FLOW && mode("") == Mode::LIVE && mode("m=bogus") == Mode::LIVE);
  assert(mode("m=,mode=today") == Mode::TODAY);
  // Flags: bare tokens, and the web editor's "invert_production=1".
  assert(invert_production(o));
  assert(invert_production("invert_production=1"));
  assert(invert_production("a=1,invert_production"));
  assert(!invert_production("invert_production=0") && !invert_production("invx") && !invert_production(""));
  assert(!invert_production("inverted=1"));
  // Max power: positive numbers only.
  assert(max_power_kw("mp=8.5") == 8.5 && max_power_kw("max_power=3") == 3.0);
  assert(max_power_kw("mp=0") == 0.0 && max_power_kw("mp=-2") == 0.0 && max_power_kw("mp=abc") == 0.0);
  assert(max_power_kw("") == 0.0 && max_power_kw("mp=nan") == 0.0 && max_power_kw("mp=inf") == 0.0);
}

void entities() {
  char buffer[ENTITY_BUFFER];
  assert(expand_entity("solar", buffer, sizeof(buffer)) == 12 && eq(buffer, "sensor.solar"));
  assert(expand_entity("input_number.x", buffer, sizeof(buffer)) == 14 && eq(buffer, "input_number.x"));
  assert(expand_entity("", buffer, sizeof(buffer)) == 0 && buffer[0] == '\0');
  assert(expand_entity("abcdef", buffer, 8) == 0);  // too small: nothing, never truncated
  assert(expand_entity("solar") == "sensor.solar" && expand_entity("a.b") == "a.b" && expand_entity("").empty());
  // A full-length field still fits the buffer.
  const std::string longest(255, 'a');
  assert(expand_entity(longest, buffer, sizeof(buffer)) == 262);

  std::vector<std::pair<Field, std::string>> seen;
  for_each_entity("tg=export,p=prod,production=ignored,consumption=sensor.home,b=,battery=batt,fg=",
                  [&](Field f, std::string_view id) { seen.emplace_back(f, std::string(id)); });
  assert(seen.size() == 4);
  assert(seen[0].first == PRODUCTION && seen[0].second == "sensor.prod");
  assert(seen[1].first == CONSUMPTION && seen[1].second == "sensor.home");
  assert(seen[2].first == BATTERY && seen[2].second == "sensor.batt");
  assert(seen[3].first == TO_GRID && seen[3].second == "sensor.export");
  size_t none = 0;
  for_each_entity("m=live", [&](Field, std::string_view) { ++none; });
  assert(none == 0);
  assert(field_configured("n=net", NET) && !field_configured("n=net", PRODUCTION));
}

void formatting() {
  char text[48], unit[UNIT_MAX_LEN + 1];
  const auto qty = [&](double v, const char* u) {
    format_qty(v, u, text, sizeof(text), unit, sizeof(unit));
    return std::string(text) + "|" + unit;
  };
  assert(qty(16823, "W") == "16.8|kW");
  assert(qty(1500, "Wh") == "1.5|kWh");
  assert(qty(1000, "W") == "1.0|kW");
  assert(qty(-2500, "W") == "-2.5|kW");
  assert(qty(950, "W") == "950|W");
  assert(qty(16.82, "kWh") == "16.8|kWh");
  assert(qty(0.834, "kW") == "0.8|kW");
  assert(qty(2.0, "kW") == "2|kW");
  assert(qty(-0.04, "kW") == "-0|kW");
  assert(qty(5, "") == "5|");
  std::string out_unit;
  assert(format_qty(1234.0, std::string("W"), out_unit) == "1.2" && out_unit == "kW");
  assert(format_qty(12.0, std::string("a very long unit name here"), out_unit) == "12" &&
         out_unit == "a very long unit name here");
  format_value(3.14159, text, sizeof(text));
  assert(eq(text, "3.1"));
  format_value(-12.6, text, sizeof(text));
  assert(eq(text, "-13"));
  format_value(1234.0, text, sizeof(text));
  assert(eq(text, "1234"));
  double v = 0;
  assert(parse_number("12.5 W", v) && v == 12.5);
  assert(!parse_number("", v) && !parse_number("on", v) && !parse_number("nan", v));
  // copy_text never splits a UTF-8 sequence.
  char small[4];
  copy_text(small, sizeof(small), "a\xc2\xb0" "C");
  assert(eq(small, "a\xc2\xb0"));
  copy_text(small, sizeof(small), "ab\xc2\xb0");
  assert(eq(small, "ab"));
  assert(darken(0xFFFFFF, 50) == 0x7F7F7F && darken(0x123456, 0) == 0x123456 && darken(0xABCDEF, 100) == 0);
}

void hero() {
  Fields f{};
  // Nothing configured: no hero, placeholder label.
  auto h = compute_hero(f, Mode::LIVE, false, false);
  assert(!h.has && eq(placeholder_label(Mode::LIVE), "Solar") && eq(placeholder_label(Mode::TODAY), "Solar Today"));
  // 1. Net wins, smart precision on Live, kW rule on Today.
  f[NET] = field("-1520", "W");
  f[PRODUCTION] = field("3000", "W");
  f[CONSUMPTION] = field("500", "W");
  h = compute_hero(f, Mode::LIVE, false, false);
  assert(h.has && eq(h.text, "-1520") && eq(h.unit, "W") && h.sign == -1 && eq(h.label, "Live"));
  h = compute_hero(f, Mode::TODAY, false, true);
  assert(eq(h.text, "-1.5") && eq(h.unit, "kW") && eq(h.label, "Today"));
  // A non-numeric net is shown verbatim; a "-" makes it red.
  f[NET] = field("n-a", "");
  h = compute_hero(f, Mode::LIVE, false, false);
  assert(eq(h.text, "n-a") && h.sign == -1);
  // 2. Unavailable net: production − consumption when the units match.
  f[NET] = field("", "W", false);
  h = compute_hero(f, Mode::LIVE, false, false);
  assert(eq(h.text, "2500") && eq(h.unit, "W") && h.sign == 1);
  // invert_production negates production first.
  h = compute_hero(f, Mode::LIVE, true, false);
  assert(eq(h.text, "-3500") && h.sign == -1);
  // 3. Different units: production alone.
  f[CONSUMPTION] = field("0.5", "kW");
  h = compute_hero(f, Mode::LIVE, false, false);
  assert(eq(h.text, "3000") && eq(h.unit, "W"));
  h = compute_hero(f, Mode::LIVE, false, true);
  assert(eq(h.text, "3.0") && eq(h.unit, "kW"));
  // Same units again: the difference, with one decimal below 10.
  f[PRODUCTION] = field("4.5", "kW");
  h = compute_hero(f, Mode::LIVE, false, false);
  assert(eq(h.text, "4.0") && eq(h.unit, "kW"));
  // 4. No production: the first other available sensor (consumption first).
  f[PRODUCTION] = field("", "", false);
  h = compute_hero(f, Mode::LIVE, false, false);
  assert(eq(h.text, "0.5") && eq(h.unit, "kW"));
  f[CONSUMPTION] = field("", "", false);
  f[BATTERY] = field("85", "%");
  h = compute_hero(f, Mode::LIVE, false, false);
  assert(eq(h.text, "85") && eq(h.unit, "%"));
  f[BATTERY] = field("charging", "");
  h = compute_hero(f, Mode::LIVE, false, false);
  assert(eq(h.text, "charging") && h.sign == 1);
  // Long values and units are capped like the legacy card's storage.
  Fields g{};
  g[NET] = field("123456789012345678901234567890123456789", "abcdefghijklmnopqrstuvwxyz");
  h = compute_hero(g, Mode::LIVE, false, false);
  assert(std::strlen(h.text) == VALUE_MAX_LEN && std::strlen(h.unit) == UNIT_MAX_LEN);
  // Battery corner.
  char corner[64];
  battery_corner(field("85", "%"), corner, sizeof(corner));
  assert(eq(corner, "85%"));
  battery_corner(field("85", "", false), corner, sizeof(corner));
  assert(eq(corner, ""));
}

void rows() {
  char text[FLOW_TEXT_MAX + 1];
  row_text(field("", "W", false), false, text, sizeof(text));
  assert(eq(text, "--"));
  row_text(field("1500", "W"), false, text, sizeof(text));
  assert(eq(text, "1.5 kW"));
  row_text(field("1500", "W"), true, text, sizeof(text));
  assert(eq(text, "-1.5 kW"));
  row_text(field("12", ""), false, text, sizeof(text));
  assert(eq(text, "12"));
  row_text(field("idle", "W"), false, text, sizeof(text));
  assert(eq(text, "idle W"));
  // Net first, then Production, Consumption, To Grid, From Grid, Battery.
  assert(MODAL_ROWS[0].field == NET && MODAL_ROWS[1].field == PRODUCTION && MODAL_ROWS[1].invert &&
         MODAL_ROWS[2].field == CONSUMPTION && MODAL_ROWS[3].field == TO_GRID && MODAL_ROWS[4].field == FROM_GRID &&
         MODAL_ROWS[5].field == BATTERY);
  for (size_t i = 0; i < FIELD_COUNT; ++i) assert(MODAL_ROWS[i].invert == (i == 1));
  assert(eq(modal_title(Mode::TODAY), "Solar Today") && eq(modal_title(Mode::LIVE), "Solar Now") &&
         eq(modal_title(Mode::FLOW), "Solar Now"));
}

void flow() {
  Fields f{};
  f[PRODUCTION] = field("2000", "W");
  f[CONSUMPTION] = field("1.0", "kW");
  auto face = compute_flow(f, false, 0.0);
  assert(eq(face.solar.text, "2.0 kW") && face.solar.percent == 100);  // no max power: full ring
  assert(eq(face.home.text, "1 kW") && face.home.percent == 100);
  assert(!face.has_battery && !face.has_grid && face.grid.text[0] == '\0');
  face = compute_flow(f, false, 8.0);
  assert(face.solar.percent == 25);
  face = compute_flow(f, false, 1.0);
  assert(face.solar.percent == 100);  // capped
  // The home only partly covered by production.
  f[CONSUMPTION] = field("4000", "W");
  face = compute_flow(f, false, 0.0);
  assert(face.home.percent == 50);
  // Export: % of production, green, "To Grid".
  f[TO_GRID] = field("500", "W");
  f[FROM_GRID] = field("0", "W");
  face = compute_flow(f, false, 0.0);
  assert(face.has_grid && face.exporting && !face.importing && face.grid.percent == 25 &&
         eq(face.grid.text, "500 W") && face.grid_text_color == FLOW_COLOR_EXPORT && eq(face.grid_label, "To Grid"));
  // Import: % of consumption, red, "From Grid".
  f[TO_GRID] = field("0", "W");
  f[FROM_GRID] = field("3000", "W");
  face = compute_flow(f, false, 0.0);
  assert(face.importing && face.grid.percent == 75 && eq(face.grid.text, "3.0 kW") &&
         face.grid_text_color == FLOW_COLOR_IMPORT && eq(face.grid_label, "From Grid"));
  // Idle: no text, "From Grid".
  f[FROM_GRID] = field("0", "W");
  face = compute_flow(f, false, 0.0);
  assert(!face.exporting && !face.importing && face.grid.text[0] == '\0' && face.grid.percent == 0);
  // Battery follows invert_production; relative to production.
  f[BATTERY] = field("1000", "W");
  face = compute_flow(f, true, 0.0);
  assert(face.has_battery && eq(face.battery.text, "-1.0 kW") && face.battery.percent == 50);
  // Unavailable production: "--", empty rings except Solar's full default.
  f[PRODUCTION] = field("", "", false);
  face = compute_flow(f, false, 0.0);
  assert(eq(face.solar.text, "--") && face.solar.percent == 100 && face.battery.percent == 0);
  assert(to_kw(field("1500", "W")) == 1.5 && to_kw(field("2", "kW")) == 2.0 && to_kw(field("x", "W")) == 0.0);
}

void layout() {
  assert(!flow_two_by_two(179, 400, true, true) && !flow_two_by_two(200, 200, false, false));
  assert(flow_two_by_two(200, 200, false, true) && flow_two_by_two(180, 180, true, false));
  // Small card: vertical Solar → Home.
  auto l = flow_layout(150, 150, false, true);
  assert(!l.two_by_two && !l.battery && !l.grid && !l.center_used && l.node_size == 64);
  assert(l.solar.x == 68 && l.solar.y == 33 && l.home.x == 68 && l.home.y == 112);
  assert(l.line_top.used && l.line_top.x == 65 && l.line_top.y == 65 && l.line_top.w == 6 && l.line_top.h == 15);
  assert(!l.line_bot.used && !l.line_left.used && !l.line_right.used);
  // Large card with a battery.
  l = flow_layout(320, 320, true, true);
  assert(l.two_by_two && l.battery && l.grid && l.center_used && l.node_size == 84);
  assert(l.solar.x == 107 && l.solar.y == 67 && l.battery_node.x == 246 && l.battery_node.y == 67);
  assert(l.home.x == 246 && l.home.y == 200 && l.grid_node.x == 41 && l.grid_node.y == 200);
  assert(l.center.x == 107 && l.center.y == 200);
  assert(l.line_left.x == 83 && l.line_left.y == 197 && l.line_left.w == 10 && l.line_left.h == 6);
  assert(l.line_bot.used && l.line_bot.y == 109 && l.line_bot.h == 35);
  // Without a battery: Solar top centre.
  l = flow_layout(320, 320, true, false);
  assert(!l.battery && l.solar.x == 144 && l.center.x == 144 && !l.line_bot.used);
  // Node size is clamped to 44..90.
  assert(flow_layout(60, 60, false, false).node_size == 44 && flow_layout(480, 480, false, false).node_size == 90);
}
}  // namespace

int main() {
  options();
  entities();
  formatting();
  hero();
  rows();
  flow();
  layout();
  std::puts("solar_logic_test passed");
  return 0;
}

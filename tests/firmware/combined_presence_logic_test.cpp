// Shared Combined Presence card logic: entity and name lists, badge text,
// presence states, the summary, badge layout and history timestamps.
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

#include "combined_presence_logic.h"

using namespace espcontrol::combined_presence;

namespace {
bool eq(const char* a, const char* b) { return std::strcmp(a, b) == 0; }

void set_tz(const char* tz) {
  setenv("TZ", tz, 1);
  tzset();
}

time_t local(int year, int month, int day, int hour, int minute) {
  struct tm t = {};
  t.tm_year = year - 1900;
  t.tm_mon = month - 1;
  t.tm_mday = day;
  t.tm_hour = hour;
  t.tm_min = minute;
  t.tm_isdst = -1;
  return std::mktime(&t);
}

std::vector<std::string> entities(std::string_view list) {
  std::vector<std::string> out;
  const size_t n = for_each_entity(list, [&](std::string_view e) { out.emplace_back(e); });
  assert(n == out.size());
  return out;
}

void entity_lists() {
  assert((entities("a.x, ,b.y,c.z,d.w,e.v") == std::vector<std::string>{"a.x", "b.y", "c.z", "d.w"}));
  assert((entities(" switch.a ,,switch.b") == std::vector<std::string>{"switch.a", "switch.b"}));
  assert(entities("").empty() && entities(" , ,").empty());
  assert(entities("a.x,b.y,c.z,d.w,e.v,f.u").size() == MAX_PEOPLE);
  // Index helper matches the walker, so names line up with the kept entities.
  assert(entity_at("a.x,,b.y", 1) == "b.y" && entity_at("a.x", 1).empty());
  assert(count_entities("a.x,,b.y, ,c.z,d.w,e.v") == 4);
}

void names() {
  assert(name_at("M,J,E", 0) == "M");
  assert(name_at("M,J,E", 1) == "J");
  assert(name_at("M, J ,E", 1) == "J");
  assert(name_at("M", 2).empty());
  assert(name_at("", 0).empty());
  assert(name_at("M,,E", 1).empty() && name_at("M,,E", 2) == "E");
}

void badges() {
  char out[16];
  badge_text("", "switch.kim_presence", out, sizeof(out));
  assert(eq(out, "K"));
  badge_text("Alex", "switch.alex_presence", out, sizeof(out));
  assert(eq(out, "Al"));
  badge_text("\xC3\x89", "switch.x", out, sizeof(out));  // "É"
  assert(eq(out, "\xC3\x89"));
  badge_text("\xC3\x89lise", "switch.x", out, sizeof(out));  // "Él"
  assert(eq(out, "\xC3\x89l"));
  badge_text("  J ", "switch.x", out, sizeof(out));
  assert(eq(out, "J"));
  badge_text("", "nodot", out, sizeof(out));
  assert(eq(out, "N"));
  badge_text("", "", out, sizeof(out));
  assert(eq(out, "?"));
  badge_text("", "person._x", out, sizeof(out));
  assert(eq(out, "_"));
  // Tiny buffers never overflow and never split a UTF-8 sequence.
  char tiny[2];
  badge_text("\xC3\x89", "switch.x", tiny, sizeof(tiny));
  assert(eq(tiny, "X"));  // the name doesn't fit: fall back to the entity letter
  badge_text("ab", "switch.x", tiny, sizeof(tiny));
  assert(eq(tiny, "a"));
}

void presence() {
  assert(presence_from_state("on") == Presence::HOME);
  assert(presence_from_state("home") == Presence::HOME);
  assert(presence_from_state("detected") == Presence::HOME);
  assert(presence_from_state("off") == Presence::AWAY);
  assert(presence_from_state("not_home") == Presence::AWAY);
  assert(presence_from_state("Work") == Presence::AWAY);
  assert(presence_from_state("unavailable") == Presence::UNAVAILABLE);
  assert(presence_from_state("unknown") == Presence::UNAVAILABLE);
  assert(presence_from_state("") == Presence::UNAVAILABLE);
}

void summary() {
  Presence all_home[3] = {Presence::HOME, Presence::HOME, Presence::HOME};
  Summary s = summarize(all_home, 3);
  assert(s.home == 3 && s.known == 3 && s.total == 3);
  assert(eq(summary_key(s), "All home"));
  Presence away[3] = {Presence::AWAY, Presence::AWAY, Presence::AWAY};
  assert(eq(summary_key(summarize(away, 3)), "Nobody home"));
  Presence two[3] = {Presence::HOME, Presence::AWAY, Presence::HOME};
  assert(eq(summary_key(summarize(two, 3)), "%d home"));
  assert(summarize(two, 3).home == 2);
  Presence gone[3] = {Presence::UNAVAILABLE, Presence::UNAVAILABLE, Presence::UNAVAILABLE};
  assert(summary_key(summarize(gone, 3)) == nullptr);
  assert(summary_key(Summary{0, 0, 0}) == nullptr);
  // One unknown person: "All home" is not claimed for the others.
  Presence partial[3] = {Presence::HOME, Presence::HOME, Presence::UNAVAILABLE};
  assert(eq(summary_key(summarize(partial, 3)), "%d home"));
  Presence partial_away[2] = {Presence::AWAY, Presence::UNAVAILABLE};
  assert(eq(summary_key(summarize(partial_away, 2)), "Nobody home"));
  assert(summarize(nullptr, 3).total == 0);
  char buf[32];
  summary_text(summarize(two, 3), buf, sizeof(buf));
  assert(eq(buf, "2 home"));
  summary_text(summarize(gone, 3), buf, sizeof(buf));
  assert(eq(buf, "--"));
  summary_text(summarize(all_home, 3), buf, sizeof(buf));
  assert(eq(buf, "All home"));
}

bool inside(const BadgeSlot& s, int w, int h) {
  return s.r > 0 && s.cx - s.r >= 0 && s.cy - s.r >= 0 && s.cx + s.r <= w && s.cy + s.r <= static_cast<int>(h * 0.78);
}

void layout_case(int16_t w, int16_t h) {
  for (size_t n = 1; n <= MAX_PEOPLE; ++n) {
    BadgeSlot slots[MAX_PEOPLE];
    assert(badge_layout(n, w, h, slots) == n);
    for (size_t i = 0; i < n; ++i) {
      assert(inside(slots[i], w, h));
      for (size_t j = i + 1; j < n; ++j) {
        const double dx = slots[i].cx - slots[j].cx, dy = slots[i].cy - slots[j].cy;
        assert(std::sqrt(dx * dx + dy * dy) > slots[i].r + slots[j].r);
      }
    }
  }
}

void layout() {
  layout_case(140, 140);
  layout_case(290, 140);
  layout_case(140, 290);
  layout_case(96, 96);
  layout_case(480, 480);
  BadgeSlot slots[MAX_PEOPLE];
  assert(badge_layout(1, 140, 140, slots) == 1);
  assert(slots[0].r == 42 && slots[0].cx == 70);
  assert(badge_layout(2, 140, 140, slots) == 2 && slots[0].cy == slots[1].cy && slots[0].cx < slots[1].cx);
  assert(badge_layout(3, 140, 140, slots) == 3 && slots[0].cy == slots[1].cy && slots[2].cy > slots[0].cy);
  assert(slots[2].cx == 70);
  assert(badge_layout(4, 140, 140, slots) == 4 && slots[0].cy == slots[1].cy && slots[2].cy == slots[3].cy);
  assert(slots[0].cx == slots[2].cx && slots[1].cx == slots[3].cx);
  // Degenerate input never produces slots.
  assert(badge_layout(0, 140, 140, slots) == 0);
  assert(badge_layout(5, 140, 140, slots) == 4);
  assert(badge_layout(2, 0, 140, slots) == 0 && badge_layout(2, 140, -5, slots) == 0);
  assert(badge_layout(2, 140, 140, nullptr) == 0);
}

void history() {
  char out[96];
  assert(history_entity("switch.alex_presence", true, out, sizeof(out)));
  assert(eq(out, "input_datetime.alex_presence_last_arrived"));
  assert(history_entity("switch.alex_presence", false, out, sizeof(out)));
  assert(eq(out, "input_datetime.alex_presence_last_away"));
  assert(history_entity("person.e", false, out, sizeof(out)) && eq(out, "input_datetime.e_last_away"));
  assert(!history_entity("nodot", true, out, sizeof(out)) && out[0] == '\0');
  assert(!history_entity("switch.", true, out, sizeof(out)));
  char small[20];
  assert(!history_entity("switch.alex_presence", true, small, sizeof(small)) && small[0] == '\0');

  time_t when = 0;
  assert(!parse_history("1970-01-01 00:00:00", when));
  assert(!parse_history("garbage", when));
  assert(!parse_history("", when));
  assert(!parse_history("unknown", when));
  assert(!parse_history("2199-01-01 00:00:00", when));
  assert(parse_history("2026-12-22 08:42:00", when));
  assert(when == local(2026, 12, 22, 8, 42));
}

void when_text() {
  set_tz("EST5EDT,M3.2.0,M11.1.0");
  const time_t now = local(2026, 12, 22, 15, 10);
  char out[32];
  format_when(local(2026, 12, 22, 8, 42), now, false, out, sizeof(out));
  assert(eq(out, "8:42"));
  format_when(local(2026, 12, 22, 20, 5), now, true, out, sizeof(out));  // same day, later (clock skew)
  assert(eq(out, "8:05 PM"));
  format_when(local(2026, 12, 22, 8, 42), now, true, out, sizeof(out));
  assert(eq(out, "8:42 AM"));
  format_when(local(2026, 12, 22, 0, 7), now, true, out, sizeof(out));
  assert(eq(out, "12:07 AM"));
  format_when(local(2026, 12, 22, 12, 30), now, true, out, sizeof(out));
  assert(eq(out, "12:30 PM"));
  format_when(local(2026, 12, 21, 23, 15), now, false, out, sizeof(out));
  assert(std::strncmp(out, "yest.", 5) == 0 && eq(out, "yest. 23:15"));
  format_when(local(2026, 12, 21, 23, 15), now, true, out, sizeof(out));
  assert(eq(out, "yest. 11:15 PM"));
  format_when(local(2026, 12, 19, 7, 0), now, false, out, sizeof(out));  // Saturday
  assert(eq(out, "Sat 7:00"));
  format_when(local(2026, 12, 19, 7, 0), now, true, out, sizeof(out));
  assert(eq(out, "Sat 7:00 AM"));
  format_when(local(2026, 11, 22, 19, 0), now, true, out, sizeof(out));  // date form has no time
  assert(eq(out, "22 Nov"));
  format_when(local(2026, 11, 22, 7, 0), now, false, out, sizeof(out));
  assert(eq(out, "22 Nov"));
  format_when(0, now, false, out, sizeof(out));
  assert(eq(out, "\xE2\x80\x94"));
  format_when(local(2026, 12, 23, 9, 0), now, false, out, sizeof(out));  // future date
  assert(eq(out, "23 Dec"));
  // Translation hook.
  auto tr = [](const char* s) -> const char* {
    if (std::strcmp(s, "yest.") == 0) return "hier";
    if (std::strcmp(s, "Sat") == 0) return "sam.";
    return s;
  };
  format_when(local(2026, 12, 21, 23, 15), now, false, out, sizeof(out), tr);
  assert(eq(out, "hier 23:15"));
  format_when(local(2026, 12, 19, 7, 0), now, false, out, sizeof(out), tr);
  assert(eq(out, "sam. 7:00"));
  // Small buffer stays terminated.
  char tiny[4];
  format_when(local(2026, 12, 21, 23, 15), now, false, tiny, sizeof(tiny));
  assert(std::strlen(tiny) < sizeof(tiny));
  set_tz("UTC");
}
}  // namespace

int main() {
  entity_lists();
  names();
  badges();
  presence();
  summary();
  layout();
  history();
  when_text();
  std::puts("combined_presence_logic_test passed");
  return 0;
}

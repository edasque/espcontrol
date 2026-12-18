#include "ha_calendar_logic.h"

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

using namespace espcontrol::ha_calendar;

namespace {
void set_tz(const char *tz) {
  setenv("TZ", tz, 1);
  tzset();
}

std::vector<std::string> entities(std::string_view list, size_t cap = MAX_ENTITIES_PER_CARD, size_t *invalid = nullptr) {
  std::vector<std::string> out;
  for_each_entity(list, cap, [&](std::string_view id) { out.emplace_back(id); }, invalid);
  return out;
}

void entity_parsing() {
  assert(entity_id_valid("calendar.work"));
  assert(entity_id_valid("calendar.a_1"));
  assert(!entity_id_valid("calendar."));
  assert(!entity_id_valid("calendar.Work"));
  assert(!entity_id_valid("calendar.wo-rk"));
  assert(!entity_id_valid("calendar.wo'rk"));
  assert(!entity_id_valid("sensor.work"));
  assert(!entity_id_valid(""));
  size_t invalid = 0;
  auto list = entities(" calendar.a , calendar.b,,calendar.C, sensor.x ,calendar.c ", MAX_ENTITIES_PER_CARD, &invalid);
  assert((list == std::vector<std::string>{"calendar.a", "calendar.b", "calendar.c"}));
  assert(invalid == 2);
  assert(entities("").empty());
  assert(entities(" , ,").empty());
  list = entities("calendar.a,calendar.b,calendar.c,calendar.d,calendar.e,calendar.f,calendar.g,calendar.h");
  assert(list.size() == MAX_ENTITIES_PER_CARD && list.back() == "calendar.f");
  assert(entities("calendar.a,calendar.b,calendar.c,calendar.d,calendar.e,calendar.f,calendar.g", SIZE_MAX).size() == 7);
  // The two-argument form applies the per-card cap.
  size_t count = 0;
  assert(for_each_entity("calendar.a,calendar.b,calendar.c,calendar.d,calendar.e,calendar.f,calendar.g",
                         [&](std::string_view) { ++count; }) == MAX_ENTITIES_PER_CARD);
  assert(count == MAX_ENTITIES_PER_CARD);
}

void urgent_minutes() {
  assert(normalize_urgent_minutes("") == 5);
  assert(normalize_urgent_minutes("1") == 1);
  assert(normalize_urgent_minutes("2") == 2);
  assert(normalize_urgent_minutes("3") == 3);
  assert(normalize_urgent_minutes("10") == 10);
  assert(normalize_urgent_minutes("4") == 5);
  assert(normalize_urgent_minutes("abc") == 5);
  assert(normalize_urgent_minutes("-1") == 5);
  assert(normalize_urgent_minutes(" 3") == 3);
  assert(normalize_urgent_minutes("99999999999999") == 5);
}

void timestamps() {
  time_t epoch = 0;
  set_tz("UTC0");
  assert(parse_local_timestamp("2026-06-04 10:30:00", epoch) && epoch == 1780569000);
  assert(parse_local_timestamp("2026-06-04T10:30:00", epoch) && epoch == 1780569000);
  // Explicit offsets and Z are timezone independent.
  set_tz("EST5EDT,M3.2.0,M11.1.0");
  assert(parse_local_timestamp("2026-06-04T10:30:00Z", epoch) && epoch == 1780569000);
  assert(parse_local_timestamp("2026-06-04T12:30:00+02:00", epoch) && epoch == 1780569000);
  assert(parse_local_timestamp("2026-06-04T06:30:00-04:00", epoch) && epoch == 1780569000);
  // Naive values are local wall time: EDT is UTC-4 in June, EST UTC-5 in January.
  assert(parse_local_timestamp("2026-06-04 06:30:00", epoch) && epoch == 1780569000);
  assert(parse_local_timestamp("2026-01-15 05:00:00", epoch) && epoch == 1768471200);
  // DST edges: 2026-03-08 02:30 does not exist locally; 01:30 on 2026-11-01 is
  // ambiguous. mktime must still produce a value within an hour of either reading.
  assert(parse_local_timestamp("2026-03-08 01:59:00", epoch) && epoch == 1772953140);
  assert(parse_local_timestamp("2026-03-08 03:00:00", epoch) && epoch == 1772953200);
  time_t gap = 0;
  assert(parse_local_timestamp("2026-03-08 02:30:00", gap));
  assert(gap >= 1772953140 - 3600 && gap <= 1772953200 + 3600);
  time_t ambiguous = 0;
  assert(parse_local_timestamp("2026-11-01 01:30:00", ambiguous));
  assert(ambiguous == 1793511000 || ambiguous == 1793514600);
  set_tz("CET-1CEST,M3.5.0,M10.5.0/3");
  assert(parse_local_timestamp("2026-06-04 12:30:00", epoch) && epoch == 1780569000);
  // Malformed values are rejected without touching the output.
  epoch = 42;
  assert(!parse_local_timestamp("", epoch));
  assert(!parse_local_timestamp("2026/06/04 10:30:00", epoch));
  assert(!parse_local_timestamp("2026-06-04", epoch));
  assert(!parse_local_timestamp("2026-06-04 1a:30:00", epoch));
  assert(!parse_local_timestamp("2026-06-04T10:30:00+0200", epoch));
  assert(epoch == 42);
  set_tz("UTC0");
}

std::string countdown(int64_t secs) {
  char buf[32];
  countdown_text(secs, buf, sizeof(buf));
  return buf;
}
std::string face_text(int64_t secs) {
  char num[16], unit[16];
  face_countdown(secs, num, sizeof(num), unit, sizeof(unit));
  return std::string(num) + "|" + unit;
}

void countdowns() {
  assert(countdown(0) == "1 min");
  assert(countdown(59) == "1 min");
  assert(countdown(60) == "1 min");
  assert(countdown(119) == "1 min");
  assert(countdown(120) == "2 min");
  assert(countdown(3599) == "59 min");
  assert(countdown(3600) == "1h");
  assert(countdown(3660) == "1h 1m");
  assert(countdown(48 * 3600 - 1) == "47h 59m");
  assert(countdown(48 * 3600) == "2 days");
  char num[4], unit[3];
  format_countdown(5 * 86400 + 5, num, sizeof(num), unit, sizeof(unit));
  assert(std::string(num) == "5" && std::string(unit) == "da");  // bounded writes
  format_countdown(7200, num, sizeof(num), unit, sizeof(unit));
  assert(std::string(num) == "2" && std::string(unit) == "hr");
  assert(face_text(30) == "1|min");
  assert(face_text(3599) == "59|min");
  assert(face_text(3600) == "1|h");
  assert(face_text(6660) == "1|h 51m");
  assert(face_text(48 * 3600) == "2|days");
}

void clock_formats() {
  char buf[8];
  format_hm(buf, sizeof(buf), 14, 5, false);
  assert(std::string(buf) == "14:05");
  format_hm(buf, sizeof(buf), 14, 5, true);
  assert(std::string(buf) == "2:05");
  format_hm(buf, sizeof(buf), 0, 0, true);
  assert(std::string(buf) == "12:00");
  format_hm(buf, sizeof(buf), 0, 0, false);
  assert(std::string(buf) == "0:00");
  format_hm(buf, sizeof(buf), 12, 30, true);
  assert(std::string(buf) == "12:30");
}

void day_window() {
  set_tz("EST5EDT,M3.2.0,M11.1.0");
  const time_t now = 1780569000;  // 2026-06-04 06:30 EDT
  const time_t today = today_midnight(now), tomorrow = tomorrow_midnight(now);
  assert(local_datetime_string(today) == "2026-06-04 00:00:00");
  assert(local_datetime_string(tomorrow) == "2026-06-05 00:00:00");
  assert(tomorrow - today == 86400);
  // A spring-forward day is 23 hours long.
  const time_t spring = 1772971200;  // 2026-03-08 08:00 EDT
  assert(tomorrow_midnight(spring) - today_midnight(spring) == 23 * 3600);
  assert(local_datetime_string(today_midnight(spring)) == "2026-03-08 00:00:00");
  char small[8];
  local_datetime_string(now, small, sizeof(small));
  assert(std::strlen(small) == 7);
  set_tz("UTC0");
}

void templates() {
  const auto text = response_template("calendar.family");
  assert(text.find("{% set e='calendar.family' %}") != std::string::npos);
  assert(text.find("[:64]") != std::string::npos);
  assert(text.find("<=2038") != std::string::npos);
  assert(text.find("{{ ns.out }}") != std::string::npos);
}

void parsing() {
  Event events[4];
  assert(parse_events("", events, 4) == 0);
  assert(parse_events("garbage\nno|pipes\n1|x|bad\n", events, 4) == 0);
  assert(parse_events("10|20|A", events, 0) == 0);
  assert(parse_events("10|20|A", nullptr, 4) == 0);
  size_t count = parse_events("\r\n300|400|Late\n100|200|Early\r\nbad|line|x\n150|250|\n", events, 4);
  assert(count == 3);
  assert(events[0].start == 300 && events[0].end == 400 && std::string(events[0].title) == "Late");
  assert(events[1].start == 100 && std::string(events[1].title) == "Early");
  assert(events[2].start == 150 && events[2].title[0] == '\0');
  sort_events(events, count);
  assert(events[0].start == 100 && events[1].start == 150 && events[2].start == 300);
  // Garbage epochs that could overflow countdown arithmetic are dropped.
  assert(parse_events("-9000000000000000000|1|Bad\n9000000000000000000|1|Bad\n1|9000000000000000000|Bad\n", events, 4) == 0);
  // Titles may contain separators.
  count = parse_events("1|2|a|b", events, 4);
  assert(count == 1 && std::string(events[0].title) == "a|b");
  // Over cap stops at the cap.
  count = parse_events("1|2|a\n3|4|b\n5|6|c\n7|8|d\n9|10|e\n", events, 4);
  assert(count == 4 && events[3].start == 7);
  // UTF-8 truncation never splits a code point.
  std::string title(63, 'x');
  title += "\xC3\xA9tail";
  count = parse_events("1|2|" + title, events, 1);
  assert(count == 1 && std::strlen(events[0].title) == 63);
  // Payload beyond the response limit is ignored, even if a later line is valid.
  std::string payload;
  while (payload.size() < RESPONSE_MAX_LEN - 20) payload += "1|2|abcdefghij\n";
  const size_t before = parse_events(payload, events, 4);
  assert(before == 4);
  std::vector<Event> many(400);
  const size_t within = parse_events(payload, many.data(), many.size());
  std::string tail = payload + std::string(64, 'z') + "\n5|6|after\n";
  assert(parse_events(tail, many.data(), many.size()) <= within + 1);
  for (size_t i = 0; i < parse_events(tail, many.data(), many.size()); ++i) assert(many[i].start != 5);
  // A NUL terminates the payload like the legacy C-string parser.
  count = parse_events(std::string_view("1|2|a\0\n3|4|b", 12), events, 4);
  assert(count == 1);
}

void summaries() {
  Event events[4] = {};
  events[0] = {100, 200, "Past"};
  events[1] = {900, 1000, "Next"};
  events[2] = {400, 700, "Running"};
  events[3] = {800, 1200, "Later"};
  auto summary = summarize(events, 4, 500);
  assert(summary.next_valid && summary.next_start == 800 && summary.next_title == "Later");
  assert(summary.active_valid && summary.active_start == 400 && summary.active_end == 700);
  summary = summarize(events, 4, 2000);
  assert(!summary.next_valid && !summary.active_valid);
}

struct FaceCase {
  const char *name;
  std::vector<EntityInput> entities;
  bool fetch_done;
  PollSummary poll;
  bool current;
  int64_t now;
  Phase phase;
  int64_t seconds;
  const char *title;
};

void faces() {
  constexpr int64_t T = 1800000000;  // valid wall clock
  const EntityInput off{true, false, "Standup", static_cast<time_t>(T + 3600), static_cast<time_t>(T + 5400)};
  const EntityInput running{true, true, "Review", static_cast<time_t>(T - 600), static_cast<time_t>(T + 1800)};
  const EntityInput fresh{true, true, "Kickoff", static_cast<time_t>(T - 60), static_cast<time_t>(T + 3600)};
  const EntityInput unavailable{false, false, "", 0, 0};
  const EntityInput no_event{true, false, "", 0, 0};
  PollSummary next_poll;
  next_poll.next_valid = true;
  next_poll.next_start = static_cast<time_t>(T + 1200);
  next_poll.next_title = "Planning";
  PollSummary urgent_poll = next_poll;
  urgent_poll.next_start = static_cast<time_t>(T + 240);
  PollSummary active_poll;
  active_poll.active_valid = true;
  active_poll.active_start = static_cast<time_t>(T - 900);
  active_poll.active_end = static_cast<time_t>(T + 900);
  PollSummary ending_poll = active_poll;
  ending_poll.active_end = static_cast<time_t>(T + 120);
  const EntityInput stale{true, true, "Offsite", static_cast<time_t>(T - 7200), static_cast<time_t>(T - 3600)};
  const std::vector<FaceCase> cases = {
      {"no entity", {unavailable}, false, {}, false, T, Phase::NO_DATA, 0, ""},
      {"invalid clock", {off}, false, {}, false, 1000, Phase::NO_DATA, 0, ""},
      {"no event", {no_event}, false, {}, false, T, Phase::NO_EVENT, 0, ""},
      {"free", {off}, false, {}, true, T, Phase::FREE, 0, ""},
      {"pending epoch", {stale}, false, {}, true, T, Phase::CURRENT_PENDING_EPOCH, 0, "Offsite"},
      {"current word", {running}, true, active_poll, true, T, Phase::CURRENT_WORD, 0, "Review"},
      {"current countdown", {running}, true, ending_poll, true, T, Phase::CURRENT_COUNTDOWN, 120, "Review"},
      {"current from entity", {running}, false, {}, true, T, Phase::CURRENT_WORD, 0, "Review"},
      {"next countdown", {off}, true, next_poll, false, T, Phase::NEXT_COUNTDOWN, 1200, "Planning"},
      {"next urgent", {off}, true, urgent_poll, false, T, Phase::NEXT_URGENT, 240, "Planning"},
      {"next during meeting", {running}, true, next_poll, false, T, Phase::NEXT_COUNTDOWN, 1200, "Planning"},
      {"now just started", {fresh}, true, {}, false, T, Phase::NOW_JUST_STARTED, 0, "Kickoff"},
      {"now", {running}, true, {}, false, T, Phase::NOW, 0, "Review"},
      {"done", {off}, true, {}, false, T, Phase::DONE, 0, ""},
      {"entity fallback", {off}, false, {}, false, T, Phase::NEXT_COUNTDOWN, 3600, "Standup"},
      {"entity fallback urgent", {EntityInput{true, false, "Soon", static_cast<time_t>(T + 60), 0}}, false, {}, false,
       T, Phase::NEXT_URGENT, 60, "Soon"},
      {"active entity wins", {off, running}, false, {}, true, T, Phase::CURRENT_WORD, 0, "Review"},
      {"mixed availability", {unavailable, off}, true, {}, false, T, Phase::DONE, 0, ""},
  };
  for (const auto &item : cases) {
    FaceInput input;
    input.entities = item.entities.data();
    input.entity_count = item.entities.size();
    input.fetch_done = item.fetch_done;
    input.poll = item.poll;
    input.current_mode = item.current;
    input.urgent_secs = 300;
    const auto face = compute_face(input, item.now);
    if (face.phase != item.phase || face.seconds != item.seconds || face.title != item.title) {
      std::fprintf(stderr, "%s: phase %d seconds %lld title '%.*s'\n", item.name, static_cast<int>(face.phase),
                   static_cast<long long>(face.seconds), static_cast<int>(face.title.size()), face.title.data());
      std::abort();
    }
  }
  // Progress, just-started and dim details.
  FaceInput input;
  input.entities = &running;
  input.entity_count = 1;
  input.poll = active_poll;
  input.current_mode = true;
  auto face = compute_face(input, T);
  assert(face.progress == 50 && !face.just_started);
  input.entities = &fresh;
  input.poll = {};
  face = compute_face(input, T);
  assert(face.phase == Phase::CURRENT_WORD && face.just_started && face.progress == 1);
  input.entities = &unavailable;
  assert(compute_face(input, T).dim);
  input.entities = &off;
  assert(!compute_face(input, 0).dim);
  // Urgent threshold honours the configured window.
  input.current_mode = false;
  input.poll = next_poll;
  input.urgent_secs = 1200;
  assert(compute_face(input, T).phase == Phase::NEXT_URGENT);
  input.urgent_secs = 1199;
  assert(compute_face(input, T).phase == Phase::NEXT_COUNTDOWN);
}

void colours() {
  static_assert(darken(0xFFFFFF, 0) == 0xFFFFFF);
  static_assert(darken(0xFFFFFF, 100) == 0x000000);
  static_assert(darken(0xFF8C00, 62) == 0x613600);
}
}  // namespace

int main() {
  entity_parsing();
  urgent_minutes();
  timestamps();
  countdowns();
  clock_formats();
  day_window();
  templates();
  parsing();
  summaries();
  faces();
  colours();
  std::puts("ha_calendar_logic_test passed");
  return 0;
}

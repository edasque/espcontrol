#pragma once

// Internal implementation detail for button_grid.h. Include button_grid.h from device YAML.

#include "sun_calc.h"

// Home Assistant calendar card: countdown to upcoming/active Google Calendar events.
// The face decision, parsing and formatting live in ha_calendar_logic.h, which
// the native page renderer shares.

#include "ha_calendar_logic.h"

constexpr uint32_t HA_CALENDAR_CTX_MAGIC = 0x43414C43;  // CALC
constexpr int      HA_CALENDAR_MAX_EVENTS = 24;
constexpr size_t   HA_CALENDAR_TITLE_MAX_LEN = espcontrol::ha_calendar::TITLE_MAX_LEN;
constexpr size_t   HA_CALENDAR_TIME_DISPLAY_MAX_LEN = 8;  // "H:MM\0"
constexpr size_t   HA_CALENDAR_RESPONSE_MAX_LEN = espcontrol::ha_calendar::RESPONSE_MAX_LEN;
constexpr uint32_t HA_CALENDAR_REQUEST_TIMEOUT_MS = 15000;
constexpr int      HA_CALENDAR_URGENT_SECS = static_cast<int>(espcontrol::ha_calendar::JUST_STARTED_SECS);  // 5 minutes
constexpr size_t   HA_CALENDAR_MODAL_INTERNAL_FREE_MIN_BYTES = HA_ACTION_INTERNAL_FREE_MIN_BYTES;
constexpr size_t   HA_CALENDAR_MODAL_INTERNAL_LARGEST_MIN_BYTES = HA_ACTION_INTERNAL_LARGEST_MIN_BYTES;
constexpr size_t   HA_CALENDAR_TITLE_SMALL_LEN = 18;  // titles longer than this use the smaller font
// Spacing for the dual "1h 51m" countdown: negative pulls each tiny unit tight
// against its number; the group gap is the breathing room between "1h" and "51m".
constexpr int      HA_CALENDAR_HM_UNIT_GAP = -6;
// "1" in the bold number font carries a wide right side bearing, so a unit that
// follows a digit ending in 1 needs an extra pull to look as tight as the rest.
constexpr int      HA_CALENDAR_HM_UNIT_GAP_ONE = -13;
constexpr int      HA_CALENDAR_HM_GROUP_GAP = 2;

// ── Structs ──────────────────────────────────────────────────────────────────

struct HaCalendarEventRow {
  char title[HA_CALENDAR_TITLE_MAX_LEN + 1] = {};
  char start_display[HA_CALENDAR_TIME_DISPLAY_MAX_LEN] = {};
  char end_display[HA_CALENDAR_TIME_DISPLAY_MAX_LEN] = {};
  time_t start_epoch = 0;
  time_t end_epoch = 0;
};

struct HaCalendarEntityState {
  std::string entity_id;
  bool active = false;      // HA state == "on"
  bool available = false;
  std::string title;        // "message" attribute (current/next event title)
  time_t start_epoch = 0;  // "start_time" attribute parsed to UTC epoch
  time_t end_epoch = 0;    // "end_time" attribute
};

struct HaCalendarCardCtx {
  uint32_t magic = HA_CALENDAR_CTX_MAGIC;
  std::vector<HaCalendarEntityState> entities;
  std::string configured_label;
  std::string display_mode;   // "current" or "" (next)
  std::string modal_layout;   // "column" or "" (compact)

  lv_obj_t *btn = nullptr;
  lv_obj_t *icon_lbl = nullptr;    // repurposed: "In" / "Now" / "" text label
  lv_obj_t *value_lbl = nullptr;   // sensor_lbl: countdown number or "Now"
  lv_obj_t *unit_lbl = nullptr;    // "min" / "hr" / "days" (or "h" in dual h+m)
  lv_obj_t *value2_lbl = nullptr;  // second number for the "1h 51m" dual format
  lv_obj_t *unit2_lbl = nullptr;   // "m" suffix for the "1h 51m" dual format
  lv_obj_t *label_lbl = nullptr;   // text_lbl: event title or card label
  const lv_font_t *value_font = nullptr;
  const lv_font_t *label_font = nullptr;
  const lv_font_t *list_font = nullptr;
  const lv_font_t *icon_font = nullptr;
  const lv_font_t *chrome_icon_font = nullptr;  // smaller icon font for the modal back button
  const lv_font_t *unit_font = nullptr;   // original unit-label font (for restore)
  const lv_font_t *small_font = nullptr;  // smaller font for long event titles
  const lv_font_t *tiny_font = nullptr;   // smallest font for modal secondary text
  uint32_t accent_color = DEFAULT_ACCENT_COLOR;
  uint32_t off_color = theme_display_color(current_theme().surface_card);
  int width_compensation_percent = 100;
  int urgent_secs = HA_CALENDAR_URGENT_SECS;  // configurable "imminent" threshold
  bool available = false;
  lv_timer_t *refresh_timer = nullptr;  // periodic re-render so countdown ticks

  // Background event cache: Next mode needs the next upcoming event even while
  // another event is active, which the HA entity state alone can't provide. A
  // periodic calendar.get_events poll fills these.
  uint32_t refresh_ticks = 0;        // counts refresh ticks to schedule polls
  bool next_valid = false;           // a polled next-upcoming event is known
  time_t next_start_epoch = 0;       // committed next event start (after now)
  std::string next_title;            // committed next event title
  bool poll_active_valid = false;    // poll found a currently-active event
  time_t poll_active_start = 0;     // correct start epoch for active event
  time_t poll_active_end = 0;       // correct end epoch for active event
  int fetch_pending = 0;             // entity responses still outstanding
  bool fetch_done = false;           // a poll has completed at least once
  time_t fetch_best_start = 0;       // candidate during an in-flight poll
  std::string fetch_best_title;
  time_t fetch_active_start = 0;    // candidate active event start (in-flight)
  time_t fetch_active_end = 0;      // candidate active event end (in-flight)
};

struct HaCalendarModalUi {
  lv_obj_t *overlay = nullptr;
  lv_obj_t *panel = nullptr;
  lv_obj_t *close_btn = nullptr;
  lv_obj_t *title_lbl = nullptr;
  lv_obj_t *list = nullptr;
  lv_obj_t *status_lbl = nullptr;
  HaCalendarCardCtx *active = nullptr;
  HaCalendarEventRow events[HA_CALENDAR_MAX_EVENTS];
  int event_count = 0;
  int pending_entity_count = 0;  // decrements as responses arrive; render when 0
  uint32_t started_ms = 0;
  bool waiting_for_ha = false;
  lv_timer_t *refresh_timer = nullptr;  // re-renders countdowns while the modal is open
};

inline HaCalendarModalUi &ha_calendar_modal_ui() {
  static HaCalendarModalUi ui;
  return ui;
}

inline bool ha_calendar_ctx_valid(HaCalendarCardCtx *ctx) {
  return ctx != nullptr && ctx->magic == HA_CALENDAR_CTX_MAGIC;
}

inline bool ha_calendar_modal_heap_available(const char *stage) {
  return ha_internal_heap_available(
    stage ? stage : "calendar modal",
    HA_CALENDAR_MODAL_INTERNAL_FREE_MIN_BYTES,
    HA_CALENDAR_MODAL_INTERNAL_LARGEST_MIN_BYTES);
}

// Clamp the configurable "how many minutes before an event counts as
// imminent" setting to the supported choice list, defaulting to the
// previous hardcoded 5 minutes when unset or invalid.
inline int ha_calendar_normalize_urgent_minutes(const std::string &value) {
  return espcontrol::ha_calendar::normalize_urgent_minutes(value);
}

inline bool ha_calendar_ctx_current(HaCalendarCardCtx *ctx, uint32_t generation) {
  return ha_calendar_ctx_valid(ctx) &&
         generation == ha_subscription_generation() &&
         ctx->btn != nullptr &&
         lv_obj_get_user_data(ctx->btn) == ctx;
}

// Detach a calendar context from its button when the button is rebuilt or
// deleted. The context itself is intentionally kept alive: in-flight
// calendar.get_events responses still hold its pointer and validate it via
// ha_calendar_ctx_current(), which fails once btn is cleared. Stopping the
// refresh timer here prevents it from touching a deleted or reused button.
// delete_extra_labels removes the dual-format labels this card added to a
// persistent main-grid sensor container; subpage buttons free them with
// their parent instead.
inline void ha_calendar_detach(HaCalendarCardCtx *ctx, bool delete_extra_labels) {
  if (!ha_calendar_ctx_valid(ctx)) return;
  if (ctx->refresh_timer) {
    lv_timer_del(ctx->refresh_timer);
    ctx->refresh_timer = nullptr;
  }
  if (delete_extra_labels) {
    if (ctx->value2_lbl && lv_obj_is_valid(ctx->value2_lbl)) lv_obj_del(ctx->value2_lbl);
    if (ctx->unit2_lbl && lv_obj_is_valid(ctx->unit2_lbl)) lv_obj_del(ctx->unit2_lbl);
  }
  ctx->value2_lbl = nullptr;
  ctx->unit2_lbl = nullptr;
  if (ctx->btn && lv_obj_is_valid(ctx->btn) && lv_obj_get_user_data(ctx->btn) == ctx) {
    lv_obj_set_user_data(ctx->btn, nullptr);
  }
  ctx->btn = nullptr;
  ctx->fetch_pending = 0;
}

inline void ha_calendar_detach_runtime_ptr(void *ptr) {
  ha_calendar_detach(static_cast<HaCalendarCardCtx *>(ptr), true);
}

// Calendar entity IDs are interpolated into a get_events response template,
// so only accept plain calendar.<object_id> values.
inline bool ha_calendar_entity_id_valid(const std::string &entity_id) {
  return espcontrol::ha_calendar::entity_id_valid(entity_id);
}

// ── Card face helpers ────────────────────────────────────────────────────────

inline std::string ha_calendar_card_label(HaCalendarCardCtx *ctx) {
  if (!ctx) return "Calendar";
  if (!ctx->configured_label.empty()) return ctx->configured_label;
  return "Calendar";
}

inline void ha_calendar_format_countdown(int64_t secs,
                                          char *num_buf, size_t num_len,
                                          char *unit_buf, size_t unit_len) {
  espcontrol::ha_calendar::format_countdown(secs, num_buf, num_len, unit_buf, unit_len);
}

// Compact countdown as a single string for the modal rows: "1h 51m", "42 min",
// "3 days". Mirrors the tile's dual h+m format in the 1h–48h range.
inline void ha_calendar_countdown_text(int64_t secs, char *buf, size_t len) {
  espcontrol::ha_calendar::countdown_text(secs, buf, len);
}

// Left margin to pull a tiny "h"/"m" tight against the number it follows. A
// number ending in "1" leaves extra whitespace, so it gets a stronger pull.
inline int ha_calendar_unit_gap(const char *num) {
  size_t n = num ? std::strlen(num) : 0;
  bool ends_in_one = (n > 0 && num[n - 1] == '1');
  return ends_in_one ? HA_CALENDAR_HM_UNIT_GAP_ONE : HA_CALENDAR_HM_UNIT_GAP;
}

// Populate the value flex-row for a countdown. For the 1h–48h range it renders
// the dual "1h 51m" format across the four row labels ([big h][tiny "h"]
// [big m][tiny "m"]); every other range uses a single big number + unit and the
// two extra labels stay hidden. Colors are left to the caller.
inline void ha_calendar_set_countdown_labels(HaCalendarCardCtx *ctx, int64_t secs) {
  if (ctx->value2_lbl) lv_obj_add_flag(ctx->value2_lbl, LV_OBJ_FLAG_HIDDEN);
  if (ctx->unit2_lbl) lv_obj_add_flag(ctx->unit2_lbl, LV_OBJ_FLAG_HIDDEN);

  if (secs >= 3600 && secs < 48LL * 3600 && ctx->value2_lbl && ctx->unit2_lbl) {
    int hrs = (int)(secs / 3600);
    int mins = (int)((secs % 3600) / 60);
    char hbuf[8] = {};
    std::snprintf(hbuf, sizeof(hbuf), "%d", hrs);
    const lv_font_t *hm_unit_font = ctx->tiny_font ? ctx->tiny_font
                                    : (ctx->small_font ? ctx->small_font : ctx->unit_font);
    lv_obj_clear_flag(ctx->value_lbl, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(ctx->value_lbl, hbuf);
    if (ctx->unit_lbl) {
      lv_label_set_text(ctx->unit_lbl, "h");
      if (hm_unit_font) lv_obj_set_style_text_font(ctx->unit_lbl, hm_unit_font, LV_PART_MAIN);
      // Pull the "h" tight against the hours digit (cancel its glyph side bearing).
      lv_obj_set_style_margin_left(ctx->unit_lbl, ha_calendar_unit_gap(hbuf), LV_PART_MAIN);
    }
    // Omit the minutes group on a clean hour boundary ("2h" rather than "2h 0m").
    if (mins > 0) {
      char mbuf[8] = {};
      std::snprintf(mbuf, sizeof(mbuf), "%d", mins);
      lv_obj_clear_flag(ctx->value2_lbl, LV_OBJ_FLAG_HIDDEN);
      lv_label_set_text(ctx->value2_lbl, mbuf);
      lv_obj_set_style_margin_left(ctx->value2_lbl, HA_CALENDAR_HM_GROUP_GAP, LV_PART_MAIN);
      lv_obj_clear_flag(ctx->unit2_lbl, LV_OBJ_FLAG_HIDDEN);
      lv_label_set_text(ctx->unit2_lbl, "m");
      lv_obj_set_style_margin_left(ctx->unit2_lbl, ha_calendar_unit_gap(mbuf), LV_PART_MAIN);
    }
    return;
  }

  char num_buf[16] = {}, unit_buf[8] = {};
  ha_calendar_format_countdown(secs, num_buf, sizeof(num_buf), unit_buf, sizeof(unit_buf));
  lv_obj_clear_flag(ctx->value_lbl, LV_OBJ_FLAG_HIDDEN);
  lv_label_set_text(ctx->value_lbl, num_buf);
  if (ctx->unit_lbl) {
    lv_label_set_text(ctx->unit_lbl, unit_buf);
    lv_obj_set_style_margin_left(ctx->unit_lbl, 0, LV_PART_MAIN);  // single mode: normal spacing
  }
}

// Set the bottom event title, choosing a smaller font for long names so they
// fit better before ellipsizing. Re-applies the 2-line clamp for the chosen font.
inline void ha_calendar_set_title(HaCalendarCardCtx *ctx, const char *text) {
  if (!ctx->label_lbl) return;
  const lv_font_t *font = ctx->label_font;
  size_t len = text ? std::strlen(text) : 0;
  if (len > HA_CALENDAR_TITLE_SMALL_LEN && ctx->small_font &&
      ctx->small_font->line_height > 0 &&
      (!font || ctx->small_font->line_height < font->line_height)) {
    font = ctx->small_font;  // long title → smaller font
  }
  if (font) lv_obj_set_style_text_font(ctx->label_lbl, font, LV_PART_MAIN);
  lv_coord_t lh = (font && font->line_height > 0) ? font->line_height : 16;
  lv_label_set_long_mode(ctx->label_lbl, LV_LABEL_LONG_DOT);
  lv_obj_set_width(ctx->label_lbl, lv_pct(100));
  lv_obj_set_height(ctx->label_lbl, lh * 2);
  lv_obj_align(ctx->label_lbl, LV_ALIGN_BOTTOM_LEFT, 0, 0);
  lv_label_set_text(ctx->label_lbl, text ? text : "");
}

// Dim the card when its calendar entities are unavailable, without disabling
// interaction — the modal still opens to show whatever is cached.
inline void ha_calendar_dim_for_availability(lv_obj_t *btn, bool available) {
  if (!btn) return;
  lv_obj_set_style_opa(btn, available ? LV_OPA_COVER : LV_OPA_50, LV_PART_MAIN);
}

inline void ha_calendar_apply_card_face(HaCalendarCardCtx *ctx) {
  if (!ha_calendar_ctx_valid(ctx)) return;
  if (!ctx->value_lbl || !ctx->label_lbl) return;
  namespace cal = espcontrol::ha_calendar;

  time_t now = std::time(nullptr);

  std::vector<cal::EntityInput> inputs;
  inputs.reserve(ctx->entities.size());
  for (const auto &e : ctx->entities)
    inputs.push_back({e.available, e.active, e.title, e.start_epoch, e.end_epoch});
  cal::FaceInput input;
  input.entities = inputs.data();
  input.entity_count = inputs.size();
  input.fetch_done = ctx->fetch_done;
  input.poll.next_valid = ctx->next_valid;
  input.poll.next_start = ctx->next_start_epoch;
  input.poll.next_title = ctx->next_title;
  input.poll.active_valid = ctx->poll_active_valid;
  input.poll.active_start = ctx->poll_active_start;
  input.poll.active_end = ctx->poll_active_end;
  input.current_mode = ctx->display_mode == "current";
  input.urgent_secs = ctx->urgent_secs;
  const cal::Face face = cal::compute_face(input, static_cast<int64_t>(now));
  const std::string title(face.title);

  bool any_available = false;
  for (const auto &e : ctx->entities) {
    if (e.available) { any_available = true; break; }
  }
  ctx->available = any_available;
  ha_calendar_dim_for_availability(ctx->btn, ctx->available);

  lv_label_set_text(ctx->label_lbl, ha_calendar_card_label(ctx).c_str());

  auto set_bg = [&](uint32_t color) {
    lv_obj_set_style_bg_color(ctx->btn, lv_color_hex(color),
      static_cast<lv_style_selector_t>(LV_PART_MAIN) | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_grad_dir(ctx->btn, LV_GRAD_DIR_NONE,
      static_cast<lv_style_selector_t>(LV_PART_MAIN) | LV_STATE_DEFAULT);
  };
  const uint32_t text_primary = theme_display_color(current_theme().text_primary);

  // Reset label styling to defaults (white text, original unit font); specific
  // phases override these below.
  if (ctx->unit_lbl) {
    if (ctx->unit_font) lv_obj_set_style_text_font(ctx->unit_lbl, ctx->unit_font, LV_PART_MAIN);
    lv_obj_set_style_text_color(ctx->unit_lbl, lv_color_hex(text_primary), LV_PART_MAIN);
  }
  lv_obj_set_style_text_color(ctx->value_lbl, lv_color_hex(text_primary), LV_PART_MAIN);
  lv_obj_clear_flag(ctx->value_lbl, LV_OBJ_FLAG_HIDDEN);  // shown by default; phase words hide it
  // Dual "1h 51m" extras stay hidden unless the countdown helper turns them on.
  if (ctx->value2_lbl) lv_obj_add_flag(ctx->value2_lbl, LV_OBJ_FLAG_HIDDEN);
  if (ctx->unit2_lbl) lv_obj_add_flag(ctx->unit2_lbl, LV_OBJ_FLAG_HIDDEN);
  if (ctx->icon_lbl) lv_obj_add_flag(ctx->icon_lbl, LV_OBJ_FLAG_HIDDEN);  // only shown for "Done"/"Free"
  if (ctx->label_lbl) {
    lv_obj_set_style_text_color(ctx->label_lbl, lv_color_hex(text_primary), LV_PART_MAIN);
    // Default to left-aligned titles; the centered "Free" state overrides this.
    lv_obj_set_style_text_align(ctx->label_lbl, LV_TEXT_ALIGN_LEFT, LV_PART_MAIN);
  }

  // Show a countdown (number + unit) to `title`, escalating to a loud accent
  // card with dark text when the event is imminent.
  auto show_countdown = [&](int64_t secs_until, bool urgent) {
    ha_calendar_set_countdown_labels(ctx, secs_until);
    ha_calendar_set_title(ctx, title.c_str());
    if (urgent) {
      uint32_t on_accent = 0x1A1A1A;  // dark text for contrast on the accent fill
      lv_obj_set_style_text_color(ctx->value_lbl, lv_color_hex(on_accent), LV_PART_MAIN);
      if (ctx->unit_lbl) lv_obj_set_style_text_color(ctx->unit_lbl, lv_color_hex(on_accent), LV_PART_MAIN);
      if (ctx->label_lbl) lv_obj_set_style_text_color(ctx->label_lbl, lv_color_hex(on_accent), LV_PART_MAIN);
      set_bg(ctx->accent_color);
    } else {
      set_bg(ctx->off_color);
    }
  };
  auto show_word = [&](const char *word) {
    lv_obj_add_flag(ctx->value_lbl, LV_OBJ_FLAG_HIDDEN);
    if (ctx->unit_lbl) {
      lv_label_set_text(ctx->unit_lbl, espcontrol_i18n(word));
      if (ctx->label_font) lv_obj_set_style_text_font(ctx->unit_lbl, ctx->label_font, LV_PART_MAIN);
    }
  };

  switch (face.phase) {
    case cal::Phase::NO_DATA:
      lv_label_set_text(ctx->value_lbl, "--");
      if (ctx->unit_lbl) lv_label_set_text(ctx->unit_lbl, "");
      set_bg(ctx->off_color);
      return;
    case cal::Phase::NO_EVENT:
      lv_label_set_text(ctx->value_lbl, "");
      if (ctx->unit_lbl) lv_label_set_text(ctx->unit_lbl, "--");
      set_bg(ctx->off_color);
      return;
    case cal::Phase::FREE:
      // Free: no event running. Show a centered calendar glyph with an
      // accent-colored "Free" centered just below it.
      lv_obj_add_flag(ctx->value_lbl, LV_OBJ_FLAG_HIDDEN);
      if (ctx->unit_lbl) lv_label_set_text(ctx->unit_lbl, "");
      if (ctx->icon_lbl) {
        lv_obj_clear_flag(ctx->icon_lbl, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(ctx->icon_lbl, find_icon("Calendar Check"));
        if (ctx->icon_font) lv_obj_set_style_text_font(ctx->icon_lbl, ctx->icon_font, LV_PART_MAIN);
        lv_obj_set_style_text_color(ctx->icon_lbl, lv_color_hex(ctx->accent_color), LV_PART_MAIN);
        lv_obj_align(ctx->icon_lbl, LV_ALIGN_CENTER, 0, -14);
      }
      if (ctx->label_lbl) {
        lv_label_set_long_mode(ctx->label_lbl, LV_LABEL_LONG_CLIP);
        lv_obj_set_width(ctx->label_lbl, lv_pct(100));
        lv_obj_set_style_text_align(ctx->label_lbl, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
        if (ctx->label_font) lv_obj_set_style_text_font(ctx->label_lbl, ctx->label_font, LV_PART_MAIN);
        lv_obj_set_style_text_color(ctx->label_lbl, lv_color_hex(ctx->accent_color), LV_PART_MAIN);
        lv_label_set_text(ctx->label_lbl, espcontrol_i18n("Free"));
        lv_obj_align(ctx->label_lbl, LV_ALIGN_CENTER, 0, 33);  // ~0.7em below the prior 18px
      }
      set_bg(ctx->off_color);
      return;
    case cal::Phase::CURRENT_PENDING_EPOCH:
      // Entity-attribute epochs are unreliable until the first poll lands.
      ha_calendar_set_title(ctx, title.c_str());
      show_word("In progress");
      if (ctx->unit_lbl) lv_obj_set_style_text_color(ctx->unit_lbl, lv_color_hex(text_primary), LV_PART_MAIN);
      if (ctx->label_lbl) lv_obj_set_style_text_color(ctx->label_lbl, lv_color_hex(text_primary), LV_PART_MAIN);
      set_bg(ctx->accent_color);
      return;
    case cal::Phase::CURRENT_WORD:
    case cal::Phase::CURRENT_COUNTDOWN: {
      // Active meeting: darkened primary "elapsed" growing in from the left,
      // bright primary "remaining" on the right, drawn as a hard-stop
      // horizontal background gradient covering the full tile.
      lv_style_selector_t sel = static_cast<lv_style_selector_t>(LV_PART_MAIN) | LV_STATE_DEFAULT;
      uint8_t stop = static_cast<uint8_t>(face.progress * 255 / 100);
      lv_obj_set_style_bg_color(ctx->btn, lv_color_hex(darken_color(ctx->accent_color, 62)), sel);
      lv_obj_set_style_bg_grad_color(ctx->btn, lv_color_hex(ctx->accent_color), sel);
      lv_obj_set_style_bg_grad_dir(ctx->btn, LV_GRAD_DIR_HOR, sel);
      lv_obj_set_style_bg_main_stop(ctx->btn, stop, sel);
      lv_obj_set_style_bg_grad_stop(ctx->btn, stop, sel);

      ha_calendar_set_title(ctx, title.c_str());
      if (face.phase == cal::Phase::CURRENT_COUNTDOWN) {
        // About to end: show the minutes-left number.
        char num_buf[16] = {}, unit_buf[8] = {};
        ha_calendar_format_countdown(face.seconds, num_buf, sizeof(num_buf),
                                      unit_buf, sizeof(unit_buf));
        lv_obj_clear_flag(ctx->value_lbl, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(ctx->value_lbl, num_buf);
        if (ctx->unit_lbl) {
          lv_label_set_text(ctx->unit_lbl, unit_buf);
          if (ctx->unit_font) lv_obj_set_style_text_font(ctx->unit_lbl, ctx->unit_font, LV_PART_MAIN);
        }
      } else {
        // Word phase: "Just started" early, "In progress" otherwise.
        show_word(face.just_started ? "Just started" : "In progress");
      }
      // White text so it reads across both the bright and darkened halves.
      lv_obj_set_style_text_color(ctx->value_lbl, lv_color_hex(text_primary), LV_PART_MAIN);
      if (ctx->unit_lbl) lv_obj_set_style_text_color(ctx->unit_lbl, lv_color_hex(text_primary), LV_PART_MAIN);
      if (ctx->label_lbl) lv_obj_set_style_text_color(ctx->label_lbl, lv_color_hex(text_primary), LV_PART_MAIN);
      return;
    }
    case cal::Phase::NEXT_COUNTDOWN:
    case cal::Phase::NEXT_URGENT:
      show_countdown(face.seconds, face.phase == cal::Phase::NEXT_URGENT);
      return;
    case cal::Phase::NOW_JUST_STARTED:
    case cal::Phase::NOW: {
      // Nothing upcoming today, but a meeting is active now → "Now" (accent
      // while it has just started, dimmed once well into it).
      const bool just_started = face.phase == cal::Phase::NOW_JUST_STARTED;
      show_word("Now");
      if (ctx->unit_lbl)
        lv_obj_set_style_text_color(ctx->unit_lbl,
          lv_color_hex(just_started ? ctx->accent_color : theme_display_color(current_theme().text_muted)), LV_PART_MAIN);
      ha_calendar_set_title(ctx, title.c_str());
      if (!just_started && ctx->label_lbl)
        lv_obj_set_style_text_color(ctx->label_lbl, lv_color_hex(theme_display_color(current_theme().text_muted)), LV_PART_MAIN);
      set_bg(just_started ? darken_color(ctx->accent_color, 62) : ctx->off_color);
      return;
    }
    case cal::Phase::DONE:
      // Poll completed and there are no more events today → "Done for the day".
      lv_obj_add_flag(ctx->value_lbl, LV_OBJ_FLAG_HIDDEN);
      if (ctx->unit_lbl) lv_label_set_text(ctx->unit_lbl, "");
      if (ctx->icon_lbl) {
        lv_obj_clear_flag(ctx->icon_lbl, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(ctx->icon_lbl, find_icon("Sofa"));
        lv_obj_set_style_text_color(ctx->icon_lbl, lv_color_hex(ctx->accent_color), LV_PART_MAIN);
        lv_obj_align(ctx->icon_lbl, LV_ALIGN_TOP_LEFT, 0, 0);
      }
      ha_calendar_set_title(ctx, espcontrol_i18n("Done for the day"));
      set_bg(ctx->off_color);
      return;
  }
}

// Defined below (after the get_events request machinery).
inline void ha_calendar_card_fetch(HaCalendarCardCtx *ctx);

// Periodic tick so the countdown advances even when the HA entity state is
// unchanged (calendar entities only push updates when an event starts/ends).
// Also drives the background get_events poll that feeds Next mode.
inline void ha_calendar_refresh_timer_cb(lv_timer_t *timer) {
  HaCalendarCardCtx *ctx = static_cast<HaCalendarCardCtx *>(lv_timer_get_user_data(timer));
  if (!ha_calendar_ctx_valid(ctx) || ctx->btn == nullptr || !lv_obj_is_valid(ctx->btn)) {
    if (ha_calendar_ctx_valid(ctx) && ctx->refresh_timer == timer) ctx->refresh_timer = nullptr;
    lv_timer_del(timer);
    return;
  }
  // If the button was reconfigured (its user_data now points to a different
  // context), this timer is stale — stop it so it can't write to a reused widget.
  if (ctx->btn && lv_obj_get_user_data(ctx->btn) != ctx) { lv_timer_del(timer); return; }
  ctx->refresh_ticks++;
  // Poll calendar.get_events shortly after startup and then every ~5 minutes.
  // Both modes need this: Next mode for the upcoming event, Current mode for
  // correct UTC epochs (entity-attribute times have no TZ offset and parse
  // incorrectly on non-local-timezone devices).
  if (ctx->refresh_ticks == 1 || ctx->refresh_ticks % 10 == 0) {
    ha_calendar_card_fetch(ctx);
  }
  ha_calendar_apply_card_face(ctx);
}

// ── Setup and context creation ──────────────────────────────────────────────

inline void setup_ha_calendar_card(BtnSlot &s, const ParsedCfg &p, uint32_t secondary_color) {
  lv_obj_set_style_bg_color(s.btn, lv_color_hex(secondary_color),
    static_cast<lv_style_selector_t>(LV_PART_MAIN) | LV_STATE_DEFAULT);
  lv_obj_add_flag(s.icon_lbl, LV_OBJ_FLAG_HIDDEN);
  lv_obj_clear_flag(s.sensor_container, LV_OBJ_FLAG_HIDDEN);
  lv_label_set_text(s.sensor_lbl, "--");
  lv_label_set_text(s.unit_lbl, "");
  lv_label_set_text(s.text_lbl, p.label.empty() ? "Calendar" : p.label.c_str());
  apply_push_button_transition(s.btn);
}

inline HaCalendarCardCtx *create_ha_calendar_card_context(
    BtnSlot &s,
    const ParsedCfg &p,
    uint32_t accent_color,
    uint32_t off_color,
    const lv_font_t *value_font,
    const lv_font_t *label_font,
    const lv_font_t *list_font,
    const lv_font_t *icon_font,
    const lv_font_t *small_font,
    const lv_font_t *tiny_font,
    const lv_font_t *chrome_icon_font,
    int width_compensation_percent) {
  HaCalendarCardCtx *ctx = new HaCalendarCardCtx();
  ctx->configured_label = p.label;
  ctx->display_mode = cfg_option_value(p.options, "display_mode");
  ctx->modal_layout = cfg_option_value(p.options, "modal_layout");
  ctx->urgent_secs = ha_calendar_normalize_urgent_minutes(
    cfg_option_value(p.options, "urgent_minutes")) * 60;
  ESP_LOGD("ha_calendar", "setup entities='%s' options='%s' -> display_mode='%s' modal_layout='%s'",
           p.entity.c_str(), p.options.c_str(), ctx->display_mode.c_str(), ctx->modal_layout.c_str());
  ctx->accent_color = accent_color;
  ctx->off_color = off_color;
  ctx->btn = s.btn;
  ctx->icon_lbl = s.icon_lbl;  // used for the "Done for the day" glyph
  ctx->value_lbl = s.sensor_lbl;
  ctx->unit_lbl = s.unit_lbl;
  ctx->label_lbl = s.text_lbl;
  ctx->unit_font = s.unit_lbl ? lv_obj_get_style_text_font(s.unit_lbl, LV_PART_MAIN) : nullptr;

  // Two extra labels appended to the value flex-row so the "1h 51m" dual format
  // renders as [big "1"][tiny "h"][big "51"][tiny "m"]. Hidden unless that format
  // is active. The minutes group gets a small left margin so "1h" and "51m" hug
  // their own units but keep a gap between the two groups.
  if (s.sensor_container) {
    const lv_font_t *hm_unit_font = tiny_font ? tiny_font : (small_font ? small_font : ctx->unit_font);
    ctx->value2_lbl = lv_label_create(s.sensor_container);
    if (value_font) lv_obj_set_style_text_font(ctx->value2_lbl, value_font, LV_PART_MAIN);
    lv_obj_set_style_text_color(ctx->value2_lbl, lv_color_hex(theme_display_color(current_theme().text_primary)), LV_PART_MAIN);
    lv_obj_set_style_margin_left(ctx->value2_lbl, HA_CALENDAR_HM_GROUP_GAP, LV_PART_MAIN);
    lv_label_set_text(ctx->value2_lbl, "");
    lv_obj_add_flag(ctx->value2_lbl, LV_OBJ_FLAG_HIDDEN);

    ctx->unit2_lbl = lv_label_create(s.sensor_container);
    if (hm_unit_font) lv_obj_set_style_text_font(ctx->unit2_lbl, hm_unit_font, LV_PART_MAIN);
    lv_obj_set_style_text_color(ctx->unit2_lbl, lv_color_hex(theme_display_color(current_theme().text_primary)), LV_PART_MAIN);
    lv_obj_set_style_pad_bottom(ctx->unit2_lbl, 6, LV_PART_MAIN);
    lv_label_set_text(ctx->unit2_lbl, "");
    lv_obj_add_flag(ctx->unit2_lbl, LV_OBJ_FLAG_HIDDEN);
  }
  ctx->value_font = value_font;
  ctx->label_font = label_font;
  ctx->list_font = list_font ? list_font : label_font;
  ctx->icon_font = icon_font;
  ctx->chrome_icon_font = chrome_icon_font;
  ctx->small_font = small_font;
  ctx->tiny_font = tiny_font;
  ctx->width_compensation_percent = width_compensation_percent;
  lv_obj_set_user_data(s.btn, ctx);

  // Parse comma-delimited entity list from p.entity (no per-card cap here: the
  // legacy grid keeps its original behaviour).
  size_t invalid = 0;
  espcontrol::ha_calendar::for_each_entity(p.entity, SIZE_MAX, [ctx](std::string_view eid) {
    HaCalendarEntityState estate;
    estate.entity_id.assign(eid.data(), eid.size());
    ctx->entities.push_back(std::move(estate));
  }, &invalid);
  for (size_t i = 0; i < invalid; i++) ESP_LOGW("ha_calendar", "Ignoring invalid calendar entity id");

  // Clamp long event titles to two lines with an ellipsis so they can't grow
  // upward over the countdown value (matches the spec's 2-line title rule).
  if (ctx->label_lbl) {
    lv_label_set_long_mode(ctx->label_lbl, LV_LABEL_LONG_DOT);
    lv_obj_set_width(ctx->label_lbl, lv_pct(100));
    const lv_font_t *lf = ctx->label_font
      ? ctx->label_font
      : lv_obj_get_style_text_font(ctx->label_lbl, LV_PART_MAIN);
    lv_coord_t lh = (lf && lf->line_height > 0) ? lf->line_height : 16;
    lv_obj_set_height(ctx->label_lbl, lh * 2);
    lv_obj_align(ctx->label_lbl, LV_ALIGN_BOTTOM_LEFT, 0, 0);
  }

  // Re-render every 30s so the countdown advances without an HA state change.
  ctx->refresh_timer = lv_timer_create(ha_calendar_refresh_timer_cb, 30000, ctx);

  return ctx;
}

// HA calendar entity attributes (start_time/end_time) are naive *local* strings
// like "2026-06-04 10:30:00" with no timezone offset. media_parse_ha_timestamp
// treats an offset-less timestamp as UTC, which skews the countdown by the local
// UTC offset. Interpret naive timestamps in the device's local timezone here;
// defer to the offset-aware parser when an explicit offset/Z is present.
inline bool ha_calendar_parse_local_timestamp(esphome::StringRef value, time_t &epoch) {
  return espcontrol::ha_calendar::parse_local_timestamp(std::string_view(value.c_str(), value.size()), epoch);
}

// ── HA subscriptions ────────────────────────────────────────────────────────

inline void subscribe_ha_calendar_state(HaCalendarCardCtx *ctx) {
  if (!ha_calendar_ctx_valid(ctx)) return;
  for (size_t i = 0; i < ctx->entities.size(); i++) {
    if (ctx->entities[i].entity_id.empty()) continue;
    ha_subscribe_state(ctx->entities[i].entity_id,
      std::function<void(esphome::StringRef)>([ctx, i](esphome::StringRef state) {
        bool unavail = ha_state_unavailable_ref(state);
        ctx->entities[i].available = !unavail;
        ctx->entities[i].active = !unavail && (state == "on");
        bool any = false;
        for (const auto &e : ctx->entities) if (e.available) { any = true; break; }
        ha_calendar_dim_for_availability(ctx->btn, any);
        // Next mode: re-poll get_events whenever the state changes — both on the
        // first state after boot and at every event boundary (an event starting
        // or ending flips this state). Otherwise the tile lingers on "Now" with
        // a just-started/just-ended event until the next periodic poll.
        if (ctx->fetch_pending <= 0 && ha_api_state_connected()) {
          ha_calendar_card_fetch(ctx);
        }
        ha_calendar_apply_card_face(ctx);
      }));
  }
}

inline void subscribe_ha_calendar_attributes(HaCalendarCardCtx *ctx) {
  if (!ha_calendar_ctx_valid(ctx)) return;
  for (size_t i = 0; i < ctx->entities.size(); i++) {
    if (ctx->entities[i].entity_id.empty()) continue;
    const std::string &eid = ctx->entities[i].entity_id;

    ha_subscribe_attribute(eid, std::string("message"),
      std::function<void(esphome::StringRef)>([ctx, i](esphome::StringRef attr) {
        ctx->entities[i].title = string_ref_limited(attr, HA_CALENDAR_TITLE_MAX_LEN);
        ha_calendar_apply_card_face(ctx);
      }));

    ha_subscribe_attribute(eid, std::string("start_time"),
      std::function<void(esphome::StringRef)>([ctx, i](esphome::StringRef attr) {
        ha_calendar_parse_local_timestamp(attr, ctx->entities[i].start_epoch);
        ha_calendar_apply_card_face(ctx);
      }));

    ha_subscribe_attribute(eid, std::string("end_time"),
      std::function<void(esphome::StringRef)>([ctx, i](esphome::StringRef attr) {
        ha_calendar_parse_local_timestamp(attr, ctx->entities[i].end_epoch);
        ha_calendar_apply_card_face(ctx);
      }));
  }
}

// ── Modal: status helpers ────────────────────────────────────────────────────

inline void ha_calendar_modal_set_status(const char *text) {
  HaCalendarModalUi &ui = ha_calendar_modal_ui();
  bool wants = text && text[0];
  if (!wants && !ui.status_lbl) return;
  if (!ui.status_lbl && ui.list) {
    ui.status_lbl = lv_label_create(ui.list);
    lv_label_set_long_mode(ui.status_lbl, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(ui.status_lbl, lv_pct(100));
    lv_obj_set_style_text_color(ui.status_lbl, lv_color_hex(theme_display_color(current_theme().text_muted)), LV_PART_MAIN);
    lv_obj_set_style_text_align(ui.status_lbl, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    if (ui.active && ui.active->label_font)
      lv_obj_set_style_text_font(ui.status_lbl, ui.active->label_font, LV_PART_MAIN);
  }
  if (!ui.status_lbl) return;
  lv_label_set_text(ui.status_lbl, text ? text : "");
  if (wants) lv_obj_clear_flag(ui.status_lbl, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_add_flag(ui.status_lbl, LV_OBJ_FLAG_HIDDEN);
}

inline void ha_calendar_modal_hide() {
  HaCalendarModalUi &ui = ha_calendar_modal_ui();
  if (ui.refresh_timer) { lv_timer_del(ui.refresh_timer); ui.refresh_timer = nullptr; }
  ui.active = nullptr;
  control_modal_delete_overlay(ControlModalKind::HA_CALENDAR, ui.overlay);
  ui = HaCalendarModalUi();
}

// ── Modal: event parsing ─────────────────────────────────────────────────────

// Parse "start_epoch|end_epoch|title\n" lines returned by calendar.get_events.
// Device 12h/24h clock format. The time tick (time.yaml) publishes the device's
// "Screen: Clock Format" here so the modal can format event times to match.
inline bool &ha_calendar_use_12h_flag() {
  static bool v = false;
  return v;
}
inline void ha_calendar_set_use_12h(bool v) { ha_calendar_use_12h_flag() = v; }

// In "Auto (Home Assistant)" timezone mode ESPHome keeps the Home Assistant
// timezone internally and leaves the C library TZ unset, so localtime/mktime
// run in UTC. Calendar local-time maths (naive start_time/end_time attributes,
// the "today" poll window and displayed times) uses the C library, so mirror
// the matched timezone into TZ. Manual timezone mode already sets TZ itself.
inline void ha_calendar_sync_libc_timezone(const std::string &tz_option) {
#if defined(USE_TIME_TIMEZONE)
  if (!timezone_is_homeassistant_auto(tz_option)) return;
  for (int i = 0; i < TZ_COORDS_COUNT; i++) {
    const char *posix = current_posix_tz(TZ_COORDS[i].tz);
    if (posix == nullptr || !posix_timezone_matches_global(posix)) continue;
    static std::string applied;
    if (applied == posix) return;
    applied = posix;
    setenv("TZ", posix, 1);
    tzset();
    return;
  }
#else
  (void) tz_option;
#endif
}

// Format "H:MM" honoring the device clock format (24h: 14:00 / 12h: 2:00).
inline void ha_calendar_format_hm(char *buf, size_t len, int hour, int minute) {
  espcontrol::ha_calendar::format_hm(buf, len, hour, minute, ha_calendar_use_12h_flag());
}

inline espcontrol::ha_calendar::Event *ha_calendar_parse_scratch() {
  // Shared scratch so a 24-event parse does not land on the loop task stack.
  static espcontrol::ha_calendar::Event events[HA_CALENDAR_MAX_EVENTS];
  return events;
}

inline void ha_calendar_parse_and_merge(const char *payload) {
  if (!payload || !payload[0]) return;
  HaCalendarModalUi &ui = ha_calendar_modal_ui();
  if (ui.event_count >= HA_CALENDAR_MAX_EVENTS) return;
  auto *parsed = ha_calendar_parse_scratch();
  const size_t count = espcontrol::ha_calendar::parse_events(
    payload, parsed, static_cast<size_t>(HA_CALENDAR_MAX_EVENTS - ui.event_count));
  for (size_t i = 0; i < count; i++) {
    HaCalendarEventRow &row = ui.events[ui.event_count++];
    row.start_epoch = parsed[i].start;
    row.end_epoch = parsed[i].end;
    // Format local display times from epoch
    struct tm *lt = std::localtime(&row.start_epoch);
    if (lt) ha_calendar_format_hm(row.start_display, sizeof(row.start_display), lt->tm_hour, lt->tm_min);
    lt = std::localtime(&row.end_epoch);
    if (lt) ha_calendar_format_hm(row.end_display, sizeof(row.end_display), lt->tm_hour, lt->tm_min);
    std::memcpy(row.title, parsed[i].title, sizeof(row.title));
  }
}

// Insertion sort by start_epoch (small N).
inline void ha_calendar_sort_events() {
  HaCalendarModalUi &ui = ha_calendar_modal_ui();
  for (int i = 1; i < ui.event_count; i++) {
    HaCalendarEventRow key = ui.events[i];
    int j = i - 1;
    while (j >= 0 && ui.events[j].start_epoch > key.start_epoch) {
      ui.events[j + 1] = ui.events[j];
      j--;
    }
    ui.events[j + 1] = key;
  }
}

// ── Modal: rendering ─────────────────────────────────────────────────────────

inline void ha_calendar_render_compact(HaCalendarCardCtx *ctx, lv_coord_t content_w) {
  HaCalendarModalUi &ui = ha_calendar_modal_ui();
  if (!ui.list) return;
  lv_obj_clean(ui.list);
  ui.status_lbl = nullptr;
  time_t now = std::time(nullptr);

  for (int i = 0; i < ui.event_count; i++) {
    HaCalendarEventRow &ev = ui.events[i];
    bool is_active = ev.start_epoch <= now && ev.end_epoch > now;
    bool is_urgent = !is_active && ev.start_epoch > now &&
                     (ev.start_epoch - now) <= ctx->urgent_secs;

    uint32_t title_col = is_active || is_urgent ? ctx->accent_color : theme_display_color(current_theme().text_primary);
    uint32_t time_col  = is_active ? ctx->accent_color : theme_display_color(current_theme().text_muted);

    lv_obj_t *row = lv_obj_create(ui.list);
    if (!row) {
      ESP_LOGW("ha_calendar", "Unable to create calendar modal row");
      ha_calendar_modal_set_status("Not enough memory");
      return;
    }
    lv_obj_set_width(row, lv_pct(100));
    lv_obj_set_height(row, LV_SIZE_CONTENT);
    lv_obj_set_style_radius(row, 0, LV_PART_MAIN);
    lv_obj_set_style_border_width(row, 0, LV_PART_MAIN);
    lv_obj_set_style_shadow_width(row, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_hor(row, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_ver(row, 6, LV_PART_MAIN);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_layout(row, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    if (is_active) {
      lv_obj_set_style_bg_opa(row, LV_OPA_20, LV_PART_MAIN);
      lv_obj_set_style_bg_color(row, lv_color_hex(ctx->accent_color), LV_PART_MAIN);
    } else {
      lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, LV_PART_MAIN);
    }

    const lv_font_t *small_f = ctx->small_font ? ctx->small_font : ctx->label_font;
    const lv_font_t *tiny_f = ctx->tiny_font ? ctx->tiny_font : small_f;

    // Countdown text
    char cd[24] = {};
    if (is_active) {
      std::strncpy(cd, espcontrol_i18n("Now"), sizeof(cd) - 1);
    } else if (ev.start_epoch > now) {
      int64_t secs = static_cast<int64_t>(ev.start_epoch - now);
      char cdbuf[20] = {};
      ha_calendar_countdown_text(secs, cdbuf, sizeof(cdbuf));
      std::snprintf(cd, sizeof(cd), "%s %s", espcontrol_i18n("In"), cdbuf);
    }

    // Line 1: meeting name on its own, full width (so it isn't squeezed by the
    // countdown and the scrollbar can't sit on top of the countdown).
    lv_obj_t *title_lbl = lv_label_create(row);
    if (!title_lbl) {
      ESP_LOGW("ha_calendar", "Unable to create calendar modal title");
      ha_calendar_modal_set_status("Not enough memory");
      return;
    }
    lv_label_set_text(title_lbl, ev.title[0] ? ev.title : espcontrol_i18n("(untitled)"));
    lv_label_set_long_mode(title_lbl, LV_LABEL_LONG_DOT);
    lv_obj_set_width(title_lbl, lv_pct(100));
    lv_obj_set_style_text_color(title_lbl, lv_color_hex(title_col), LV_PART_MAIN);
    if (small_f) lv_obj_set_style_text_font(title_lbl, small_f, LV_PART_MAIN);
    apply_width_compensation(title_lbl, ctx->width_compensation_percent);

    // Line 2: time range (left) + countdown (right), on the same baseline.
    lv_obj_t *bottom = lv_obj_create(row);
    if (!bottom) {
      ESP_LOGW("ha_calendar", "Unable to create calendar modal metadata row");
      ha_calendar_modal_set_status("Not enough memory");
      return;
    }
    lv_obj_set_size(bottom, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(bottom, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(bottom, 0, LV_PART_MAIN);
    lv_obj_set_style_shadow_width(bottom, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(bottom, 0, LV_PART_MAIN);
    lv_obj_clear_flag(bottom, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_layout(bottom, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(bottom, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(bottom, LV_FLEX_ALIGN_SPACE_BETWEEN,
                           LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    char time_range[20] = {};
    std::snprintf(time_range, sizeof(time_range), "%s \xe2\x80\x93 %s",
      ev.start_display, ev.end_display);
    lv_obj_t *time_lbl = lv_label_create(bottom);
    if (!time_lbl) {
      ESP_LOGW("ha_calendar", "Unable to create calendar modal time label");
      ha_calendar_modal_set_status("Not enough memory");
      return;
    }
    lv_label_set_text(time_lbl, time_range);
    lv_obj_set_style_text_color(time_lbl, lv_color_hex(time_col), LV_PART_MAIN);
    if (tiny_f) lv_obj_set_style_text_font(time_lbl, tiny_f, LV_PART_MAIN);

    lv_obj_t *cd_lbl = lv_label_create(bottom);
    if (!cd_lbl) {
      ESP_LOGW("ha_calendar", "Unable to create calendar modal countdown label");
      ha_calendar_modal_set_status("Not enough memory");
      return;
    }
    lv_label_set_text(cd_lbl, cd);
    lv_obj_set_style_text_color(cd_lbl, lv_color_hex(title_col), LV_PART_MAIN);
    if (tiny_f) lv_obj_set_style_text_font(cd_lbl, tiny_f, LV_PART_MAIN);
    lv_obj_set_style_margin_right(cd_lbl, 5, LV_PART_MAIN);  // nudge countdown left

    // Divider (best-effort; a missing divider is cosmetic, not worth aborting).
    if (i + 1 < ui.event_count) {
      lv_obj_t *div = lv_obj_create(ui.list);
      if (div) {
        lv_obj_set_size(div, lv_pct(90), 1);
        lv_obj_set_style_bg_color(div, lv_color_hex(theme_display_color(current_theme().border)), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(div, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_border_width(div, 0, LV_PART_MAIN);
        lv_obj_set_style_shadow_width(div, 0, LV_PART_MAIN);
      }
    }
  }

  if (ui.event_count == 0) ha_calendar_modal_set_status("No more events today");
}

inline void ha_calendar_render_column(HaCalendarCardCtx *ctx, lv_coord_t content_w) {
  HaCalendarModalUi &ui = ha_calendar_modal_ui();
  if (!ui.list) return;
  lv_obj_clean(ui.list);
  ui.status_lbl = nullptr;
  time_t now = std::time(nullptr);

  for (int i = 0; i < ui.event_count; i++) {
    HaCalendarEventRow &ev = ui.events[i];
    bool is_active = ev.start_epoch <= now && ev.end_epoch > now;
    bool is_urgent = !is_active && ev.start_epoch > now &&
                     (ev.start_epoch - now) <= ctx->urgent_secs;

    uint32_t accent = (is_active || is_urgent) ? ctx->accent_color : theme_display_color(current_theme().border);
    uint32_t title_col = (is_active || is_urgent) ? ctx->accent_color : theme_display_color(current_theme().text_primary);
    uint32_t time_col  = is_active ? ctx->accent_color : theme_display_color(current_theme().text_muted);

    lv_obj_t *row = lv_obj_create(ui.list);
    if (!row) {
      ESP_LOGW("ha_calendar", "Unable to create calendar modal row");
      ha_calendar_modal_set_status("Not enough memory");
      return;
    }
    lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_radius(row, 0, LV_PART_MAIN);
    lv_obj_set_style_border_width(row, 0, LV_PART_MAIN);
    lv_obj_set_style_shadow_width(row, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_hor(row, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_ver(row, 6, LV_PART_MAIN);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_layout(row, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START);
    if (is_active) {
      lv_obj_set_style_bg_opa(row, LV_OPA_20, LV_PART_MAIN);
      lv_obj_set_style_bg_color(row, lv_color_hex(ctx->accent_color), LV_PART_MAIN);
    } else {
      lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, LV_PART_MAIN);
    }

    // Time column (start + end stacked)
    lv_obj_t *tcol = lv_obj_create(row);
    if (!tcol) {
      ESP_LOGW("ha_calendar", "Unable to create calendar modal time column");
      ha_calendar_modal_set_status("Not enough memory");
      return;
    }
    lv_obj_set_size(tcol, 48, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(tcol, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(tcol, 0, LV_PART_MAIN);
    lv_obj_set_style_shadow_width(tcol, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(tcol, 0, LV_PART_MAIN);
    lv_obj_clear_flag(tcol, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_layout(tcol, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(tcol, LV_FLEX_FLOW_COLUMN);

    const lv_font_t *small_f = ctx->small_font ? ctx->small_font : ctx->label_font;
    const lv_font_t *tiny_f = ctx->tiny_font ? ctx->tiny_font : small_f;
    // Start time: prominent (white, or accent when active). End time: smaller, muted.
    lv_obj_t *sl = lv_label_create(tcol);
    if (!sl) {
      ESP_LOGW("ha_calendar", "Unable to create calendar modal start-time label");
      ha_calendar_modal_set_status("Not enough memory");
      return;
    }
    lv_label_set_text(sl, ev.start_display);
    lv_obj_set_style_text_color(sl, lv_color_hex(is_active ? ctx->accent_color : theme_display_color(current_theme().text_primary)), LV_PART_MAIN);
    if (small_f) lv_obj_set_style_text_font(sl, small_f, LV_PART_MAIN);

    lv_obj_t *el = lv_label_create(tcol);
    if (!el) {
      ESP_LOGW("ha_calendar", "Unable to create calendar modal end-time label");
      ha_calendar_modal_set_status("Not enough memory");
      return;
    }
    lv_label_set_text(el, ev.end_display);
    lv_obj_set_style_text_color(el, lv_color_hex(theme_display_color(current_theme().text_muted)), LV_PART_MAIN);
    if (tiny_f) lv_obj_set_style_text_font(el, tiny_f, LV_PART_MAIN);

    // Accent bar — spans the full height of the two text lines.
    lv_coord_t bar_h = 0;
    if (small_f && small_f->line_height > 0) bar_h += small_f->line_height;
    if (tiny_f && tiny_f->line_height > 0) bar_h += tiny_f->line_height;
    if (bar_h <= 0) bar_h = 34;
    // Accent bar is decorative; a missing one is cosmetic, not worth aborting.
    lv_obj_t *bar = lv_obj_create(row);
    if (bar) {
      lv_obj_set_size(bar, 3, bar_h);
      lv_obj_set_style_bg_color(bar, lv_color_hex(accent), LV_PART_MAIN);
      lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_MAIN);
      lv_obj_set_style_border_width(bar, 0, LV_PART_MAIN);
      lv_obj_set_style_shadow_width(bar, 0, LV_PART_MAIN);
      lv_obj_set_style_margin_hor(bar, 6, LV_PART_MAIN);
    }

    // Info column: title + countdown
    lv_obj_t *info = lv_obj_create(row);
    if (!info) {
      ESP_LOGW("ha_calendar", "Unable to create calendar modal info column");
      ha_calendar_modal_set_status("Not enough memory");
      return;
    }
    lv_obj_set_flex_grow(info, 1);
    lv_obj_set_height(info, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(info, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(info, 0, LV_PART_MAIN);
    lv_obj_set_style_shadow_width(info, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(info, 0, LV_PART_MAIN);
    lv_obj_clear_flag(info, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_layout(info, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(info, LV_FLEX_FLOW_COLUMN);

    lv_obj_t *title_lbl = lv_label_create(info);
    if (!title_lbl) {
      ESP_LOGW("ha_calendar", "Unable to create calendar modal title");
      ha_calendar_modal_set_status("Not enough memory");
      return;
    }
    lv_label_set_text(title_lbl, ev.title[0] ? ev.title : espcontrol_i18n("(untitled)"));
    lv_label_set_long_mode(title_lbl, LV_LABEL_LONG_DOT);
    lv_obj_set_width(title_lbl, lv_pct(100));
    lv_obj_set_style_text_color(title_lbl, lv_color_hex(title_col), LV_PART_MAIN);
    if (small_f) lv_obj_set_style_text_font(title_lbl, small_f, LV_PART_MAIN);
    apply_width_compensation(title_lbl, ctx->width_compensation_percent);

    char cd[24] = {};
    if (is_active) {
      std::strncpy(cd, espcontrol_i18n("Now"), sizeof(cd) - 1);
    } else if (ev.start_epoch > now) {
      int64_t secs = static_cast<int64_t>(ev.start_epoch - now);
      char cdbuf[20] = {};
      ha_calendar_countdown_text(secs, cdbuf, sizeof(cdbuf));
      std::snprintf(cd, sizeof(cd), "%s %s", espcontrol_i18n("In"), cdbuf);
    }
    lv_obj_t *cd_lbl = lv_label_create(info);
    if (!cd_lbl) {
      ESP_LOGW("ha_calendar", "Unable to create calendar modal countdown label");
      ha_calendar_modal_set_status("Not enough memory");
      return;
    }
    lv_label_set_text(cd_lbl, cd);
    lv_obj_set_style_text_color(cd_lbl, lv_color_hex(title_col), LV_PART_MAIN);
    if (tiny_f) lv_obj_set_style_text_font(cd_lbl, tiny_f, LV_PART_MAIN);

    // Divider (best-effort; a missing divider is cosmetic, not worth aborting).
    if (i + 1 < ui.event_count) {
      lv_obj_t *div = lv_obj_create(ui.list);
      if (div) {
        lv_obj_set_size(div, lv_pct(90), 1);
        lv_obj_set_style_bg_color(div, lv_color_hex(theme_display_color(current_theme().border)), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(div, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_border_width(div, 0, LV_PART_MAIN);
        lv_obj_set_style_shadow_width(div, 0, LV_PART_MAIN);
      }
    }
  }

  if (ui.event_count == 0) ha_calendar_modal_set_status("No more events today");
}

inline void ha_calendar_render_modal(HaCalendarCardCtx *ctx) {
  HaCalendarModalUi &ui = ha_calendar_modal_ui();
  if (!ha_calendar_ctx_valid(ctx) || ui.active != ctx || !ui.list) return;

  ha_calendar_sort_events();

  ControlModalLayout layout = control_modal_calc_layout(ctx->width_compensation_percent);
  lv_coord_t content_w = lv_obj_get_width(ui.list);
  if (content_w <= 0) content_w = layout.panel_w - layout.inset * 2;

  if (ctx->modal_layout == "column") {
    ha_calendar_render_column(ctx, content_w);
  } else {
    ha_calendar_render_compact(ctx, content_w);
  }
}

// ── Modal: service call ──────────────────────────────────────────────────────

inline uint32_t next_ha_calendar_call_id() {
#ifdef ESPCONTROL_SDK_HA_ACTION_IDS
  return ha_next_sdk_action_response_call_id();
#else
  static uint32_t call_id = 430000;
  return call_id++;
#endif
}

inline std::string ha_calendar_local_datetime_str(time_t epoch) {
  return espcontrol::ha_calendar::local_datetime_string(epoch);
}

inline time_t ha_calendar_today_midnight_epoch() {
  return espcontrol::ha_calendar::today_midnight(std::time(nullptr));
}

inline time_t ha_calendar_tomorrow_midnight_epoch() {
  return espcontrol::ha_calendar::tomorrow_midnight(std::time(nullptr));
}

// Response template for one entity: emits "start_epoch|end_epoch|title\n" for
// events that have not yet ended. Epoch seconds are timezone-independent.
inline std::string ha_calendar_response_template(const std::string &entity_id) {
  return espcontrol::ha_calendar::response_template(entity_id);
}

inline void ha_calendar_request_events_for_entity(HaCalendarCardCtx *ctx,
                                                    const std::string &entity_id) {
  HaCalendarModalUi &ui = ha_calendar_modal_ui();
  if (!ha_api_state_connected()) {
    if (ui.active == ctx) {
      ui.waiting_for_ha = true;
      ha_calendar_modal_set_status("Waiting for Home Assistant");
    }
    return;
  }

  esphome::api::HomeassistantActionRequest req;
  uint32_t call_id = next_ha_calendar_call_id();
  const uint32_t generation = ha_subscription_generation();
  std::string tmpl = ha_calendar_response_template(entity_id);
  std::string start_dt = ha_calendar_local_datetime_str(ha_calendar_today_midnight_epoch());
  std::string end_dt = ha_calendar_local_datetime_str(ha_calendar_tomorrow_midnight_epoch());

  if (!ha_action_begin(req, "calendar.get_events", false, 3, call_id)) {
    if (ui.active == ctx && ha_calendar_ctx_current(ctx, generation)) {
      ui.pending_entity_count--;
      if (ui.pending_entity_count <= 0) ha_calendar_modal_set_status("Could not load");
    }
    return;
  }
  req.wants_response = true;
  req.response_template = decltype(req.response_template)(tmpl);
  ha_action_add_entity(req, entity_id);
  ha_action_add_data(req, "start_date_time", start_dt.c_str());
  ha_action_add_data(req, "end_date_time", end_dt.c_str());

  if (!ha_register_action_response_callback(req.call_id,
    [ctx, call_id, generation](const esphome::api::ActionResponse &response) {
      (void) call_id;
      HaCalendarModalUi &ui = ha_calendar_modal_ui();
      if (ui.active != ctx || !ha_calendar_ctx_current(ctx, generation)) return;
      ui.pending_entity_count--;
      if (!response.is_success()) {
        if (ui.pending_entity_count <= 0)
          ha_calendar_modal_set_status("Could not load");
        return;
      }
      JsonVariantConst rv = response.get_json()["response"];
      const char *payload = rv.as<const char *>();
      if (payload) ha_calendar_parse_and_merge(payload);
      if (ui.pending_entity_count <= 0) {
        ui.waiting_for_ha = false;
        ha_calendar_render_modal(ctx);
      }
    })) {
    if (ui.active == ctx && ha_calendar_ctx_current(ctx, generation)) {
      ui.pending_entity_count--;
      if (ui.pending_entity_count <= 0) ha_calendar_modal_set_status("Could not load");
    }
    return;
  }

  if (!ha_action_send(req)) {
    ha_cancel_action_response_callback(call_id, "send failed");
    if (ui.active == ctx && ha_calendar_ctx_current(ctx, generation)) {
      ui.pending_entity_count--;
      if (ui.pending_entity_count <= 0) {
        if (!ha_api_state_connected()) {
          ui.waiting_for_ha = true;
          ha_calendar_modal_set_status("Waiting for Home Assistant");
        } else {
          ha_calendar_modal_set_status("Could not load");
        }
      }
    }
  }
}

// ── Card face: background next-event poll ─────────────────────────────────────

// Scan a "H:MM|H:MM|title" payload for the earliest event that STARTS after now
// and fold it into the card's in-flight candidate (ctx->fetch_best_*).
inline void ha_calendar_card_scan_payload(HaCalendarCardCtx *ctx,
                                          const char *payload) {
  if (!payload || !payload[0]) return;
  time_t now = std::time(nullptr);
  auto *parsed = ha_calendar_parse_scratch();
  const size_t count = espcontrol::ha_calendar::parse_events(payload, parsed, HA_CALENDAR_MAX_EVENTS);
  espcontrol::ha_calendar::PollSummary summary;
  summary.next_valid = ctx->fetch_best_start != 0;
  summary.next_start = ctx->fetch_best_start;
  summary.active_valid = ctx->fetch_active_end != 0;
  summary.active_start = ctx->fetch_active_start;
  summary.active_end = ctx->fetch_active_end;
  const time_t previous_best = ctx->fetch_best_start;
  espcontrol::ha_calendar::fold_summary(summary, parsed, count, now);
  if (summary.next_valid && summary.next_start != previous_best) {
    ctx->fetch_best_start = summary.next_start;
    ctx->fetch_best_title.assign(summary.next_title.data(), summary.next_title.size());
  }
  if (summary.active_valid) {
    ctx->fetch_active_start = summary.active_start;
    ctx->fetch_active_end = summary.active_end;
  }
}

// Poll calendar.get_events for every configured entity and commit the earliest
// upcoming event into ctx->next_* so Next mode can show it even while an event
// is active. Modeled on the modal's per-entity request, but card-scoped.
inline void ha_calendar_card_fetch(HaCalendarCardCtx *ctx) {
  if (!ha_calendar_ctx_valid(ctx) || ctx->entities.empty()) return;
  if (!ha_api_state_connected()) return;

  ctx->fetch_best_start = 0;
  ctx->fetch_best_title.clear();
  ctx->fetch_active_start = 0;
  ctx->fetch_active_end = 0;
  ctx->fetch_pending = static_cast<int>(ctx->entities.size());
  const uint32_t generation = ha_subscription_generation();
  std::string start_dt = ha_calendar_local_datetime_str(ha_calendar_today_midnight_epoch());
  std::string end_dt = ha_calendar_local_datetime_str(ha_calendar_tomorrow_midnight_epoch());

  auto finish_one = [generation](HaCalendarCardCtx *c) {
    if (!ha_calendar_ctx_current(c, generation)) return;
    if (c->fetch_pending > 0) c->fetch_pending--;
    if (c->fetch_pending <= 0) {
      c->next_start_epoch = c->fetch_best_start;
      c->next_title = c->fetch_best_title;
      c->next_valid = (c->fetch_best_start != 0);
      // Commit correct active-event epochs for Current mode progress bar
      if (c->fetch_active_end != 0) {
        c->poll_active_start = c->fetch_active_start;
        c->poll_active_end   = c->fetch_active_end;
        c->poll_active_valid = true;
      } else {
        c->poll_active_valid = false;
      }
      c->fetch_done = true;
      ha_calendar_apply_card_face(c);
    }
  };

  for (const auto &e : ctx->entities) {
    std::string entity_id = e.entity_id;
    esphome::api::HomeassistantActionRequest req;
    uint32_t call_id = next_ha_calendar_call_id();
    std::string tmpl = ha_calendar_response_template(entity_id);
    if (!ha_action_begin(req, "calendar.get_events", false, 3, call_id)) {
      finish_one(ctx);
      continue;
    }
    req.wants_response = true;
    req.response_template = decltype(req.response_template)(tmpl);
    ha_action_add_entity(req, entity_id);
    ha_action_add_data(req, "start_date_time", start_dt.c_str());
    ha_action_add_data(req, "end_date_time", end_dt.c_str());

    if (!ha_register_action_response_callback(req.call_id,
      [ctx, generation, finish_one](const esphome::api::ActionResponse &response) {
        if (!ha_calendar_ctx_current(ctx, generation)) return;
        if (response.is_success()) {
          JsonVariantConst rv = response.get_json()["response"];
          const char *payload = rv.as<const char *>();
          if (payload) ha_calendar_card_scan_payload(ctx, payload);
        }
        finish_one(ctx);
      })) {
      finish_one(ctx);
      continue;
    }
    if (!ha_action_send(req)) {
      ha_cancel_action_response_callback(call_id, "send failed");
      finish_one(ctx);
    }
  }
}

// ── Modal: open ──────────────────────────────────────────────────────────────

// Re-render the open modal so countdowns ("In 3 min", "Now") advance over time
// (events are cached; this only recomputes against the current clock).
inline void ha_calendar_modal_refresh_cb(lv_timer_t *) {
  HaCalendarModalUi &ui = ha_calendar_modal_ui();
  if (ui.active && ui.list && ha_calendar_ctx_valid(ui.active) && ui.event_count > 0) {
    ha_calendar_render_modal(ui.active);
  }
}

inline void ha_calendar_open_modal(HaCalendarCardCtx *ctx) {
  if (!ha_calendar_ctx_valid(ctx) || ctx->entities.empty()) return;
  if (!ha_calendar_modal_heap_available("calendar modal open")) return;

  ControlModalShell shell = control_modal_open_shell(
    ControlModalKind::HA_CALENDAR, ctx->btn, ctx->width_compensation_percent,
    ctx->chrome_icon_font ? ctx->chrome_icon_font : ctx->icon_font,
    ha_calendar_modal_hide);
  if (!shell.overlay || !shell.panel) return;

  HaCalendarModalUi &ui = ha_calendar_modal_ui();
  ui.active = ctx;
  ui.overlay = shell.overlay;
  ui.panel = shell.panel;
  ui.close_btn = shell.close_btn;
  ui.event_count = 0;
  ui.waiting_for_ha = false;
  std::memset(ui.events, 0, sizeof(ui.events));

  ControlModalLayout &layout = shell.layout;
  lv_coord_t content_w = shell.content_w;
  lv_coord_t gap = control_modal_scaled_px(18, layout.short_side);
  if (gap < 10) gap = 10;
  lv_coord_t title_y = layout.inset + layout.back_size / 2;
  lv_coord_t list_y = layout.inset + layout.back_size + gap;
  lv_coord_t list_h = layout.panel_h - list_y - layout.inset;
  if (list_h < 60) list_h = 60;
  lv_coord_t list_pad = control_modal_scaled_px(4, layout.short_side);
  if (list_pad < 2) list_pad = 2;
  lv_coord_t list_w = content_w - list_pad * 2;
  if (list_w < 80) { list_w = content_w; list_pad = 0; }

  std::string today = espcontrol_i18n("Today");
  std::string title_text = (ctx->entities.size() == 1)
    ? ha_calendar_card_label(ctx) + " \xc2\xb7 " + today
    : today;
  ui.title_lbl = control_modal_create_title(
    ui.panel, title_text, content_w - layout.back_size - gap,
    ctx->label_font, ctx->width_compensation_percent);
  lv_obj_set_style_text_color(ui.title_lbl, lv_color_hex(theme_display_color(current_theme().text_primary)), LV_PART_MAIN);
  lv_obj_update_layout(ui.title_lbl);
  lv_obj_align(ui.title_lbl, LV_ALIGN_TOP_RIGHT, 0,
    title_y - lv_obj_get_height(ui.title_lbl) / 2);

  lv_coord_t row_gap = control_modal_scaled_px(6, layout.short_side);
  if (row_gap < 4) row_gap = 4;
  ui.list = control_modal_create_scroll_list(ui.panel, list_w, list_h, row_gap);
  if (!ui.list) {
    ESP_LOGW("ha_calendar", "Unable to create calendar modal list");
    ha_calendar_modal_hide();
    return;
  }
  // Right gutter so the scrollbar sits beside the rows instead of over the
  // right-most content (countdowns).
  lv_coord_t sb_gutter = control_modal_scaled_px(10, layout.short_side);
  if (sb_gutter < 6) sb_gutter = 6;
  lv_obj_set_style_pad_right(ui.list, sb_gutter, LV_PART_MAIN);
  lv_obj_align(ui.list, LV_ALIGN_TOP_LEFT, layout.inset + list_pad, list_y);

  lv_obj_move_foreground(ui.overlay);

  // Keep the countdowns ticking while the modal stays open.
  ui.refresh_timer = lv_timer_create(ha_calendar_modal_refresh_cb, 30000, nullptr);

  // Kick off one request per entity
  ui.pending_entity_count = static_cast<int>(ctx->entities.size());
  ui.started_ms = esphome::millis();
  ha_calendar_modal_set_status("Loading");
  for (const auto &estate : ctx->entities) {
    ha_calendar_request_events_for_entity(ctx, estate.entity_id);
  }
}

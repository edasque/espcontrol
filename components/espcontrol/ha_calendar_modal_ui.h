#pragma once

// Home Assistant calendar events panel (shell, rows and status lines) shared
// by the legacy grid card (button_grid_ha_calendar.h) and the native page
// renderer (page_ha_calendar_modal.h). Include after the control-modal shell,
// theme, i18n and width-compensation helpers. Nothing here owns requests,
// timers or card contexts: each renderer keeps its own data and lifetime.

#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>

#include "ha_calendar_logic.h"

constexpr int    HA_CALENDAR_MAX_EVENTS = 24;
constexpr size_t HA_CALENDAR_TIME_DISPLAY_MAX_LEN = 8;  // "H:MM\0"

// Device 12h/24h clock format. The time tick (time.yaml) publishes the device's
// "Screen: Clock Format" here so the panel can format event times to match.
inline bool &ha_calendar_use_12h_flag() {
  static bool v = false;
  return v;
}
inline void ha_calendar_set_use_12h(bool v) { ha_calendar_use_12h_flag() = v; }

// Fonts, colours and options for one open panel. Captured at open time from
// the source card; the panel never reads them back from a card widget.
struct HaCalendarModalStyle {
  const lv_font_t *label_font = nullptr;        // title and status lines
  const lv_font_t *small_font = nullptr;        // event titles / start times
  const lv_font_t *tiny_font = nullptr;         // secondary row text
  const lv_font_t *icon_font = nullptr;         // fallback for the close button
  const lv_font_t *chrome_icon_font = nullptr;  // smaller icon font for the close button
  uint32_t accent_color = DEFAULT_ACCENT_COLOR;
  int width_compensation_percent = 100;
  int urgent_secs = static_cast<int>(espcontrol::ha_calendar::JUST_STARTED_SECS);
  bool column = false;  // "column" modal layout, otherwise compact
};

// Widgets of one open panel. status_lbl lives inside list and is recreated
// after every re-render (lv_obj_clean deletes it).
struct HaCalendarModalView {
  lv_obj_t *overlay = nullptr;
  lv_obj_t *panel = nullptr;
  lv_obj_t *close_btn = nullptr;
  lv_obj_t *title_lbl = nullptr;
  lv_obj_t *list = nullptr;
  lv_obj_t *status_lbl = nullptr;
};

// "Label · Today" for a single calendar, "Today" when several are merged.
inline std::string ha_calendar_modal_title(const std::string &card_label, size_t entity_count) {
  std::string today = espcontrol_i18n("Today");
  return entity_count == 1 ? card_label + " \xc2\xb7 " + today : today;
}

inline void ha_calendar_modal_event_time(char *buf, size_t len, time_t epoch, bool use_12h) {
  if (!buf || len == 0) return;
  buf[0] = '\0';
  struct tm local = {};
  if (!localtime_r(&epoch, &local)) return;
  espcontrol::ha_calendar::format_hm(buf, len, local.tm_hour, local.tm_min, use_12h);
}

// ── Status line ──────────────────────────────────────────────────────────────

inline void ha_calendar_modal_view_set_status(HaCalendarModalView &view,
                                              const HaCalendarModalStyle &style,
                                              const char *text) {
  bool wants = text && text[0];
  if (!wants && !view.status_lbl) return;
  if (!view.status_lbl && view.list) {
    view.status_lbl = lv_label_create(view.list);
    if (!view.status_lbl) return;
    lv_label_set_long_mode(view.status_lbl, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(view.status_lbl, lv_pct(100));
    lv_obj_set_style_text_color(view.status_lbl, lv_color_hex(theme_display_color(current_theme().text_muted)), LV_PART_MAIN);
    lv_obj_set_style_text_align(view.status_lbl, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    if (style.label_font)
      lv_obj_set_style_text_font(view.status_lbl, style.label_font, LV_PART_MAIN);
  }
  if (!view.status_lbl) return;
  lv_label_set_text(view.status_lbl, text ? text : "");
  if (wants) lv_obj_clear_flag(view.status_lbl, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_add_flag(view.status_lbl, LV_OBJ_FLAG_HIDDEN);
}

// Remove every row (and the status line) from the list.
inline void ha_calendar_modal_view_clear(HaCalendarModalView &view) {
  if (!view.list) return;
  lv_obj_clean(view.list);
  view.status_lbl = nullptr;
}

// ── Rows ─────────────────────────────────────────────────────────────────────

// "Now" for a running event, "In 1h 51m" for an upcoming one, empty otherwise.
inline void ha_calendar_modal_countdown(char *cd, size_t len, const espcontrol::ha_calendar::Event &ev,
                                        bool is_active, time_t now) {
  if (!cd || len == 0) return;
  cd[0] = '\0';
  if (is_active) {
    std::strncpy(cd, espcontrol_i18n("Now"), len - 1);
    cd[len - 1] = '\0';
  } else if (ev.start > now) {
    int64_t secs = static_cast<int64_t>(ev.start - now);
    char cdbuf[20] = {};
    espcontrol::ha_calendar::countdown_text(secs, cdbuf, sizeof(cdbuf));
    std::snprintf(cd, len, "%s %s", espcontrol_i18n("In"), cdbuf);
  }
}

inline void ha_calendar_modal_render_compact(HaCalendarModalView &view, const HaCalendarModalStyle &style,
                                             const espcontrol::ha_calendar::Event *events, int count,
                                             time_t now, bool use_12h) {
  if (!view.list) return;
  ha_calendar_modal_view_clear(view);

  for (int i = 0; i < count; i++) {
    const espcontrol::ha_calendar::Event &ev = events[i];
    bool is_active = ev.start <= now && ev.end > now;
    bool is_urgent = !is_active && ev.start > now &&
                     (ev.start - now) <= style.urgent_secs;

    uint32_t title_col = is_active || is_urgent ? style.accent_color : theme_display_color(current_theme().text_primary);
    uint32_t time_col  = is_active ? style.accent_color : theme_display_color(current_theme().text_muted);

    lv_obj_t *row = lv_obj_create(view.list);
    if (!row) {
      ESP_LOGW("ha_calendar", "Unable to create calendar modal row");
      ha_calendar_modal_view_set_status(view, style, "Not enough memory");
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
      lv_obj_set_style_bg_color(row, lv_color_hex(style.accent_color), LV_PART_MAIN);
    } else {
      lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, LV_PART_MAIN);
    }

    const lv_font_t *small_f = style.small_font ? style.small_font : style.label_font;
    const lv_font_t *tiny_f = style.tiny_font ? style.tiny_font : small_f;

    char cd[24] = {};
    ha_calendar_modal_countdown(cd, sizeof(cd), ev, is_active, now);

    // Line 1: meeting name on its own, full width (so it isn't squeezed by the
    // countdown and the scrollbar can't sit on top of the countdown).
    lv_obj_t *title_lbl = lv_label_create(row);
    if (!title_lbl) {
      ESP_LOGW("ha_calendar", "Unable to create calendar modal title");
      ha_calendar_modal_view_set_status(view, style, "Not enough memory");
      return;
    }
    lv_label_set_text(title_lbl, ev.title[0] ? ev.title : espcontrol_i18n("(untitled)"));
    lv_label_set_long_mode(title_lbl, LV_LABEL_LONG_DOT);
    lv_obj_set_width(title_lbl, lv_pct(100));
    lv_obj_set_style_text_color(title_lbl, lv_color_hex(title_col), LV_PART_MAIN);
    if (small_f) lv_obj_set_style_text_font(title_lbl, small_f, LV_PART_MAIN);
    apply_width_compensation(title_lbl, style.width_compensation_percent);

    // Line 2: time range (left) + countdown (right), on the same baseline.
    lv_obj_t *bottom = lv_obj_create(row);
    if (!bottom) {
      ESP_LOGW("ha_calendar", "Unable to create calendar modal metadata row");
      ha_calendar_modal_view_set_status(view, style, "Not enough memory");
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

    char start_display[HA_CALENDAR_TIME_DISPLAY_MAX_LEN] = {};
    char end_display[HA_CALENDAR_TIME_DISPLAY_MAX_LEN] = {};
    ha_calendar_modal_event_time(start_display, sizeof(start_display), ev.start, use_12h);
    ha_calendar_modal_event_time(end_display, sizeof(end_display), ev.end, use_12h);
    char time_range[20] = {};
    std::snprintf(time_range, sizeof(time_range), "%s \xe2\x80\x93 %s", start_display, end_display);
    lv_obj_t *time_lbl = lv_label_create(bottom);
    if (!time_lbl) {
      ESP_LOGW("ha_calendar", "Unable to create calendar modal time label");
      ha_calendar_modal_view_set_status(view, style, "Not enough memory");
      return;
    }
    lv_label_set_text(time_lbl, time_range);
    lv_obj_set_style_text_color(time_lbl, lv_color_hex(time_col), LV_PART_MAIN);
    if (tiny_f) lv_obj_set_style_text_font(time_lbl, tiny_f, LV_PART_MAIN);

    lv_obj_t *cd_lbl = lv_label_create(bottom);
    if (!cd_lbl) {
      ESP_LOGW("ha_calendar", "Unable to create calendar modal countdown label");
      ha_calendar_modal_view_set_status(view, style, "Not enough memory");
      return;
    }
    lv_label_set_text(cd_lbl, cd);
    lv_obj_set_style_text_color(cd_lbl, lv_color_hex(title_col), LV_PART_MAIN);
    if (tiny_f) lv_obj_set_style_text_font(cd_lbl, tiny_f, LV_PART_MAIN);
    lv_obj_set_style_margin_right(cd_lbl, 5, LV_PART_MAIN);  // nudge countdown left

    // Divider (best-effort; a missing divider is cosmetic, not worth aborting).
    if (i + 1 < count) {
      lv_obj_t *div = lv_obj_create(view.list);
      if (div) {
        lv_obj_set_size(div, lv_pct(90), 1);
        lv_obj_set_style_bg_color(div, lv_color_hex(theme_display_color(current_theme().border)), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(div, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_border_width(div, 0, LV_PART_MAIN);
        lv_obj_set_style_shadow_width(div, 0, LV_PART_MAIN);
      }
    }
  }

  if (count == 0) ha_calendar_modal_view_set_status(view, style, "No more events today");
}

inline void ha_calendar_modal_render_column(HaCalendarModalView &view, const HaCalendarModalStyle &style,
                                            const espcontrol::ha_calendar::Event *events, int count,
                                            time_t now, bool use_12h) {
  if (!view.list) return;
  ha_calendar_modal_view_clear(view);

  for (int i = 0; i < count; i++) {
    const espcontrol::ha_calendar::Event &ev = events[i];
    bool is_active = ev.start <= now && ev.end > now;
    bool is_urgent = !is_active && ev.start > now &&
                     (ev.start - now) <= style.urgent_secs;

    uint32_t accent = (is_active || is_urgent) ? style.accent_color : theme_display_color(current_theme().border);
    uint32_t title_col = (is_active || is_urgent) ? style.accent_color : theme_display_color(current_theme().text_primary);

    lv_obj_t *row = lv_obj_create(view.list);
    if (!row) {
      ESP_LOGW("ha_calendar", "Unable to create calendar modal row");
      ha_calendar_modal_view_set_status(view, style, "Not enough memory");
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
      lv_obj_set_style_bg_color(row, lv_color_hex(style.accent_color), LV_PART_MAIN);
    } else {
      lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, LV_PART_MAIN);
    }

    // Time column (start + end stacked)
    lv_obj_t *tcol = lv_obj_create(row);
    if (!tcol) {
      ESP_LOGW("ha_calendar", "Unable to create calendar modal time column");
      ha_calendar_modal_view_set_status(view, style, "Not enough memory");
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

    const lv_font_t *small_f = style.small_font ? style.small_font : style.label_font;
    const lv_font_t *tiny_f = style.tiny_font ? style.tiny_font : small_f;
    char start_display[HA_CALENDAR_TIME_DISPLAY_MAX_LEN] = {};
    char end_display[HA_CALENDAR_TIME_DISPLAY_MAX_LEN] = {};
    ha_calendar_modal_event_time(start_display, sizeof(start_display), ev.start, use_12h);
    ha_calendar_modal_event_time(end_display, sizeof(end_display), ev.end, use_12h);
    // Start time: prominent (white, or accent when active). End time: smaller, muted.
    lv_obj_t *sl = lv_label_create(tcol);
    if (!sl) {
      ESP_LOGW("ha_calendar", "Unable to create calendar modal start-time label");
      ha_calendar_modal_view_set_status(view, style, "Not enough memory");
      return;
    }
    lv_label_set_text(sl, start_display);
    lv_obj_set_style_text_color(sl, lv_color_hex(is_active ? style.accent_color : theme_display_color(current_theme().text_primary)), LV_PART_MAIN);
    if (small_f) lv_obj_set_style_text_font(sl, small_f, LV_PART_MAIN);

    lv_obj_t *el = lv_label_create(tcol);
    if (!el) {
      ESP_LOGW("ha_calendar", "Unable to create calendar modal end-time label");
      ha_calendar_modal_view_set_status(view, style, "Not enough memory");
      return;
    }
    lv_label_set_text(el, end_display);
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
      ha_calendar_modal_view_set_status(view, style, "Not enough memory");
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
      ha_calendar_modal_view_set_status(view, style, "Not enough memory");
      return;
    }
    lv_label_set_text(title_lbl, ev.title[0] ? ev.title : espcontrol_i18n("(untitled)"));
    lv_label_set_long_mode(title_lbl, LV_LABEL_LONG_DOT);
    lv_obj_set_width(title_lbl, lv_pct(100));
    lv_obj_set_style_text_color(title_lbl, lv_color_hex(title_col), LV_PART_MAIN);
    if (small_f) lv_obj_set_style_text_font(title_lbl, small_f, LV_PART_MAIN);
    apply_width_compensation(title_lbl, style.width_compensation_percent);

    char cd[24] = {};
    ha_calendar_modal_countdown(cd, sizeof(cd), ev, is_active, now);
    lv_obj_t *cd_lbl = lv_label_create(info);
    if (!cd_lbl) {
      ESP_LOGW("ha_calendar", "Unable to create calendar modal countdown label");
      ha_calendar_modal_view_set_status(view, style, "Not enough memory");
      return;
    }
    lv_label_set_text(cd_lbl, cd);
    lv_obj_set_style_text_color(cd_lbl, lv_color_hex(title_col), LV_PART_MAIN);
    if (tiny_f) lv_obj_set_style_text_font(cd_lbl, tiny_f, LV_PART_MAIN);

    // Divider (best-effort; a missing divider is cosmetic, not worth aborting).
    if (i + 1 < count) {
      lv_obj_t *div = lv_obj_create(view.list);
      if (div) {
        lv_obj_set_size(div, lv_pct(90), 1);
        lv_obj_set_style_bg_color(div, lv_color_hex(theme_display_color(current_theme().border)), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(div, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_border_width(div, 0, LV_PART_MAIN);
        lv_obj_set_style_shadow_width(div, 0, LV_PART_MAIN);
      }
    }
  }

  if (count == 0) ha_calendar_modal_view_set_status(view, style, "No more events today");
}

// Rebuild the list from start-sorted events against `now`.
inline void ha_calendar_modal_render_rows(HaCalendarModalView &view, const HaCalendarModalStyle &style,
                                          const espcontrol::ha_calendar::Event *events, int count,
                                          time_t now, bool use_12h) {
  if (!view.list) return;
  if (!events || count < 0) count = 0;
  if (count > HA_CALENDAR_MAX_EVENTS) count = HA_CALENDAR_MAX_EVENTS;
  if (style.column) {
    ha_calendar_modal_render_column(view, style, events, count, now, use_12h);
  } else {
    ha_calendar_modal_render_compact(view, style, events, count, now, use_12h);
  }
}

// ── Shell ────────────────────────────────────────────────────────────────────

// Open the panel chrome (overlay, close button, title, empty scroll list).
// `source_btn` supplies the corner radius (and the legacy clock-bar label);
// `close` runs when the user dismisses the panel. On false, any overlay that
// was created is left in view.overlay for the caller to delete.
inline bool ha_calendar_modal_open_view(HaCalendarModalView &view, const HaCalendarModalStyle &style,
                                        lv_obj_t *source_btn, const std::string &title_text,
                                        ControlModalCloseCallback close) {
  // The shell closes any active panel first, which may reset the caller's
  // storage for `view`: write it only after the shell exists.
  ControlModalShell shell = control_modal_open_shell(
    ControlModalKind::HA_CALENDAR, source_btn, style.width_compensation_percent,
    style.chrome_icon_font ? style.chrome_icon_font : style.icon_font,
    close);
  view = HaCalendarModalView();
  if (!shell.overlay || !shell.panel) {
    view.overlay = shell.overlay;
    return false;
  }
  view.overlay = shell.overlay;
  view.panel = shell.panel;
  view.close_btn = shell.close_btn;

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

  view.title_lbl = control_modal_create_title(
    view.panel, title_text, content_w - layout.back_size - gap,
    style.label_font, style.width_compensation_percent);
  if (!view.title_lbl) {
    ESP_LOGW("ha_calendar", "Unable to create calendar modal title");
    return false;
  }
  lv_obj_set_style_text_color(view.title_lbl, lv_color_hex(theme_display_color(current_theme().text_primary)), LV_PART_MAIN);
  lv_obj_update_layout(view.title_lbl);
  lv_obj_align(view.title_lbl, LV_ALIGN_TOP_RIGHT, 0,
    title_y - lv_obj_get_height(view.title_lbl) / 2);

  lv_coord_t row_gap = control_modal_scaled_px(6, layout.short_side);
  if (row_gap < 4) row_gap = 4;
  view.list = control_modal_create_scroll_list(view.panel, list_w, list_h, row_gap);
  if (!view.list) {
    ESP_LOGW("ha_calendar", "Unable to create calendar modal list");
    return false;
  }
  // Right gutter so the scrollbar sits beside the rows instead of over the
  // right-most content (countdowns).
  lv_coord_t sb_gutter = control_modal_scaled_px(10, layout.short_side);
  if (sb_gutter < 6) sb_gutter = 6;
  lv_obj_set_style_pad_right(view.list, sb_gutter, LV_PART_MAIN);
  lv_obj_align(view.list, LV_ALIGN_TOP_LEFT, layout.inset + list_pad, list_y);

  lv_obj_move_foreground(view.overlay);
  return true;
}

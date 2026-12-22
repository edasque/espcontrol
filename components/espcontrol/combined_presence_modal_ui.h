#pragma once

// Combined Presence panel: one row per person with a badge, the name, Home /
// Away / Unavailable and the last arrived / left times. Used by the native
// page renderer (page_combined_presence_modal.h). Include after the
// control-modal shell, theme, i18n and width-compensation helpers.
//
// The panel is built once per opening; combined_presence_modal_render() only
// rewrites texts and colours, so live refreshes never create or delete widgets.

#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>

#include "combined_presence_logic.h"
#include "display_color.h"

// Fonts and accent captured at open time from the source card.
struct CombinedPresenceModalStyle {
  const lv_font_t *label_font = nullptr;  // title, names, badge letters
  const lv_font_t *small_font = nullptr;  // status and times
  const lv_font_t *icon_font = nullptr;   // close button
  uint32_t accent = 0xFF8C00;
  int width_compensation_percent = 100;
};


struct CombinedPresenceModalRow {
  lv_obj_t *row = nullptr;
  lv_obj_t *badge = nullptr;
  lv_obj_t *badge_text = nullptr;
  lv_obj_t *name = nullptr;
  lv_obj_t *status = nullptr;
  lv_obj_t *arrived = nullptr;
  lv_obj_t *left = nullptr;
};

struct CombinedPresenceModalView {
  lv_obj_t *overlay = nullptr;
  lv_obj_t *panel = nullptr;
  lv_obj_t *close_btn = nullptr;
  lv_obj_t *title_lbl = nullptr;
  lv_obj_t *list = nullptr;
  CombinedPresenceModalRow rows[espcontrol::combined_presence::MAX_PEOPLE];
  size_t row_count = 0;
  uint32_t accent = 0xFF8C00;
};

inline lv_obj_t *combined_presence_modal_box(lv_obj_t *parent) {
  lv_obj_t *box = lv_obj_create(parent);
  if (!box) return nullptr;
  lv_obj_set_style_bg_opa(box, LV_OPA_TRANSP, LV_PART_MAIN);
  lv_obj_set_style_border_width(box, 0, LV_PART_MAIN);
  lv_obj_set_style_shadow_width(box, 0, LV_PART_MAIN);
  lv_obj_set_style_pad_all(box, 0, LV_PART_MAIN);
  lv_obj_set_style_radius(box, 0, LV_PART_MAIN);
  lv_obj_clear_flag(box, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_clear_flag(box, LV_OBJ_FLAG_CLICKABLE);
  return box;
}

inline lv_obj_t *combined_presence_modal_label(lv_obj_t *parent, const lv_font_t *font, int width_compensation,
                                               lv_text_align_t align) {
  lv_obj_t *label = lv_label_create(parent);
  if (!label) return nullptr;
  lv_label_set_text(label, "");
  lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
  lv_obj_set_width(label, lv_pct(100));
  lv_obj_set_style_text_align(label, align, LV_PART_MAIN);
  if (font) lv_obj_set_style_text_font(label, font, LV_PART_MAIN);
  apply_width_compensation(label, width_compensation);
  return label;
}

// Width of the times column: the longest line it shows ("arrived yest.
// 12:59 PM" in the small font), kept between 45% and 60% of the row and about
// 55% when the font cannot be measured. Names are short, so the name and
// status column gets the rest; LV_LABEL_LONG_DOT remains the safety net.
inline lv_coord_t combined_presence_modal_times_width(const lv_font_t *font, lv_coord_t list_w) {
  const lv_coord_t low = list_w * 45 / 100, high = list_w * 3 / 5;
  if (!font) return list_w * 55 / 100;
  lv_coord_t need = 0;
  char sample[64];
  for (const char *key : {"arrived", "left"}) {
    std::snprintf(sample, sizeof(sample), "%s %s 12:59 PM", espcontrol_i18n(key), espcontrol_i18n("yest."));
    lv_point_t size{};
    lv_text_get_size(&size, sample, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    if (size.x + 2 > need) need = size.x + 2;
  }
  return need < low ? low : need > high ? high : need;
}

// Build the panel with one row per person. names[i] is shown in full;
// badges[i] is the short badge text.
inline bool combined_presence_modal_open_view(
    CombinedPresenceModalView &view, const CombinedPresenceModalStyle &style, lv_obj_t *source_btn,
    const std::string &title, const std::string (&names)[espcontrol::combined_presence::MAX_PEOPLE],
    const char (&badges)[espcontrol::combined_presence::MAX_PEOPLE][espcontrol::combined_presence::BADGE_TEXT_MAX],
    size_t count, ControlModalCloseCallback close) {
  namespace cp = espcontrol::combined_presence;
  // The shell closes any active panel first, which may reset the caller's
  // storage for `view`: write it only after the shell exists.
  ControlModalShell shell = control_modal_open_shell(ControlModalKind::COMBINED_PRESENCE, source_btn,
                                                     style.width_compensation_percent, style.icon_font, close);
  view = CombinedPresenceModalView();
  view.overlay = shell.overlay;
  view.accent = style.accent;
  if (!shell.overlay || !shell.panel) return false;
  view.panel = shell.panel;
  view.close_btn = shell.close_btn;
  if (count > cp::MAX_PEOPLE) count = cp::MAX_PEOPLE;

  ControlModalLayout &layout = shell.layout;
  const lv_coord_t content_w = shell.content_w;
  lv_coord_t gap = control_modal_scaled_px(12, layout.short_side);
  if (gap < 8) gap = 8;
  const lv_coord_t title_y = layout.inset + layout.back_size / 2;
  const lv_coord_t after_title_y = layout.inset + layout.back_size + gap;
  const uint32_t primary = theme_display_color(current_theme().text_primary);
  const uint32_t muted = theme_display_color(current_theme().text_muted);
  const auto *small = style.small_font ? style.small_font : style.label_font;

  view.title_lbl = control_modal_create_title(view.panel, title, content_w - layout.back_size - gap,
                                              style.label_font, style.width_compensation_percent);
  if (!view.title_lbl) return false;
  lv_obj_set_style_text_color(view.title_lbl, lv_color_hex(muted), LV_PART_MAIN);
  lv_obj_update_layout(view.title_lbl);
  lv_obj_align(view.title_lbl, LV_ALIGN_TOP_MID, 0, title_y - lv_obj_get_height(view.title_lbl) / 2);

  lv_coord_t row_gap = control_modal_scaled_px(10, layout.short_side);
  if (row_gap < 6) row_gap = 6;
  lv_coord_t list_pad = control_modal_scaled_px(10, layout.short_side);
  if (list_pad < 4) list_pad = 4;
  lv_coord_t list_w = content_w - list_pad * 2;
  if (list_w < 120) {
    list_w = content_w;
    list_pad = 0;
  }
  lv_coord_t list_h = layout.panel_h - after_title_y - layout.inset;
  if (list_h < 40) list_h = 40;
  view.list = control_modal_create_scroll_list(view.panel, list_w, list_h, row_gap);
  if (!view.list) return false;
  lv_obj_align(view.list, LV_ALIGN_TOP_LEFT, layout.inset + list_pad, after_title_y);

  const lv_coord_t label_h = style.label_font && style.label_font->line_height > 0 ? style.label_font->line_height : 20;
  const lv_coord_t small_h = small && small->line_height > 0 ? small->line_height : 16;
  lv_coord_t row_h = label_h + small_h + control_modal_scaled_px(12, layout.short_side);
  if (row_h < 40) row_h = 40;
  // The badge stays a little smaller than the row so the name and status
  // keep their room next to the wider times column.
  lv_coord_t badge_d = row_h - control_modal_scaled_px(8, layout.short_side);
  if (badge_d > row_h * 3 / 4) badge_d = row_h * 3 / 4;
  lv_coord_t column_gap = control_modal_scaled_px(10, layout.short_side);
  if (column_gap < 4) column_gap = 4;
  const lv_coord_t times_w = combined_presence_modal_times_width(small, list_w);
  lv_coord_t info_w = list_w - badge_d - times_w - column_gap * 2;
  if (info_w < 40) info_w = 40;

  for (size_t i = 0; i < count; ++i) {
    auto &r = view.rows[i];
    r.row = combined_presence_modal_box(view.list);
    if (!r.row) return false;
    ++view.row_count;
    lv_obj_set_width(r.row, lv_pct(100));
    lv_obj_set_height(r.row, row_h);
    lv_obj_set_style_pad_column(r.row, column_gap, LV_PART_MAIN);
    lv_obj_set_layout(r.row, LV_LAYOUT_FLEX);
    lv_obj_set_style_flex_flow(r.row, LV_FLEX_FLOW_ROW, LV_PART_MAIN);
    lv_obj_set_style_flex_cross_place(r.row, LV_FLEX_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_set_style_flex_track_place(r.row, LV_FLEX_ALIGN_CENTER, LV_PART_MAIN);

    // Badge: every style property it ever changes is set here, so render()
    // only rewrites values.
    r.badge = combined_presence_modal_box(r.row);
    if (!r.badge) return false;
    lv_obj_set_size(r.badge, badge_d, badge_d);
    lv_obj_set_style_radius(r.badge, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_bg_color(r.badge, lv_color_hex(style.accent), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(r.badge, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_color(r.badge, lv_color_hex(muted), LV_PART_MAIN);
    lv_obj_set_style_border_width(r.badge, 2, LV_PART_MAIN);
    lv_obj_set_style_border_opa(r.badge, LV_OPA_COVER, LV_PART_MAIN);
    r.badge_text = lv_label_create(r.badge);
    if (!r.badge_text) return false;
    lv_label_set_text(r.badge_text, badges[i]);
    if (style.label_font) lv_obj_set_style_text_font(r.badge_text, style.label_font, LV_PART_MAIN);
    lv_obj_set_style_text_color(r.badge_text, lv_color_hex(primary), LV_PART_MAIN);
    lv_obj_center(r.badge_text);

    lv_obj_t *info = combined_presence_modal_box(r.row);
    if (!info) return false;
    lv_obj_set_size(info, info_w, LV_SIZE_CONTENT);
    lv_obj_set_layout(info, LV_LAYOUT_FLEX);
    lv_obj_set_style_flex_flow(info, LV_FLEX_FLOW_COLUMN, LV_PART_MAIN);
    r.name = combined_presence_modal_label(info, style.label_font, style.width_compensation_percent,
                                           LV_TEXT_ALIGN_LEFT);
    r.status = combined_presence_modal_label(info, small, style.width_compensation_percent, LV_TEXT_ALIGN_LEFT);
    if (!r.name || !r.status) return false;
    lv_label_set_text(r.name, names[i].c_str());
    lv_obj_set_style_text_color(r.name, lv_color_hex(primary), LV_PART_MAIN);
    lv_obj_set_style_text_color(r.status, lv_color_hex(muted), LV_PART_MAIN);

    lv_obj_t *times = combined_presence_modal_box(r.row);
    if (!times) return false;
    lv_obj_set_size(times, times_w, LV_SIZE_CONTENT);
    lv_obj_set_layout(times, LV_LAYOUT_FLEX);
    lv_obj_set_style_flex_flow(times, LV_FLEX_FLOW_COLUMN, LV_PART_MAIN);
    r.arrived = combined_presence_modal_label(times, small, style.width_compensation_percent, LV_TEXT_ALIGN_RIGHT);
    r.left = combined_presence_modal_label(times, small, style.width_compensation_percent, LV_TEXT_ALIGN_RIGHT);
    if (!r.arrived || !r.left) return false;
    lv_obj_set_style_text_color(r.arrived, lv_color_hex(muted), LV_PART_MAIN);
    lv_obj_set_style_text_color(r.left, lv_color_hex(muted), LV_PART_MAIN);
  }

  lv_obj_move_foreground(view.overlay);
  return true;
}

inline void combined_presence_modal_set_text(lv_obj_t *label, const char *text) {
  if (!label || !text) return;
  if (std::strcmp(lv_label_get_text(label), text) != 0) lv_label_set_text(label, text);
}

// Refresh every row from the current presence and history values.
inline void combined_presence_modal_render(CombinedPresenceModalView &view,
                                           const espcontrol::combined_presence::Person *people, size_t count, time_t now,
                                           bool use_12h) {
  namespace cp = espcontrol::combined_presence;
  if (!view.panel || !people) return;
  const uint32_t primary = theme_display_color(current_theme().text_primary);
  const uint32_t muted = theme_display_color(current_theme().text_muted);
  const uint32_t on_accent = display_text_color_for_bg(view.accent);
  if (view.title_lbl) lv_obj_set_style_text_color(view.title_lbl, lv_color_hex(muted), LV_PART_MAIN);
  const auto translate = [](const char *key) -> const char * { return espcontrol_i18n(key); };
  char when[32], line[64];
  for (size_t i = 0; i < view.row_count && i < count; ++i) {
    auto &r = view.rows[i];
    const auto presence = people[i].presence;
    const bool home = presence == cp::Presence::HOME;
    const bool away = presence == cp::Presence::AWAY;
    lv_obj_set_style_bg_opa(r.badge, home ? LV_OPA_COVER : LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_color(r.badge, lv_color_hex(home ? view.accent : muted), LV_PART_MAIN);
    lv_obj_set_style_border_opa(r.badge, home || away ? LV_OPA_COVER : LV_OPA_40, LV_PART_MAIN);
    lv_obj_set_style_text_color(r.badge_text, lv_color_hex(home ? on_accent : away ? primary : muted), LV_PART_MAIN);
    lv_obj_set_style_text_color(r.name, lv_color_hex(primary), LV_PART_MAIN);
    combined_presence_modal_set_text(r.status, espcontrol_i18n(home ? "Home" : away ? "Away" : "Unavailable"));
    lv_obj_set_style_text_color(r.status, lv_color_hex(home ? view.accent : muted), LV_PART_MAIN);
    cp::format_when(people[i].arrived, now, use_12h, when, sizeof(when), translate);
    std::snprintf(line, sizeof(line), "%s %s", espcontrol_i18n("arrived"), when);
    combined_presence_modal_set_text(r.arrived, line);
    cp::format_when(people[i].left, now, use_12h, when, sizeof(when), translate);
    std::snprintf(line, sizeof(line), "%s %s", espcontrol_i18n("left"), when);
    combined_presence_modal_set_text(r.left, line);
    lv_obj_set_style_text_color(r.arrived, lv_color_hex(muted), LV_PART_MAIN);
    lv_obj_set_style_text_color(r.left, lv_color_hex(muted), LV_PART_MAIN);
  }
}

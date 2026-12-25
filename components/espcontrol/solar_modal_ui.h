#pragma once

// Solar breakdown panel (shell, hero and sensor rows) shared by the legacy
// grid card (button_grid_solar.h) and the native page renderer
// (page_solar_modal.h). Include after the control-modal shell, theme, icon
// and width-compensation helpers. Nothing here owns subscriptions or card
// contexts: each renderer supplies the field values and keeps its lifetime.
//
// The panel is built once per opening; solar_modal_render() only rewrites
// texts, colours, visibility and the list position, so live refreshes never
// create or delete widgets.

#include <string>

#include "solar_logic.h"

// Fonts captured at open time from the source card.
struct SolarModalStyle {
  const lv_font_t *label_font = nullptr;  // title, row names and values, hero unit
  const lv_font_t *value_font = nullptr;  // hero number
  const lv_font_t *icon_font = nullptr;   // close button and row icons
  int width_compensation_percent = 100;
};

struct SolarModalRow {
  lv_obj_t *row = nullptr;
  lv_obj_t *icon = nullptr;
  lv_obj_t *name = nullptr;
  lv_obj_t *value = nullptr;
  espcontrol::solar::Field field = espcontrol::solar::NET;
  bool invert = false;  // Production honours invert_production
};

struct SolarModalView {
  lv_obj_t *overlay = nullptr;
  lv_obj_t *panel = nullptr;
  lv_obj_t *close_btn = nullptr;
  lv_obj_t *title_lbl = nullptr;
  lv_obj_t *hero_row = nullptr;
  lv_obj_t *hero_val = nullptr;
  lv_obj_t *hero_unit = nullptr;
  lv_obj_t *list = nullptr;
  SolarModalRow rows[espcontrol::solar::FIELD_COUNT];
  size_t row_count = 0;
  // Layout captured at open time; render() moves the list below the hero.
  lv_coord_t after_title_y = 0, gap = 8, hero_h = 0, panel_h = 0, inset = 0, list_x = 0;
};

// Build the panel. configured[i] (indexed by espcontrol::solar::Field) picks
// which sensor rows exist; their order follows espcontrol::solar::MODAL_ROWS.
inline bool solar_modal_open_view(SolarModalView &view, const SolarModalStyle &style, lv_obj_t *source_btn,
                                  const std::string &title, const bool (&configured)[espcontrol::solar::FIELD_COUNT],
                                  ControlModalCloseCallback close) {
  namespace solar = espcontrol::solar;
  // The shell closes any active panel first, which may reset the caller's
  // storage for `view`: write it only after the shell exists.
  ControlModalShell shell = control_modal_open_shell(ControlModalKind::SOLAR, source_btn,
                                                     style.width_compensation_percent, style.icon_font, close);
  view = SolarModalView();
  view.overlay = shell.overlay;
  if (!shell.overlay || !shell.panel) return false;
  view.panel = shell.panel;
  view.close_btn = shell.close_btn;

  ControlModalLayout &layout = shell.layout;
  const lv_coord_t content_w = shell.content_w;
  lv_coord_t gap = control_modal_scaled_px(12, layout.short_side);
  if (gap < 8) gap = 8;
  const lv_coord_t title_y = layout.inset + layout.back_size / 2;
  view.gap = gap;
  view.inset = layout.inset;
  view.panel_h = layout.panel_h;
  view.after_title_y = layout.inset + layout.back_size + gap;
  // Font metrics, not the label height: layout has not run yet.
  view.hero_h = (style.value_font ? style.value_font->line_height : 40) + gap;

  view.title_lbl = control_modal_create_title(view.panel, title, content_w - layout.back_size - gap,
                                              style.label_font, style.width_compensation_percent);
  if (!view.title_lbl) return false;
  lv_obj_set_style_text_color(view.title_lbl, lv_color_hex(theme_display_color(current_theme().text_muted)),
                              LV_PART_MAIN);
  lv_obj_update_layout(view.title_lbl);
  lv_obj_align(view.title_lbl, LV_ALIGN_TOP_MID, 0, title_y - lv_obj_get_height(view.title_lbl) / 2);

  // Hero row: transparent flex row sized to its content, hidden when there
  // is nothing to show.
  view.hero_row = lv_obj_create(view.panel);
  if (!view.hero_row) return false;
  lv_obj_set_width(view.hero_row, content_w);
  lv_obj_set_height(view.hero_row, LV_SIZE_CONTENT);
  lv_obj_set_style_bg_opa(view.hero_row, LV_OPA_TRANSP, LV_PART_MAIN);
  lv_obj_set_style_border_width(view.hero_row, 0, LV_PART_MAIN);
  lv_obj_set_style_shadow_width(view.hero_row, 0, LV_PART_MAIN);
  lv_obj_set_style_pad_all(view.hero_row, 0, LV_PART_MAIN);
  lv_obj_clear_flag(view.hero_row, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_clear_flag(view.hero_row, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_layout(view.hero_row, LV_LAYOUT_FLEX);
  lv_obj_set_style_flex_flow(view.hero_row, LV_FLEX_FLOW_ROW, LV_PART_MAIN);
  lv_obj_set_style_flex_main_place(view.hero_row, LV_FLEX_ALIGN_CENTER, LV_PART_MAIN);
  lv_obj_set_style_flex_cross_place(view.hero_row, LV_FLEX_ALIGN_CENTER, LV_PART_MAIN);
  lv_obj_set_style_pad_column(view.hero_row, 4, LV_PART_MAIN);
  view.hero_val = lv_label_create(view.hero_row);
  view.hero_unit = lv_label_create(view.hero_row);
  if (!view.hero_val || !view.hero_unit) return false;
  lv_label_set_text(view.hero_val, "");
  lv_label_set_text(view.hero_unit, "");
  if (style.value_font) lv_obj_set_style_text_font(view.hero_val, style.value_font, LV_PART_MAIN);
  if (style.label_font) lv_obj_set_style_text_font(view.hero_unit, style.label_font, LV_PART_MAIN);
  apply_width_compensation(view.hero_val, style.width_compensation_percent);
  apply_width_compensation(view.hero_unit, style.width_compensation_percent);
  lv_obj_align(view.hero_row, LV_ALIGN_TOP_MID, 0, view.after_title_y);
  lv_obj_add_flag(view.hero_row, LV_OBJ_FLAG_HIDDEN);

  // Scroll list of sensor rows; render() places it below the hero.
  lv_coord_t row_gap = control_modal_scaled_px(6, layout.short_side);
  if (row_gap < 4) row_gap = 4;
  lv_coord_t list_pad = control_modal_scaled_px(10, layout.short_side);
  if (list_pad < 4) list_pad = 4;
  lv_coord_t list_w = content_w - list_pad * 2;
  if (list_w < 80) {
    list_w = content_w;
    list_pad = 0;
  }
  view.list_x = layout.inset + list_pad;
  lv_coord_t list_h = layout.panel_h - view.after_title_y - layout.inset;
  if (list_h < 40) list_h = 40;
  view.list = control_modal_create_scroll_list(view.panel, list_w, list_h, row_gap);
  if (!view.list) return false;
  lv_obj_align(view.list, LV_ALIGN_TOP_LEFT, view.list_x, view.after_title_y);

  lv_coord_t row_h = style.label_font && style.label_font->line_height > 0
                         ? style.label_font->line_height + control_modal_scaled_px(8, layout.short_side)
                         : control_modal_scaled_px(28, layout.short_side);
  if (row_h < 24) row_h = 24;
  lv_coord_t icon_w = style.icon_font && style.icon_font->line_height > 0
                          ? style.icon_font->line_height + 4
                          : control_modal_scaled_px(22, layout.short_side);
  if (icon_w < 18) icon_w = 18;
  const lv_coord_t value_w = list_w * 2 / 5;
  lv_coord_t label_w = list_w - icon_w - 6 - value_w - 6;
  if (label_w < 30) label_w = 30;

  for (const auto &spec : solar::MODAL_ROWS) {
    if (!configured[spec.field]) continue;
    auto &r = view.rows[view.row_count];
    r.field = spec.field;
    r.invert = spec.invert;
    // FLEX row so icon, name and value never overlap.
    r.row = lv_obj_create(view.list);
    if (!r.row) return false;
    lv_obj_set_width(r.row, lv_pct(100));
    lv_obj_set_height(r.row, row_h);
    lv_obj_set_style_radius(r.row, 0, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(r.row, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(r.row, 0, LV_PART_MAIN);
    lv_obj_set_style_shadow_width(r.row, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(r.row, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_column(r.row, 6, LV_PART_MAIN);
    lv_obj_clear_flag(r.row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(r.row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_layout(r.row, LV_LAYOUT_FLEX);
    lv_obj_set_style_flex_flow(r.row, LV_FLEX_FLOW_ROW, LV_PART_MAIN);
    lv_obj_set_style_flex_cross_place(r.row, LV_FLEX_ALIGN_CENTER, LV_PART_MAIN);
    ++view.row_count;

    r.icon = lv_label_create(r.row);
    r.name = lv_label_create(r.row);
    r.value = lv_label_create(r.row);
    if (!r.icon || !r.name || !r.value) return false;
    lv_label_set_text(r.icon, find_icon(spec.icon));
    if (style.icon_font) lv_obj_set_style_text_font(r.icon, style.icon_font, LV_PART_MAIN);
    lv_obj_set_width(r.icon, icon_w);
    lv_obj_set_style_text_align(r.icon, LV_TEXT_ALIGN_LEFT, LV_PART_MAIN);

    lv_label_set_text(r.name, spec.label);
    lv_label_set_long_mode(r.name, LV_LABEL_LONG_DOT);
    lv_obj_set_width(r.name, label_w);
    if (style.label_font) lv_obj_set_style_text_font(r.name, style.label_font, LV_PART_MAIN);

    lv_label_set_text(r.value, "--");
    lv_label_set_long_mode(r.value, LV_LABEL_LONG_DOT);
    lv_obj_set_width(r.value, value_w);
    lv_obj_set_style_text_align(r.value, LV_TEXT_ALIGN_RIGHT, LV_PART_MAIN);
    if (style.label_font) lv_obj_set_style_text_font(r.value, style.label_font, LV_PART_MAIN);
  }

  lv_obj_move_foreground(view.overlay);
  return true;
}

inline void solar_modal_set_text(lv_obj_t *label, const char *text) {
  if (!label || !text) return;
  if (std::strcmp(lv_label_get_text(label), text) != 0) lv_label_set_text(label, text);
}

// Refresh the hero and rows from the current field values. The modal always
// applies the kW/kWh + decimal rule.
inline void solar_modal_render(SolarModalView &view, const espcontrol::solar::Fields &fields,
                               espcontrol::solar::Mode mode, bool invert_production) {
  namespace solar = espcontrol::solar;
  if (!view.panel || !view.list) return;
  const uint32_t primary = theme_display_color(current_theme().text_primary);
  const uint32_t muted = theme_display_color(current_theme().text_muted);
  if (view.title_lbl) lv_obj_set_style_text_color(view.title_lbl, lv_color_hex(muted), LV_PART_MAIN);

  const auto hero = solar::compute_hero(fields, mode, invert_production, true);
  if (view.hero_row) {
    if (hero.has) {
      const auto color = lv_color_hex(hero.sign >= 0 ? solar::HERO_POSITIVE_COLOR : solar::HERO_NEGATIVE_COLOR);
      solar_modal_set_text(view.hero_val, hero.text);
      solar_modal_set_text(view.hero_unit, hero.unit);
      lv_obj_set_style_text_color(view.hero_val, color, LV_PART_MAIN);
      lv_obj_set_style_text_color(view.hero_unit, color, LV_PART_MAIN);
      if (hero.unit[0])
        lv_obj_clear_flag(view.hero_unit, LV_OBJ_FLAG_HIDDEN);
      else
        lv_obj_add_flag(view.hero_unit, LV_OBJ_FLAG_HIDDEN);
      lv_obj_clear_flag(view.hero_row, LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_obj_add_flag(view.hero_row, LV_OBJ_FLAG_HIDDEN);
    }
  }
  // List below the hero (or directly below the title when there is none).
  const lv_coord_t list_y = view.after_title_y + (hero.has ? view.hero_h + view.gap : 0);
  lv_coord_t list_h = view.panel_h - list_y - view.inset;
  if (list_h < 40) list_h = 40;
  if (lv_obj_get_y(view.list) != list_y || lv_obj_get_height(view.list) != list_h) {
    lv_obj_set_height(view.list, list_h);
    lv_obj_align(view.list, LV_ALIGN_TOP_LEFT, view.list_x, list_y);
  }

  char text[solar::FLOW_TEXT_MAX + 1];
  for (size_t i = 0; i < view.row_count; ++i) {
    auto &r = view.rows[i];
    solar::row_text(fields[r.field], r.invert && invert_production, text, sizeof(text));
    solar_modal_set_text(r.value, text);
    lv_obj_set_style_text_color(r.icon, lv_color_hex(muted), LV_PART_MAIN);
    lv_obj_set_style_text_color(r.name, lv_color_hex(primary), LV_PART_MAIN);
    lv_obj_set_style_text_color(r.value, lv_color_hex(primary), LV_PART_MAIN);
  }
}

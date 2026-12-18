#pragma once

// Native Solar card drawing on a slot's borrowed draw surface (the per-slot
// object the forecast card also draws on). Called from that object's
// LV_EVENT_DRAW_MAIN only: it creates no widgets and sets no styles, and all
// text is formatted into stack buffers that LVGL copies (text_local).
//
//   Live/Today: battery corner (top right) and the Solar Power glyph (bottom
//               right, accent colour). The hero value, unit and label are the
//               slot's own labels.
//   Flow:       the legacy energy-flow diagram (button_grid_solar_flow.h):
//               ring nodes for Solar, Home and optionally Battery and Grid,
//               joined by translucent lines, with the same geometry, colours,
//               texts and ring percentages (solar_logic.h).

#include "lvgl.h"

#include "solar_logic.h"

namespace espcontrol::pages {
struct PageSolarDrawStyle {
  const lv_font_t *text_font{nullptr}, *small_font{nullptr}, *icon_font{nullptr};
  uint32_t foreground{0xFFFFFF}, accent{0xFF8C00};
};

inline void page_solar_draw_text(lv_layer_t* layer, const char* text, const lv_font_t* font, uint32_t color,
                                 lv_area_t area, lv_text_align_t align) {
  if (!layer || !text || !text[0] || !font) return;
  lv_draw_label_dsc_t label;
  lv_draw_label_dsc_init(&label);
  label.font = font;
  label.text = text;
  label.text_local = 1;
  label.color = lv_color_hex(color);
  label.align = align;
  lv_draw_label(layer, &label, &area);
}
// One line of text centred on x, with its top at y.
inline void page_solar_draw_centered(lv_layer_t* layer, const char* text, const lv_font_t* font, uint32_t color,
                                     int32_t x, int32_t y, int32_t half_width) {
  if (!font) return;
  page_solar_draw_text(layer, text, font, color, {x - half_width, y, x + half_width, y + font->line_height - 1},
                       LV_TEXT_ALIGN_CENTER);
}
inline void page_solar_draw_ring(lv_layer_t* layer, int32_t x, int32_t y, int size, uint32_t color, int percent) {
  lv_draw_arc_dsc_t arc;
  lv_draw_arc_dsc_init(&arc);
  arc.center = {x, y};
  arc.radius = static_cast<uint16_t>(size / 2);
  arc.width = solar::FLOW_ARC_WIDTH;
  arc.start_angle = solar::FLOW_ARC_START;
  arc.end_angle = solar::FLOW_ARC_START + solar::FLOW_ARC_SWEEP;
  // Track: darker tint, rounded ends.
  arc.color = lv_color_hex(solar::darken(color, 55));
  arc.rounded = 1;
  lv_draw_arc(layer, &arc);
  percent = solar::clamp_percent(percent);
  if (percent <= 0) return;
  // Fill: unrounded so its length stays proportional to the value.
  arc.color = lv_color_hex(color);
  arc.rounded = 0;
  arc.end_angle = solar::FLOW_ARC_START + solar::FLOW_ARC_SWEEP * percent / 100;
  lv_draw_arc(layer, &arc);
}
inline void page_solar_draw_line(lv_layer_t* layer, lv_point_t origin, const solar::FlowLine& line,
                                 uint32_t color) {
  if (!line.used || line.w <= 0 || line.h <= 0) return;
  lv_draw_rect_dsc_t rect;
  lv_draw_rect_dsc_init(&rect);
  rect.bg_color = lv_color_hex(color);
  rect.bg_opa = LV_OPA_50;
  rect.radius = 1;
  const lv_area_t area{origin.x + line.x, origin.y + line.y, origin.x + line.x + line.w - 1,
                       origin.y + line.y + line.h - 1};
  lv_draw_rect(layer, &rect, &area);
}
inline void page_solar_draw_dot(lv_layer_t* layer, lv_point_t origin, solar::FlowPoint center) {
  lv_draw_rect_dsc_t rect;
  lv_draw_rect_dsc_init(&rect);
  rect.bg_color = lv_color_hex(solar::FLOW_COLOR_JUNCTION);
  rect.bg_opa = LV_OPA_COVER;
  rect.radius = LV_RADIUS_CIRCLE;
  const lv_area_t area{origin.x + center.x - solar::FLOW_CENTER_R, origin.y + center.y - solar::FLOW_CENTER_R,
                       origin.x + center.x + solar::FLOW_CENTER_R - 1,
                       origin.y + center.y + solar::FLOW_CENTER_R - 1};
  lv_draw_rect(layer, &rect, &area);
}
// Ring, value inside and name above or below, as solar_flow_make_node().
inline void page_solar_draw_node(lv_layer_t* layer, lv_point_t origin, solar::FlowPoint at, int size,
                                 uint32_t color, const solar::FlowNode& node, uint32_t text_color,
                                 const char* name, bool name_above, const PageSolarDrawStyle& style) {
  const int32_t x = origin.x + at.x, y = origin.y + at.y, r = size / 2;
  page_solar_draw_ring(layer, x, y, size, color, node.percent);
  const auto* font = style.small_font;
  if (!font) return;
  const int32_t line = font->line_height;
  // The legacy value label sits one pixel above the ring's centre.
  page_solar_draw_centered(layer, node.text, font, text_color, x, y - 1 - line / 2, size);
  if (name_above)
    page_solar_draw_centered(layer, name, font, style.foreground, x, y - r - 7 - line, size);
  else
    page_solar_draw_centered(layer, name, font, style.foreground, x, y + r + 2, size);
}

inline void page_solar_draw(lv_layer_t* layer, lv_area_t area, int32_t width, int32_t height,
                            const solar::Fields& fields, solar::Mode mode, bool invert, float max_power_kw,
                            bool flow, const char* glyph, const PageSolarDrawStyle& style) {
  if (!layer) return;
  const lv_point_t origin{area.x1, area.y1};
  if (!flow) {
    (void)mode;
    char corner[solar::VALUE_MAX_LEN + solar::UNIT_MAX_LEN + 1];
    solar::battery_corner(fields[solar::BATTERY], corner, sizeof(corner));
    if (style.text_font)
      page_solar_draw_text(layer, corner, style.text_font, style.foreground,
                           {area.x1, area.y1, area.x2, area.y1 + style.text_font->line_height - 1},
                           LV_TEXT_ALIGN_RIGHT);
    if (glyph && glyph[0] && style.icon_font)
      page_solar_draw_text(layer, glyph, style.icon_font, style.accent,
                           {area.x1, area.y2 - style.icon_font->line_height + 1, area.x2, area.y2},
                           LV_TEXT_ALIGN_RIGHT);
    return;
  }
  if (width < 20 || height < 20) return;
  const auto face = solar::compute_flow(fields, invert, max_power_kw);
  const bool two_by_two = solar::flow_two_by_two(width, height, face.has_battery, face.has_grid);
  const auto layout = solar::flow_layout(width, height, two_by_two, face.has_battery);
  const int size = layout.node_size;
  // Lines behind the nodes, the junction dot in front of the lines.
  page_solar_draw_line(layer, origin, layout.line_top, solar::FLOW_COLOR_SOLAR);
  if (layout.two_by_two) {
    if (layout.battery && face.has_battery)
      page_solar_draw_line(layer, origin, layout.line_bot, solar::FLOW_COLOR_BATTERY);
    if (face.has_grid) page_solar_draw_line(layer, origin, layout.line_left, style.accent);
    page_solar_draw_line(layer, origin, layout.line_right, solar::FLOW_COLOR_SOLAR);
  }
  page_solar_draw_node(layer, origin, layout.solar, size, solar::FLOW_COLOR_SOLAR, face.solar,
                       solar::FLOW_COLOR_SOLAR, "Solar", true, style);
  page_solar_draw_node(layer, origin, layout.home, size, solar::FLOW_COLOR_HOME, face.home,
                       solar::FLOW_COLOR_HOME, "Home", false, style);
  if (!layout.two_by_two) return;
  if (layout.battery && face.has_battery)
    page_solar_draw_node(layer, origin, layout.battery_node, size, solar::FLOW_COLOR_BATTERY, face.battery,
                         solar::FLOW_COLOR_BATTERY, "Battery", true, style);
  if (face.has_grid)
    page_solar_draw_node(layer, origin, layout.grid_node, size, style.accent, face.grid, face.grid_text_color,
                         face.grid_label, false, style);
  if (layout.center_used) page_solar_draw_dot(layer, origin, layout.center);
}
}  // namespace espcontrol::pages

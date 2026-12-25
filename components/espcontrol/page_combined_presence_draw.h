#pragma once

// Native Combined Presence card drawing on a slot's borrowed draw surface
// (the per-slot object the forecast and Solar cards also draw on). Called from
// that object's LV_EVENT_DRAW_MAIN only: it creates no widgets and sets no
// styles; badge texts live in the caller's face and LVGL copies them
// (text_local).
//
//   Home:        filled accent disc, contrasting letters, soft accent halo.
//   Away:        thin ring and letters in the card's text colour, muted.
//   Unavailable: dashed, dim ring and dim letters.
//
// The summary text is the slot's own label (bottom 22% of the tile).

#include <cstdint>
#include <cstring>

#include "lvgl.h"

#include "combined_presence_logic.h"
#include "display_color.h"

namespace espcontrol::pages {
struct PageCombinedPresenceDrawStyle {
  // Candidate letter fonts; the largest that fits each badge is used.
  const lv_font_t* fonts[4]{};
  uint32_t foreground{0xFFFFFF}, accent{0xFF8C00};
};

namespace combined_presence_draw {
inline uint32_t next_codepoint(const char* text, size_t& at) {
  const auto lead = static_cast<unsigned char>(text[at]);
  const size_t length = combined_presence::detail::utf8_length(lead);
  if (length == 0) {
    ++at;
    return '?';
  }
  uint32_t point = length == 1 ? lead : lead & ((1u << (7 - length)) - 1u);
  for (size_t i = 1; i < length; ++i) {
    const auto next = static_cast<unsigned char>(text[at + i]);
    if ((next & 0xC0) != 0x80) {
      at += i;
      return '?';
    }
    point = (point << 6) | (next & 0x3F);
  }
  at += length;
  return point;
}
inline int32_t text_width(const lv_font_t* font, const char* text) {
  int32_t width = 0;
  for (size_t at = 0; text[at] != '\0';) {
    const uint32_t letter = next_codepoint(text, at);
    size_t peek = at;
    const uint32_t next = text[peek] != '\0' ? next_codepoint(text, peek) : 0;
    width += lv_font_get_glyph_width(font, letter, next);
  }
  return width;
}
// The largest candidate whose letters fit inside a badge of radius r.
inline const lv_font_t* badge_font(const PageCombinedPresenceDrawStyle& style, const char* text, int32_t r) {
  const lv_font_t* best = nullptr;
  const lv_font_t* smallest = nullptr;
  for (const auto* font : style.fonts) {
    if (!font) continue;
    if (!smallest || font->line_height < smallest->line_height) smallest = font;
    if (font->line_height > r * 13 / 10) continue;
    if (text_width(font, text) > r * 3 / 2) continue;
    if (!best || font->line_height > best->line_height) best = font;
  }
  return best ? best : smallest;
}
inline void disc(lv_layer_t* layer, int32_t x, int32_t y, int32_t r, uint32_t color) {
  lv_draw_rect_dsc_t rect;
  lv_draw_rect_dsc_init(&rect);
  rect.bg_color = lv_color_hex(color);
  rect.bg_opa = LV_OPA_COVER;
  rect.radius = LV_RADIUS_CIRCLE;
  const lv_area_t area{x - r, y - r, x + r - 1, y + r - 1};
  lv_draw_rect(layer, &rect, &area);
}
inline void ring(lv_layer_t* layer, int32_t x, int32_t y, int32_t r, int32_t width, uint32_t color, lv_opa_t opa,
                 int32_t start = 0, int32_t end = 360) {
  if (r <= 0) return;
  lv_draw_arc_dsc_t arc;
  lv_draw_arc_dsc_init(&arc);
  arc.center = {x, y};
  arc.radius = static_cast<uint16_t>(r);
  arc.width = width;
  arc.start_angle = start;
  arc.end_angle = end;
  arc.color = lv_color_hex(color);
  arc.opa = opa;
  arc.rounded = 0;
  lv_draw_arc(layer, &arc);
}
inline void letters(lv_layer_t* layer, const char* text, int32_t x, int32_t y, int32_t r, uint32_t color,
                    lv_opa_t opa, const PageCombinedPresenceDrawStyle& style) {
  if (!text || !text[0]) return;
  const auto* font = badge_font(style, text, r);
  if (!font) return;
  lv_draw_label_dsc_t label;
  lv_draw_label_dsc_init(&label);
  label.font = font;
  label.text = text;
  label.text_local = 1;
  label.color = lv_color_hex(color);
  label.opa = opa;
  label.align = LV_TEXT_ALIGN_CENTER;
  const int32_t half = font->line_height / 2;
  const lv_area_t area{x - r * 2, y - half, x + r * 2, y - half + font->line_height - 1};
  lv_draw_label(layer, &label, &area);
}
}  // namespace combined_presence_draw

// Draws up to four badges inside `area` (the slot's content box).
inline void page_combined_presence_draw(lv_layer_t* layer, lv_area_t area, const combined_presence::Presence* people,
                                        const char (*badges)[combined_presence::BADGE_TEXT_MAX], size_t count,
                                        const PageCombinedPresenceDrawStyle& style) {
  namespace cp = combined_presence;
  namespace draw = combined_presence_draw;
  if (!layer || !people || !badges || count == 0) return;
  const int32_t width = area.x2 - area.x1 + 1, height = area.y2 - area.y1 + 1;
  if (width < 8 || height < 8 || width > INT16_MAX || height > INT16_MAX) return;
  cp::BadgeSlot slots[cp::MAX_PEOPLE];
  count = cp::badge_layout(count, static_cast<int16_t>(width), static_cast<int16_t>(height), slots);
  const uint32_t on_accent = display_text_color_for_bg(style.accent);
  for (size_t i = 0; i < count; ++i) {
    const int32_t x = area.x1 + slots[i].cx, y = area.y1 + slots[i].cy;
    // Keep the halo inside the slot: shrink the badge to make room for it.
    const int32_t halo = slots[i].r >= 20 ? 3 : 2;
    const int32_t r = slots[i].r - halo - 1;
    if (r < 4) continue;
    switch (people[i]) {
      case cp::Presence::HOME:
        draw::ring(layer, x, y, r + halo + 1, halo, style.accent, LV_OPA_40);
        draw::disc(layer, x, y, r, style.accent);
        draw::letters(layer, badges[i], x, y, r, on_accent, LV_OPA_COVER, style);
        break;
      case cp::Presence::AWAY:
        draw::ring(layer, x, y, r, 2, style.foreground, LV_OPA_50);
        draw::letters(layer, badges[i], x, y, r, style.foreground, LV_OPA_70, style);
        break;
      case cp::Presence::UNAVAILABLE:
        for (int32_t angle = 0; angle < 360; angle += 30)
          draw::ring(layer, x, y, r, 2, style.foreground, LV_OPA_30, angle, angle + 15);
        draw::letters(layer, badges[i], x, y, r, style.foreground, LV_OPA_40, style);
        break;
    }
  }
}
}  // namespace espcontrol::pages

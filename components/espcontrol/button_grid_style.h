#pragma once

// The user accent remains separate from the neutral runtime theme.

#include "theme_palette.h"

constexpr uint32_t DEFAULT_ACCENT_COLOR_RAW = 0xFF8C00;
constexpr uint32_t DEFAULT_ACCENT_COLOR = correct_display_color(DEFAULT_ACCENT_COLOR_RAW);
constexpr uint32_t CARD_ACCENT_TEXT_COLOR = 0xFFFFFF;
constexpr uint32_t CARD_CONTRAST_DARK_COLOR = theme_display_color(DARK_THEME.surface_secondary);

constexpr uint32_t readable_text_color_for_bg(uint32_t bg_color) {
  return display_text_color_for_bg(bg_color);
}

static_assert(readable_text_color_for_bg(0xFFFFFF) ==
                  theme_display_color(DARK_THEME.surface_secondary),
              "light backgrounds need dark text");
static_assert(readable_text_color_for_bg(0x000000) ==
                  DARK_THEME.text_primary,
              "dark backgrounds need light text");

inline uint32_t &current_button_primary_color_ref() {
  static uint32_t color = DEFAULT_ACCENT_COLOR;
  return color;
}

inline void set_current_button_primary_color(uint32_t color) {
  current_button_primary_color_ref() = color;
}

inline uint32_t current_button_primary_color() {
  return current_button_primary_color_ref();
}

// Derive a lighter shade of an RGB color by moving each channel toward white by
// `percent`. Used to compute an accent tint from the user's chosen primary
// color at runtime, so the accent tracks whatever primary is configured instead
// of being a hardcoded literal.
inline uint32_t lighten_color(uint32_t rgb, int percent) {
  if (percent <= 0) return rgb;
  if (percent > 100) percent = 100;
  int r = (rgb >> 16) & 0xFF;
  int g = (rgb >> 8) & 0xFF;
  int b = rgb & 0xFF;
  r += (255 - r) * percent / 100;
  g += (255 - g) * percent / 100;
  b += (255 - b) * percent / 100;
  return (static_cast<uint32_t>(r) << 16) | (static_cast<uint32_t>(g) << 8) |
         static_cast<uint32_t>(b);
}

// Darken an RGB color by reducing each channel toward black by `percent`
// (e.g. a darkened-primary fill behind primary-colored text).
inline uint32_t darken_color(uint32_t rgb, int percent) {
  if (percent <= 0) return rgb;
  if (percent > 100) percent = 100;
  int r = (rgb >> 16) & 0xFF;
  int g = (rgb >> 8) & 0xFF;
  int b = rgb & 0xFF;
  r -= r * percent / 100;
  g -= g * percent / 100;
  b -= b * percent / 100;
  return (static_cast<uint32_t>(r) << 16) | (static_cast<uint32_t>(g) << 8) |
         static_cast<uint32_t>(b);
}

// Mix `percent` of `over` into `base` (e.g. a faint accent tint over a surface).
inline uint32_t blend_color(uint32_t base, uint32_t over, int percent) {
  if (percent <= 0) return base;
  if (percent > 100) percent = 100;
  int br = (base >> 16) & 0xFF, bg = (base >> 8) & 0xFF, bb = base & 0xFF;
  int orr = (over >> 16) & 0xFF, og = (over >> 8) & 0xFF, ob = over & 0xFF;
  int r = br + (orr - br) * percent / 100;
  int g = bg + (og - bg) * percent / 100;
  int b = bb + (ob - bb) * percent / 100;
  return (static_cast<uint32_t>(r) << 16) | (static_cast<uint32_t>(g) << 8) |
         static_cast<uint32_t>(b);
}

// Card-specific values: the on color belongs to user configuration, while
// neutral defaults are sampled from the active theme when a card is built.
struct CardPalette {
  bool has_on = false;
  bool has_off = false;
  bool has_sensor_color = false;
  bool custom_background = false;
  bool explicit_active_color = false;
  uint32_t on_val = DEFAULT_ACCENT_COLOR;
  uint32_t off_val = theme_display_color(current_theme().surface_card);
  uint32_t sensor_val = theme_display_color(current_theme().surface_secondary);
  uint32_t surface_sensor_val = theme_display_color(current_theme().surface_sensor);
  uint32_t progress_val = DEFAULT_ACCENT_COLOR;
};

inline uint32_t card_slider_fill_color(const CardPalette &palette) {
  if (palette.explicit_active_color) return palette.on_val;
  return palette.custom_background ? card_slider_fill_color(palette.off_val)
    : (palette.has_on ? palette.on_val : DEFAULT_ACCENT_COLOR);
}

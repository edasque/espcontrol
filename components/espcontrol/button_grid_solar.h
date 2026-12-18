#pragma once

// Internal implementation detail for button_grid.h. Include button_grid.h from device YAML.

// Solar card: context struct, card-face render, subscriptions and the
// breakdown modal. Option parsing, formatting, the Net cascade and the Flow
// maths live in solar_logic.h, shared with the native renderer.

#include "solar_logic.h"
#include "solar_modal_ui.h"


constexpr uint32_t SOLAR_CTX_MAGIC = 0x504C5253;  // "PLRS"

constexpr size_t SOLAR_FIELD_VALUE_MAX_LEN = espcontrol::solar::VALUE_MAX_LEN;
constexpr size_t SOLAR_FIELD_UNIT_MAX_LEN = espcontrol::solar::UNIT_MAX_LEN;

struct SolarField {
  std::string entity_id;
  std::string value;    // raw state string from HA
  std::string unit;     // unit_of_measurement
  bool available = false;
};

struct SolarFlowWidgets;  // defined in button_grid_solar_flow.h

struct SolarCardCtx {
  uint32_t magic = SOLAR_CTX_MAGIC;
  lv_obj_t *btn = nullptr;
  lv_obj_t *value_lbl = nullptr;   // sensor_lbl: hero value
  lv_obj_t *unit_lbl = nullptr;    // hero unit
  lv_obj_t *label_lbl = nullptr;   // bottom label: hero type name
  lv_obj_t *icon_lbl = nullptr;    // solar glyph top-left
  lv_obj_t *corner_lbl = nullptr;  // battery % top-right
  SolarFlowWidgets *flow_widgets = nullptr;  // flow mode LVGL widgets
  const lv_font_t *small_font  = nullptr;   // smallest available font for flow labels
  const lv_font_t *value_font = nullptr;
  const lv_font_t *label_font = nullptr;
  const lv_font_t *icon_font = nullptr;
  uint32_t accent_color = DEFAULT_ACCENT_COLOR;
  uint32_t off_color = theme_display_color(current_theme().surface_card);
  int width_compensation_percent = 100;
  std::string mode;  // "live" or "today"
  bool invert_production = false;
  double max_power_kw = 0.0;  // rated max output (kW); 0 = unset → Flow shows a full circle
  SolarField production, consumption, net, battery, from_grid, to_grid;
  bool available = false;
};

inline bool solar_ctx_valid(SolarCardCtx *c) {
  return c && c->magic == SOLAR_CTX_MAGIC;
}

// ---------------------------------------------------------------------------
// Net-cascade hero computation
// ---------------------------------------------------------------------------

struct SolarHero {
  std::string text;
  std::string unit;
  std::string label;
  bool has = false;
  int sign = 1;   // 1 = green (surplus), -1 = red (importing)
};

// See espcontrol::solar::format_qty: W/Wh ≥ 1000 → kW/kWh with one decimal,
// otherwise at most one decimal with trailing zeros stripped.
inline std::string solar_format_qty(double v, const std::string &unit,
                                    std::string &out_unit) {
  return espcontrol::solar::format_qty(v, unit, out_unit);
}

// Live-card smart precision (see espcontrol::solar::format_value).
inline std::string solar_format_value(double v) {
  char buf[48];
  espcontrol::solar::format_value(v, buf, sizeof(buf));
  return std::string(buf);
}

// The shared logic's view of this card's six fields. Views borrow ctx.
inline void solar_fields(const SolarCardCtx *c, espcontrol::solar::Fields &f) {
  const SolarField *src[espcontrol::solar::FIELD_COUNT] = {
    &c->production, &c->consumption, &c->net, &c->battery, &c->from_grid, &c->to_grid};
  for (size_t i = 0; i < espcontrol::solar::FIELD_COUNT; ++i) {
    f[i].configured = !src[i]->entity_id.empty();
    f[i].available = src[i]->available;
    f[i].value = src[i]->value;
    f[i].unit = src[i]->unit;
  }
}

inline espcontrol::solar::Mode solar_mode(const SolarCardCtx *c) {
  return espcontrol::solar::parse_mode(c->mode);
}

inline SolarHero solar_compute_hero(const SolarCardCtx *c, bool scale_units) {
  espcontrol::solar::Fields fields;
  solar_fields(c, fields);
  const auto hero = espcontrol::solar::compute_hero(fields, solar_mode(c), c->invert_production, scale_units);
  SolarHero h;
  h.has = hero.has;
  h.sign = hero.sign;
  if (hero.has) {
    h.text = hero.text;
    h.unit = hero.unit;
    h.label = hero.label;
  }
  return h;  // has=false → show placeholder
}

// ---------------------------------------------------------------------------
// Card-face render
// ---------------------------------------------------------------------------

// Forward declaration — defined in button_grid_solar_flow.h (included at bottom)
inline void solar_flow_apply_card_face(SolarCardCtx *ctx);

inline void solar_apply_card_face(SolarCardCtx *ctx) {
  if (!ctx || !ctx->btn) return;

  // Flow mode: delegate entirely to the flow renderer
  if (ctx->mode == "flow") {
    solar_flow_apply_card_face(ctx);
    return;
  }

  // Reset background
  lv_style_selector_t sel =
    static_cast<lv_style_selector_t>(LV_PART_MAIN) | LV_STATE_DEFAULT;
  lv_obj_set_style_bg_color(ctx->btn, lv_color_hex(ctx->off_color), sel);
  lv_obj_set_style_bg_grad_dir(ctx->btn, LV_GRAD_DIR_NONE, sel);

  // Live cards keep "smart precision"; "today" cards use the kW/kWh + decimal
  // rule (same as the modal).
  SolarHero hero = solar_compute_hero(ctx, ctx->mode == "today");

  uint32_t hero_color = (hero.sign >= 0) ? 0x5BD17A : 0xFF6B6B;

  // Hero value label
  if (ctx->value_lbl) {
    if (hero.has) {
      lv_label_set_text(ctx->value_lbl, hero.text.c_str());
      if (ctx->value_font)
        lv_obj_set_style_text_font(ctx->value_lbl, ctx->value_font, LV_PART_MAIN);
      lv_obj_set_style_text_color(ctx->value_lbl, lv_color_hex(hero_color), LV_PART_MAIN);
      lv_obj_clear_flag(ctx->value_lbl, LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_label_set_text(ctx->value_lbl, "--");
      lv_obj_set_style_text_color(ctx->value_lbl, lv_color_hex(theme_display_color(current_theme().text_primary)), LV_PART_MAIN);
    }
  }

  // Unit label — explicitly use label_font (text font) so "kWh"/"W" etc.
  // always render as letters, not as missing-glyph boxes from the icon font.
  if (ctx->unit_lbl) {
    if (ctx->label_font) lv_obj_set_style_text_font(ctx->unit_lbl, ctx->label_font, LV_PART_MAIN);
    lv_label_set_text(ctx->unit_lbl, hero.has ? hero.unit.c_str() : "");
    lv_obj_set_style_text_color(ctx->unit_lbl, lv_color_hex(theme_display_color(current_theme().text_primary)), LV_PART_MAIN);
    // Tuck the unit tight against the number (cancels the flex gap/font side
    // bearing) and re-center the value+unit pair now that its combined width
    // has changed, so longer readings like "13.1 kWh" stay clear of a 1x1
    // tile's right edge instead of overflowing past it.
    lv_obj_set_style_margin_left(ctx->unit_lbl, -4, LV_PART_MAIN);
    if (ctx->value_lbl) {
      lv_obj_t *sensor_container = lv_obj_get_parent(ctx->value_lbl);
      if (sensor_container) {
        lv_obj_update_layout(sensor_container);
        lv_obj_align(sensor_container, LV_ALIGN_TOP_MID, 0, 0);
      }
    }
  }

  // Bottom label: hero type name
  if (ctx->label_lbl) {
    lv_label_set_text(ctx->label_lbl,
      hero.has ? hero.label.c_str()
               : (ctx->mode == "today" ? "Solar Today" : "Solar"));
    lv_obj_set_style_text_color(ctx->label_lbl, lv_color_hex(theme_display_color(current_theme().text_primary)), LV_PART_MAIN);
  }

  // Solar glyph at bottom-right (always shown, accent colored).
  if (ctx->icon_lbl) {
    lv_label_set_text(ctx->icon_lbl, find_icon("Solar Power"));
    if (ctx->icon_font) lv_obj_set_style_text_font(ctx->icon_lbl, ctx->icon_font, LV_PART_MAIN);
    lv_obj_set_style_text_color(ctx->icon_lbl, lv_color_hex(ctx->accent_color), LV_PART_MAIN);
    lv_obj_align(ctx->icon_lbl, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
    // Rotate 180° around the glyph's own centre (pixel pivot, not lv_pct which
    // had rendering issues on this LVGL version).
    lv_coord_t half = ctx->icon_font ? (ctx->icon_font->line_height / 2) : 16;
    lv_obj_set_style_transform_angle(ctx->icon_lbl, 1800, LV_PART_MAIN);
    lv_obj_set_style_transform_pivot_x(ctx->icon_lbl, half, LV_PART_MAIN);
    lv_obj_set_style_transform_pivot_y(ctx->icon_lbl, half, LV_PART_MAIN);
    lv_obj_clear_flag(ctx->icon_lbl, LV_OBJ_FLAG_HIDDEN);
  }

  // Battery % corner (top-right)
  if (ctx->corner_lbl) {
    if (ctx->battery.available && !ctx->battery.value.empty()) {
      std::string batt_text = ctx->battery.value;
      if (!ctx->battery.unit.empty()) batt_text += ctx->battery.unit;
      lv_label_set_text(ctx->corner_lbl, batt_text.c_str());
      lv_obj_set_style_text_color(ctx->corner_lbl, lv_color_hex(theme_display_color(current_theme().text_primary)), LV_PART_MAIN);
      lv_obj_align(ctx->corner_lbl, LV_ALIGN_TOP_RIGHT, 0, 0);
      lv_obj_clear_flag(ctx->corner_lbl, LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_obj_add_flag(ctx->corner_lbl, LV_OBJ_FLAG_HIDDEN);
    }
  }
}

// ---------------------------------------------------------------------------
// Context creation and subscriptions
// ---------------------------------------------------------------------------

// subscribe_sensor_value() only updates LVGL labels directly and has no
// generic-callback overload.  For the solar card we use ha_subscribe_state()
// for the entity state and ha_subscribe_attribute() for unit_of_measurement,
// exactly as the todo card subscribes to state and friendly_name.

// Forward declaration — defined after solar_subscribe_field.
inline void solar_open_modal(SolarCardCtx *ctx);

// The Solar card whose breakdown modal is open, so live updates only refresh
// the modal for that card.
inline SolarCardCtx *&solar_modal_owner() {
  static SolarCardCtx *owner = nullptr;
  return owner;
}

inline void solar_subscribe_field(SolarField &field, SolarCardCtx *ctx) {
  if (field.entity_id.empty()) return;

  // Subscribe to unit_of_measurement FIRST so it arrives before the state
  // callback fires — minimising the window where the tile renders without a unit.
  ha_subscribe_attribute(
    field.entity_id,
    std::string("unit_of_measurement"),
    std::function<void(esphome::StringRef)>(
      [ctx, &field](esphome::StringRef unit) {
        field.unit = string_ref_limited(unit, SOLAR_FIELD_UNIT_MAX_LEN);
        solar_apply_card_face(ctx);
      }
    )
  );

  // Subscribe to state — by now the unit callback may have already fired.
  ha_subscribe_state(
    field.entity_id,
    std::function<void(esphome::StringRef)>(
      [ctx, &field](esphome::StringRef state) {
        bool unavailable = ha_state_unavailable_ref(state);
        field.available = !unavailable;
        field.value = unavailable ? "" : string_ref_limited(state, SOLAR_FIELD_VALUE_MAX_LEN);
        solar_apply_card_face(ctx);
        if (control_modal_active().kind == ControlModalKind::SOLAR && solar_modal_owner() == ctx)
          solar_open_modal(ctx);
      }
    )
  );
}

// ---------------------------------------------------------------------------
// Breakdown-list modal
// ---------------------------------------------------------------------------

inline SolarModalView &solar_legacy_modal_view() {
  static SolarModalView view;
  return view;
}

inline void solar_open_modal(SolarCardCtx *ctx) {
  if (!solar_ctx_valid(ctx)) return;
  solar_modal_owner() = ctx;

  // Any existing SOLAR overlay is torn down by control_modal_open_shell()
  // inside solar_modal_open_view(), which calls control_modal_close_active()
  // before building the new shell. Do NOT delete it manually here: this
  // function re-opens the modal on every entity state update (live refresh),
  // and a manual delete that clears the active bookkeeping would defeat that
  // teardown and leave the previous overlay stacked underneath the new one
  // (back arrow then only peels one layer per tap and appears to stop working).
  SolarModalStyle style;
  style.label_font = ctx->label_font;
  style.value_font = ctx->value_font;
  style.icon_font = ctx->icon_font;
  style.width_compensation_percent = ctx->width_compensation_percent;
  espcontrol::solar::Fields fields;
  solar_fields(ctx, fields);
  bool configured[espcontrol::solar::FIELD_COUNT];
  for (size_t i = 0; i < espcontrol::solar::FIELD_COUNT; ++i) configured[i] = fields[i].configured;
  SolarModalView &view = solar_legacy_modal_view();
  const bool opened = solar_modal_open_view(
    view, style, ctx->btn, espcontrol::solar::modal_title(solar_mode(ctx)), configured,
    []() {          // close_callback: delete the active overlay
      ControlModalActive &a = control_modal_active();
      if (a.overlay) {
        lv_obj_t *o = a.overlay;
        a.overlay = nullptr;
        lv_obj_del(o);
      }
      control_modal_reset_active();
      solar_legacy_modal_view() = SolarModalView();
    });
  if (!opened) return;
  solar_modal_render(view, fields, solar_mode(ctx), ctx->invert_production);
}

inline void solar_initial_render_timer_cb(lv_timer_t *t) {
  SolarCardCtx *ctx = static_cast<SolarCardCtx *>(lv_timer_get_user_data(t));
  if (solar_ctx_valid(ctx)) solar_apply_card_face(ctx);
  lv_timer_del(t);
}

inline SolarCardCtx *create_solar_card_context(
    BtnSlot &s,
    const ParsedCfg &p,
    uint32_t accent_color,
    uint32_t off_color,
    const lv_font_t *value_font,
    const lv_font_t *label_font,
    const lv_font_t *icon_font,
    int width_compensation_percent,
    const lv_font_t *small_font = nullptr) {

  namespace solar = espcontrol::solar;
  SolarCardCtx *ctx = new SolarCardCtx();
  const solar::Mode mode = solar::mode(p.options);
  ctx->mode = mode == solar::Mode::TODAY ? "today" : mode == solar::Mode::FLOW ? "flow" : "live";
  ctx->invert_production = solar::invert_production(p.options);
  ctx->max_power_kw = solar::max_power_kw(p.options);
  ctx->accent_color = accent_color;
  ctx->off_color = off_color;
  ctx->small_font = small_font ? small_font : label_font;
  ctx->btn = s.btn;
  ctx->value_lbl = s.sensor_lbl;
  ctx->unit_lbl = s.unit_lbl;
  ctx->label_lbl = s.text_lbl;
  ctx->icon_lbl = s.icon_lbl;
  ctx->value_font = value_font;
  ctx->label_font = label_font;
  ctx->icon_font = icon_font;
  ctx->width_compensation_percent = width_compensation_percent;
  lv_obj_set_user_data(s.btn, ctx);

  // Create corner label for battery %
  ctx->corner_lbl = lv_label_create(s.btn);
  if (label_font) lv_obj_set_style_text_font(ctx->corner_lbl, label_font, LV_PART_MAIN);
  lv_label_set_text(ctx->corner_lbl, "");
  lv_obj_add_flag(ctx->corner_lbl, LV_OBJ_FLAG_HIDDEN);

  // Entity IDs may be stored without the "sensor." prefix to save config
  // space; the shared parser restores it (same rule as dependency reservation).
  SolarField *fields[solar::FIELD_COUNT] = {&ctx->production, &ctx->consumption, &ctx->net,
                                            &ctx->battery, &ctx->from_grid, &ctx->to_grid};
  for (size_t i = 0; i < solar::FIELD_COUNT; ++i)
    fields[i]->entity_id = solar::expand_entity(solar::field_option(p.options, static_cast<solar::Field>(i)));

  // Subscribe to each configured field
  solar_subscribe_field(ctx->production,  ctx);
  solar_subscribe_field(ctx->consumption, ctx);
  solar_subscribe_field(ctx->net,         ctx);
  solar_subscribe_field(ctx->battery,     ctx);
  solar_subscribe_field(ctx->from_grid,   ctx);
  solar_subscribe_field(ctx->to_grid,     ctx);

  solar_apply_card_face(ctx);

  // One-shot timer: re-render ~300ms after setup to catch any unit attributes
  // that arrive after the initial state (attribute subscriptions can lag).
  lv_timer_create(solar_initial_render_timer_cb, 300, ctx);

  // Tap handler: open the breakdown-list modal
  // Tap handler: open the breakdown-list modal (not for flow mode)
  lv_obj_add_event_cb(s.btn, [](lv_event_t *e) {
    SolarCardCtx *ctx = static_cast<SolarCardCtx *>(lv_event_get_user_data(e));
    solar_open_modal(ctx);
  }, LV_EVENT_CLICKED, ctx);

  return ctx;
}

// Flow renderer implementation (includes this file via pragma once, no circularity)
#include "button_grid_solar_flow.h"

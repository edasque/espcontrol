// =============================================================================
// SOLAR FLOW CARD — LVGL rendering for mode=flow
// =============================================================================
// Energy-flow diagram: lv_arc ring nodes (Solar, Home, Battery, Grid) whose
// arc fill shows power as % of solar production. Connected by thin lines.
// Called from solar_apply_card_face when ctx->mode == "flow". Geometry,
// colours, node texts and arc percentages come from solar_logic.h, which
// the native renderer draws from as well.
// =============================================================================
#pragma once

#include "button_grid_solar.h"

// ── Widget containers ─────────────────────────────────────────────────────────

struct SolarFlowNode {
  lv_obj_t *arc      = nullptr;  // lv_arc ring (270° sweep, fill = % of solar)
  lv_obj_t *val_lbl  = nullptr;  // primary value text (inside arc)
  lv_obj_t *sub_lbl  = nullptr;  // secondary value (grid: export/import lines)
  lv_obj_t *name_lbl = nullptr;  // node name below arc ("Solar", "Home", etc.)
};

struct SolarFlowWidgets {
  SolarFlowNode solar_node;
  SolarFlowNode home_node;
  SolarFlowNode battery_node;
  SolarFlowNode grid_node;

  lv_obj_t *line_top  = nullptr;  // solar → center
  lv_obj_t *line_bot  = nullptr;  // center → battery (hidden when no battery)
  lv_obj_t *line_left = nullptr;  // grid → center   (hidden when no grid)
  lv_obj_t *line_right= nullptr;  // center → home
  lv_obj_t *center    = nullptr;  // small center junction dot

  bool layout_2x2  = false;
  bool had_battery = false;  // tracks whether battery layout was used on last init
  bool initialized = false;
};

// ── Color constants ───────────────────────────────────────────────────────────

static constexpr uint32_t FLOW_COLOR_SOLAR   = espcontrol::solar::FLOW_COLOR_SOLAR;
static constexpr uint32_t FLOW_COLOR_HOME    = espcontrol::solar::FLOW_COLOR_HOME;
static constexpr uint32_t FLOW_COLOR_BATTERY = espcontrol::solar::FLOW_COLOR_BATTERY;
// Grid color comes from ctx->accent_color (primary)
static constexpr uint32_t FLOW_COLOR_EXPORT  = espcontrol::solar::FLOW_COLOR_EXPORT;
static constexpr uint32_t FLOW_COLOR_IMPORT  = espcontrol::solar::FLOW_COLOR_IMPORT;

// Darken a color by mixing with black (factor 0-100, 100 = full black)
static inline uint32_t flow_darken(uint32_t c, int factor) {
  return espcontrol::solar::darken(c, factor);
}

// ── Create a single arc node ──────────────────────────────────────────────────

inline SolarFlowNode solar_flow_make_node(lv_obj_t *parent,
                                          int x, int y, int size,
                                          uint32_t color,
                                          const lv_font_t *font,
                                          const char *name,
                                          int label_side = 0) {  // 0=below 1=right -1=left
  SolarFlowNode n;

  // ── lv_arc ring (270° sweep, 135° start, 45° end) ──
  n.arc = lv_arc_create(parent);
  lv_obj_set_size(n.arc, size, size);
  lv_obj_set_pos(n.arc, x - size / 2, y - size / 2);
  lv_arc_set_bg_angles(n.arc, 135, 45);   // same sweep as climate card
  lv_arc_set_range(n.arc, 0, 100);
  lv_arc_set_value(n.arc, 0);
  lv_obj_clear_flag(n.arc, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_clear_flag(n.arc, LV_OBJ_FLAG_SCROLLABLE);

  // Arc background (track) — darker tint of the highlighted color
  lv_obj_set_style_bg_opa(n.arc, LV_OPA_TRANSP, LV_PART_MAIN);
  lv_obj_set_style_border_width(n.arc, 0, LV_PART_MAIN);
  lv_obj_set_style_arc_color(n.arc, lv_color_hex(flow_darken(color, 55)), LV_PART_MAIN);
  lv_obj_set_style_arc_width(n.arc, 7, LV_PART_MAIN);  // 30% thicker than base 5
  lv_obj_set_style_arc_rounded(n.arc, true, LV_PART_MAIN);

  // Arc indicator (filled portion) — unrounded so fill length stays exactly
  // proportional to the value; a rounded cap would add a fixed-width bump
  // that visually inflates small percentages (e.g. 20% reading as ~a third).
  lv_obj_set_style_arc_color(n.arc, lv_color_hex(color), LV_PART_INDICATOR);
  lv_obj_set_style_arc_width(n.arc, 7, LV_PART_INDICATOR);
  lv_obj_set_style_arc_rounded(n.arc, false, LV_PART_INDICATOR);

  // Remove knob completely
  lv_obj_set_style_bg_opa(n.arc, LV_OPA_TRANSP, LV_PART_KNOB);
  lv_obj_set_style_border_width(n.arc, 0, LV_PART_KNOB);
  lv_obj_set_style_shadow_width(n.arc, 0, LV_PART_KNOB);
  lv_obj_set_style_pad_all(n.arc, 0, LV_PART_KNOB);

  // ── Value label (centered inside arc) ──
  n.val_lbl = lv_label_create(n.arc);
  lv_obj_set_style_text_color(n.val_lbl, lv_color_hex(color), LV_PART_MAIN);
  if (font) lv_obj_set_style_text_font(n.val_lbl, font, LV_PART_MAIN);
  lv_label_set_text(n.val_lbl, "--");
  lv_obj_align(n.val_lbl, LV_ALIGN_CENTER, 0, -4);

  // ── Unit / secondary label ──
  n.sub_lbl = lv_label_create(n.arc);
  lv_obj_set_style_text_color(n.sub_lbl, lv_color_hex(0x888888), LV_PART_MAIN);
  if (font) lv_obj_set_style_text_font(n.sub_lbl, font, LV_PART_MAIN);
  lv_label_set_text(n.sub_lbl, "");
  lv_obj_align(n.sub_lbl, LV_ALIGN_CENTER, 0, 10);
  lv_obj_add_flag(n.sub_lbl, LV_OBJ_FLAG_HIDDEN);

  // ── Name label — below arc normally, right of arc for solar ──
  if (name) {
    n.name_lbl = lv_label_create(parent);
    lv_obj_set_style_text_color(n.name_lbl, lv_color_hex(theme_display_color(current_theme().text_primary)), LV_PART_MAIN);
    if (font) lv_obj_set_style_text_font(n.name_lbl, font, LV_PART_MAIN);
    lv_label_set_text(n.name_lbl, name);
    if (label_side == 1)
      lv_obj_align_to(n.name_lbl, n.arc, LV_ALIGN_OUT_RIGHT_MID, 4, 0);
    else if (label_side == -1)
      lv_obj_align_to(n.name_lbl, n.arc, LV_ALIGN_OUT_LEFT_MID, -4, 0);
    else if (label_side == 2)
      lv_obj_align_to(n.name_lbl, n.arc, LV_ALIGN_OUT_TOP_MID, 0, -7);
    else
      lv_obj_align_to(n.name_lbl, n.arc, LV_ALIGN_OUT_BOTTOM_MID, 0, 2);
  }

  return n;
}

// ── Create a connecting line ──────────────────────────────────────────────────

inline lv_obj_t *solar_flow_make_line(lv_obj_t *parent,
                                      lv_coord_t x1, lv_coord_t y1,
                                      lv_coord_t x2, lv_coord_t y2,
                                      uint32_t color) {
  lv_obj_t *line = lv_obj_create(parent);
  bool vertical = (x1 == x2);
  lv_coord_t lw = 6;  // 3× original 2px
  if (vertical) {
    lv_obj_set_pos(line, x1 - lw / 2, y1);
    lv_obj_set_size(line, lw, y2 - y1);
  } else {
    lv_obj_set_pos(line, x1, y1 - lw / 2);
    lv_obj_set_size(line, x2 - x1, lw);
  }
  lv_obj_set_style_bg_color(line, lv_color_hex(color), LV_PART_MAIN);
  lv_obj_set_style_bg_opa(line, LV_OPA_50, LV_PART_MAIN);
  lv_obj_set_style_border_width(line, 0, LV_PART_MAIN);
  lv_obj_set_style_radius(line, 1, LV_PART_MAIN);
  lv_obj_set_style_pad_all(line, 0, LV_PART_MAIN);
  lv_obj_clear_flag(line, LV_OBJ_FLAG_SCROLLABLE);
  return line;
}

// ── Center dot ────────────────────────────────────────────────────────────────

static constexpr int FLOW_CENTER_R = espcontrol::solar::FLOW_CENTER_R;  // center dot radius

inline lv_obj_t *solar_flow_make_dot(lv_obj_t *parent, int x, int y, uint32_t color) {
  int sz = FLOW_CENTER_R * 2;
  lv_obj_t *dot = lv_obj_create(parent);
  lv_obj_set_size(dot, sz, sz);
  lv_obj_set_pos(dot, x - FLOW_CENTER_R, y - FLOW_CENTER_R);
  lv_obj_set_style_radius(dot, LV_PCT(50), LV_PART_MAIN);
  lv_obj_set_style_bg_color(dot, lv_color_hex(color), LV_PART_MAIN);
  lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_set_style_border_width(dot, 0, LV_PART_MAIN);
  lv_obj_clear_flag(dot, LV_OBJ_FLAG_SCROLLABLE);
  return dot;
}

// ── Layout initialization ─────────────────────────────────────────────────────

inline void solar_flow_init_widgets(SolarCardCtx *ctx, bool layout_2x2,
                                    const lv_font_t *font) {
  (void)font;
  lv_obj_t   *btn = ctx->btn;
  lv_coord_t  W   = lv_obj_get_width(btn);
  lv_coord_t  H   = lv_obj_get_height(btn);
  SolarFlowWidgets *fw = ctx->flow_widgets;

  bool has_battery = !ctx->battery.entity_id.empty();
  const auto l = espcontrol::solar::flow_layout(W, H, layout_2x2, has_battery);
  const int node_sz = l.node_size;
  const lv_font_t *sf = ctx->small_font;
  uint32_t grid_color = ctx->accent_color;

  auto line = [&](const espcontrol::solar::FlowLine &g, uint32_t color) -> lv_obj_t * {
    if (!g.used) return nullptr;
    lv_obj_t *o = lv_obj_create(btn);
    lv_obj_set_pos(o, g.x, g.y);
    lv_obj_set_size(o, g.w, g.h);
    lv_obj_set_style_bg_color(o, lv_color_hex(color), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(o, LV_OPA_50, LV_PART_MAIN);
    lv_obj_set_style_border_width(o, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(o, 1, LV_PART_MAIN);
    lv_obj_set_style_pad_all(o, 0, LV_PART_MAIN);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
  };

  // Lines first (behind nodes). Solar & Battery labels above (2); others below (0).
  if (!l.two_by_two) {
    // ── 1×1 or 2-node: simple vertical ──
    fw->line_top = line(l.line_top, FLOW_COLOR_SOLAR);
    fw->solar_node = solar_flow_make_node(btn, l.solar.x, l.solar.y, node_sz, FLOW_COLOR_SOLAR, sf, "Solar", 2);
    fw->home_node  = solar_flow_make_node(btn, l.home.x,  l.home.y,  node_sz, FLOW_COLOR_HOME,  sf, "Home");
  } else {
    //  Battery:  [Solar TL]      [Battery TR]     No battery:     [Solar]
    //                |                |                              |
    //            [Grid L] ——[·]—— [Home R]             [Grid] ——[·]—— [Home]
    fw->line_top   = line(l.line_top, FLOW_COLOR_SOLAR);
    if (l.battery) fw->line_bot = line(l.line_bot, FLOW_COLOR_BATTERY);
    fw->line_left  = line(l.line_left, grid_color);
    fw->line_right = line(l.line_right, FLOW_COLOR_SOLAR);
    fw->center     = solar_flow_make_dot(btn, l.center.x, l.center.y, espcontrol::solar::FLOW_COLOR_JUNCTION);
    fw->solar_node = solar_flow_make_node(btn, l.solar.x, l.solar.y, node_sz, FLOW_COLOR_SOLAR, sf, "Solar", 2);
    fw->home_node  = solar_flow_make_node(btn, l.home.x,  l.home.y,  node_sz, FLOW_COLOR_HOME,  sf, "Home");
    if (l.battery)
      fw->battery_node = solar_flow_make_node(btn, l.battery_node.x, l.battery_node.y, node_sz,
                                              FLOW_COLOR_BATTERY, sf, "Battery", 2);
    fw->grid_node  = solar_flow_make_node(btn, l.grid_node.x, l.grid_node.y, node_sz, grid_color, sf, "Grid");
    lv_obj_move_foreground(fw->center);
  }

  fw->layout_2x2  = layout_2x2;
  fw->had_battery = has_battery;
  fw->initialized = true;
}

// ── Format a value for node display ──────────────────────────────────────────

inline espcontrol::solar::FieldValue solar_flow_field(const SolarField &f) {
  espcontrol::solar::FieldValue v;
  v.configured = !f.entity_id.empty();
  v.available = f.available;
  v.value = f.value;
  v.unit = f.unit;
  return v;
}

inline std::string solar_flow_fmt(const SolarField &f, bool invert) {
  char text[espcontrol::solar::FLOW_TEXT_MAX + 1];
  espcontrol::solar::flow_text(solar_flow_field(f), invert, text, sizeof(text));
  return text;
}

// Parse a SolarField to kW (returns 0 if unavailable/non-numeric)
inline double solar_flow_to_kw(const SolarField &f, bool invert = false) {
  return espcontrol::solar::to_kw(solar_flow_field(f), invert);
}

// ── Update a node's value label and arc fill ──────────────────────────────────

inline void solar_flow_update_node(SolarFlowNode &n, const std::string &val,
                                   int arc_pct) {
  if (!n.arc) return;
  lv_arc_set_value(n.arc, arc_pct < 0 ? 0 : (arc_pct > 100 ? 100 : arc_pct));
  if (n.val_lbl) {
    lv_label_set_text(n.val_lbl, val.c_str());
    lv_obj_align(n.val_lbl, LV_ALIGN_CENTER, 0, n.sub_lbl ? -1 : 3);
  }
}

// ── Main flow card face update ────────────────────────────────────────────────

inline void solar_flow_apply_card_face(SolarCardCtx *ctx) {
  if (!ctx || !ctx->btn) return;

  // Hide standard hero widgets
  if (ctx->value_lbl)  lv_obj_add_flag(ctx->value_lbl,  LV_OBJ_FLAG_HIDDEN);
  if (ctx->unit_lbl)   lv_obj_add_flag(ctx->unit_lbl,   LV_OBJ_FLAG_HIDDEN);
  if (ctx->label_lbl)  lv_obj_add_flag(ctx->label_lbl,  LV_OBJ_FLAG_HIDDEN);
  if (ctx->icon_lbl)   lv_obj_add_flag(ctx->icon_lbl,   LV_OBJ_FLAG_HIDDEN);
  if (ctx->corner_lbl) lv_obj_add_flag(ctx->corner_lbl, LV_OBJ_FLAG_HIDDEN);

  lv_coord_t W = lv_obj_get_width(ctx->btn);
  lv_coord_t H = lv_obj_get_height(ctx->btn);
  if (W < 20 || H < 20) return;

  bool layout_2x2 = (W >= 180 && H >= 180);
  bool has_battery = !ctx->battery.entity_id.empty();
  bool has_grid    = !ctx->from_grid.entity_id.empty() || !ctx->to_grid.entity_id.empty();
  bool want_2x2    = layout_2x2 && (has_battery || has_grid);

  if (!ctx->flow_widgets) ctx->flow_widgets = new SolarFlowWidgets();
  SolarFlowWidgets *fw = ctx->flow_widgets;

  if (!fw->initialized || fw->layout_2x2 != want_2x2 || fw->had_battery != has_battery) {
    // Delete only tracked flow widgets (never iterate btn children)
    auto del_if = [](lv_obj_t *&o) { if (o) { lv_obj_del(o); o = nullptr; } };
    auto del_node = [&](SolarFlowNode &n) {
      del_if(n.arc); n.val_lbl = nullptr; n.sub_lbl = nullptr;
      del_if(n.name_lbl);
    };
    del_node(fw->solar_node);   del_node(fw->home_node);
    del_node(fw->battery_node); del_node(fw->grid_node);
    del_if(fw->line_top);  del_if(fw->line_bot);
    del_if(fw->line_left); del_if(fw->line_right);
    del_if(fw->center);
    *fw = SolarFlowWidgets{};
    solar_flow_init_widgets(ctx, want_2x2, ctx->label_font);
  }

  // Background: solid off_color
  lv_style_selector_t sel = static_cast<lv_style_selector_t>(LV_PART_MAIN) | LV_STATE_DEFAULT;
  lv_obj_set_style_bg_color(ctx->btn, lv_color_hex(ctx->off_color), sel);
  lv_obj_set_style_bg_grad_dir(ctx->btn, LV_GRAD_DIR_NONE, sel);

  espcontrol::solar::Fields fields;
  solar_fields(ctx, fields);
  const auto face = espcontrol::solar::compute_flow(fields, ctx->invert_production, ctx->max_power_kw);

  // ── Solar node ── % of rated max output when configured, else a full ring.
  solar_flow_update_node(fw->solar_node, face.solar.text, face.solar.percent);
  // ── Home node ── share of the home's need met by production.
  solar_flow_update_node(fw->home_node, face.home.text, face.home.percent);

  if (fw->layout_2x2) {
    auto show = [](lv_obj_t *o, bool v) {
      if (!o) return;
      if (v) lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
      else   lv_obj_add_flag(o,   LV_OBJ_FLAG_HIDDEN);
    };

    // ── Battery node ──
    if (has_battery && fw->battery_node.arc)
      solar_flow_update_node(fw->battery_node, face.battery.text, face.battery.percent);
    show(fw->battery_node.arc,      has_battery);
    show(fw->battery_node.name_lbl, has_battery);
    show(fw->line_bot, has_battery);

    // ── Grid node ── green export or red import magnitude, nothing when idle.
    if (has_grid && fw->grid_node.arc) {
      lv_arc_set_value(fw->grid_node.arc, face.grid.percent);
      if (fw->grid_node.val_lbl) {
        lv_label_set_text(fw->grid_node.val_lbl, face.grid.text);
        lv_obj_set_style_text_color(fw->grid_node.val_lbl,
          lv_color_hex(face.grid_text_color), LV_PART_MAIN);
        lv_obj_align(fw->grid_node.val_lbl, LV_ALIGN_CENTER, 0, 0);
      }
      if (fw->grid_node.name_lbl) {
        // Re-center: the label's width changes with the text ("Grid" vs.
        // "To Grid"/"From Grid"), and align_to only positions once at
        // creation — without this it drifts right as the text grows.
        lv_label_set_text(fw->grid_node.name_lbl, face.grid_label);
        lv_obj_align_to(fw->grid_node.name_lbl, fw->grid_node.arc,
          LV_ALIGN_OUT_BOTTOM_MID, 0, 2);
      }
      if (fw->grid_node.sub_lbl) {
        lv_obj_add_flag(fw->grid_node.sub_lbl, LV_OBJ_FLAG_HIDDEN);
      }
    }
    show(fw->grid_node.arc,      has_grid);
    show(fw->grid_node.name_lbl, has_grid);
    show(fw->line_left, has_grid);
  }
}

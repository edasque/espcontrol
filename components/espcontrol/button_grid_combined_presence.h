#pragma once

// Legacy-renderer Combined Presence card (used by boards still on the legacy
// grid, e.g. the CrowPanel). Deliberately simple: the value line shows the
// badges of the people at home and the label shows the configured label or
// the automatic summary. There is no badge drawing and no panel; the native
// renderer (page_combined_presence_draw.h / page_combined_presence_modal.h)
// provides those.
//
// Callbacks are guarded by the subscription generation and the button's user
// data, so a grid rebuild never lets a stale callback touch a reused button.

#include <string>

#include "combined_presence_logic.h"

constexpr uint32_t COMBINED_PRESENCE_CTX_MAGIC = 0x50525343;  // "PRSC"

struct CombinedPresenceCardCtx {
  uint32_t magic = COMBINED_PRESENCE_CTX_MAGIC;
  uint32_t generation = 0;
  lv_obj_t *btn = nullptr;
  lv_obj_t *value_lbl = nullptr;
  lv_obj_t *label_lbl = nullptr;
  std::string label;
  size_t count = 0;
  std::string entities[espcontrol::combined_presence::MAX_PEOPLE];
  char badges[espcontrol::combined_presence::MAX_PEOPLE][espcontrol::combined_presence::BADGE_TEXT_MAX] = {};
  espcontrol::combined_presence::Presence people[espcontrol::combined_presence::MAX_PEOPLE] = {
      espcontrol::combined_presence::Presence::UNAVAILABLE, espcontrol::combined_presence::Presence::UNAVAILABLE,
      espcontrol::combined_presence::Presence::UNAVAILABLE, espcontrol::combined_presence::Presence::UNAVAILABLE};
};

inline bool combined_presence_ctx_current(const CombinedPresenceCardCtx *ctx) {
  return ctx && ctx->magic == COMBINED_PRESENCE_CTX_MAGIC && ctx->generation == ha_subscription_generation() &&
         ctx->btn != nullptr && lv_obj_get_user_data(ctx->btn) == ctx;
}

inline void combined_presence_apply_face(CombinedPresenceCardCtx *ctx) {
  namespace cp = espcontrol::combined_presence;
  if (!combined_presence_ctx_current(ctx)) return;
  std::string home;
  for (size_t i = 0; i < ctx->count; ++i) {
    if (ctx->people[i] != cp::Presence::HOME) continue;
    if (!home.empty()) home += ' ';
    home += ctx->badges[i];
  }
  if (ctx->value_lbl) lv_label_set_text(ctx->value_lbl, home.empty() ? "--" : home.c_str());
  if (ctx->label_lbl) {
    if (!ctx->label.empty()) {
      lv_label_set_text(ctx->label_lbl, ctx->label.c_str());
    } else {
      char summary[64];
      cp::summary_text(cp::summarize(ctx->people, ctx->count), summary, sizeof(summary),
                       [](const char *key) { return espcontrol_i18n(key); });
      lv_label_set_text(ctx->label_lbl, summary);
    }
  }
}

// Initial face before any state arrives.
inline void setup_combined_presence_card(BtnSlot &s, const ParsedCfg &p, uint32_t off_color) {
  lv_obj_set_style_bg_color(s.btn, lv_color_hex(off_color),
                            static_cast<lv_style_selector_t>(LV_PART_MAIN) |
                                static_cast<lv_style_selector_t>(LV_STATE_DEFAULT));
  lv_label_set_text(s.sensor_lbl, "--");
  lv_label_set_text(s.unit_lbl, "");
  lv_label_set_text(s.text_lbl, p.label.empty() ? "--" : p.label.c_str());
  lv_obj_add_flag(s.icon_lbl, LV_OBJ_FLAG_HIDDEN);
  lv_obj_clear_flag(s.sensor_container, LV_OBJ_FLAG_HIDDEN);
}

inline CombinedPresenceCardCtx *create_combined_presence_card_context(BtnSlot &s, const ParsedCfg &p,
                                                                      const lv_font_t *value_font) {
  namespace cp = espcontrol::combined_presence;
  auto *ctx = new CombinedPresenceCardCtx();
  ctx->generation = ha_subscription_generation();
  ctx->btn = s.btn;
  ctx->value_lbl = s.sensor_lbl;
  ctx->label_lbl = s.text_lbl;
  ctx->label = p.label;
  // The sensor font only carries digits; badges need the text font.
  if (value_font && s.sensor_lbl) lv_obj_set_style_text_font(s.sensor_lbl, value_font, LV_PART_MAIN);
  const std::string names = cfg_option_value(p.options, "names");
  cp::for_each_entity(p.entity, [&](std::string_view entity) {
    const size_t i = ctx->count++;
    ctx->entities[i] = std::string(entity);
    cp::badge_text(cp::name_at(names, i), entity, ctx->badges[i], sizeof(ctx->badges[i]));
  });
  lv_obj_set_user_data(s.btn, ctx);
  for (size_t i = 0; i < ctx->count; ++i) {
    ha_subscribe_state(ctx->entities[i], std::function<void(esphome::StringRef)>([ctx, i](esphome::StringRef state) {
                         if (!combined_presence_ctx_current(ctx)) return;
                         ctx->people[i] = cp::presence_from_state(std::string_view(state.c_str(), state.size()));
                         combined_presence_apply_face(ctx);
                       }));
  }
  combined_presence_apply_face(ctx);
  return ctx;
}

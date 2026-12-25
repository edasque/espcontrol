#pragma once

#include "lvgl_object_flags.h"

// Include after the shared Solar panel (solar_modal_ui.h, pulled in by
// button_grid_solar.h) and the control-modal shell/HA heap helpers.
// The native breakdown panel for a Solar card: hero and one row per
// configured sensor, read from the card's declared state and unit edges in
// the entity graph. It never subscribes or sends requests itself, and live
// refreshes rewrite texts in place instead of rebuilding the panel.
#include <cassert>
#include <new>
#include <string>

#include "page_basic_card.h"
#include "page_lvgl_dispatch.h"
#include "page_modal_gestures.h"
#include "solar_logic.h"

namespace espcontrol::pages {
struct PageSolarModalStyle {
  const lv_font_t *label_font{nullptr}, *value_font{nullptr}, *icon_font{nullptr};
  int width_compensation_percent{100}, radius{12};
  void* owner{nullptr};
  // Resolve by the opening's original configuration/card identity, including
  // hidden-page fonts; never infer the source from the current visible grid.
  bool (*resolve)(void*, PageModalToken, const ParsedCfg&, PageSolarModalStyle&){nullptr};
};
class PageSolarModalPort final : public PageModalPort {
 public:
  using OriginValid = bool (*)(void*, PageBindingToken);
  static constexpr size_t GESTURE_CAPACITY = 16;
  PageSolarModalPort(PageArenaAllocator& allocator, PageEntityStateRuntime& graph, PageSolarModalStyle style,
                     void* owner, OriginValid valid)
      : allocator_(allocator), graph_(graph), style_(style), owner_(owner), valid_(valid) {}
  ~PageSolarModalPort() override {
    assert(!record_);
    if (installed_ == this) installed_ = nullptr;
  }
  PageSolarModalPort(const PageSolarModalPort&) = delete;
  PageSolarModalPort& operator=(const PageSolarModalPort&) = delete;
  bool install(PageModalRuntime& runtime) {
    if (!lv_is_initialized() || record_ || (installed_ && installed_ != this)) return false;
    runtime_ = &runtime;
    installed_ = this;
    return true;
  }
  bool valid_origin(PageBindingToken token) const override {
    return valid_ && valid_(owner_, token);
  }
  ControlModalKind kind(const PageStore& store, ConfigurationHandle handle) const override {
    if (!runtime_ || installed_ != this || !style_.resolve) return ControlModalKind::NONE;
    const auto* card = store.card(handle);
    return card && store.field(*card, CardField::TYPE) == "solar" ? ControlModalKind::SOLAR
                                                                  : ControlModalKind::NONE;
  }
  bool ready() const override {
    return lv_is_initialized() && !page_lvgl_dispatching() && !ha_read_coordinator().dispatching();
  }
  // A read-only view of the cache: while Home Assistant is away the rows
  // show "--", like the card face, instead of refusing to open.
  bool connected() const override {
    return true;
  }
  uint32_t connection_generation() const override {
    return 0;
  }
  void* create(const PageStore& store, ConfigurationHandle handle, PageModalToken token) override {
    if (record_ || kind(store, handle) != ControlModalKind::SOLAR || !ha_internal_heap_available("solar panel"))
      return nullptr;
    const auto* card = store.card(handle);
    ParsedCfg config;
    config.entity = std::string(store.field(*card, CardField::ENTITY));
    config.label = std::string(store.field(*card, CardField::LABEL));
    config.type = std::string(store.field(*card, CardField::TYPE));
    config.options = std::string(store.field(*card, CardField::OPTIONS));
    auto style = style_;
    if (!style_.resolve(style_.owner, token, config, style) || !style.label_font || !style.icon_font)
      return nullptr;
    auto* memory = allocator_.allocate(sizeof(Record));
    if (!memory) return nullptr;
    auto* record = new (memory) Record(*this, token, handle);
    if (!record->gestures.available()) {
      release(record);
      return nullptr;
    }
    record->modal.label_font = style.label_font;
    record->modal.value_font = style.value_font ? style.value_font : style.label_font;
    record->modal.icon_font = style.icon_font;
    record->modal.width_compensation_percent = style.width_compensation_percent;
    record->radius = style.radius;
    record->mode = solar::mode(config.options);
    record->invert = solar::invert_production(config.options);
    for (size_t i = 0; i < solar::FIELD_COUNT; ++i)
      record->configured[i] = solar::field_configured(config.options, static_cast<solar::Field>(i));
    record->options = std::move(config.options);
    record->title = solar::modal_title(record->mode);
    record_ = record;
    return record;
  }
  bool initialize(void* pointer, PageModalToken token) override {
    auto& r = *static_cast<Record*>(pointer);
    if (r.retired || control_modal_active().kind != ControlModalKind::NONE) return false;
    // The corner radius comes from the profile, not from a reusable grid card.
    r.owner = lv_obj_create(lv_layer_top());
    if (!r.owner) return false;
    espcontrol::lvgl_flags::set<LV_OBJ_FLAG_HIDDEN>(r.owner, true);
    lv_obj_set_size(r.owner, 1, 1);
    lv_obj_set_style_radius(r.owner, r.radius, LV_PART_MAIN);
    if (!solar_modal_open_view(r.view, r.modal, r.owner, r.title, r.configured, close)) return false;
    set_clock_bar_modal_label(r.title);
    if (!r.gestures.attach(r.view.overlay) || r.retired || !runtime_->valid(token)) return false;
    render(r);
    return visible(pointer);
  }
  bool visible(void* pointer) const override {
    const auto& r = *static_cast<Record*>(pointer);
    return !r.retired && r.view.overlay && control_modal_active().overlay == r.view.overlay;
  }
  // Rewrite the hero and rows in the safe modal loop when the entity graph
  // or the theme changed.
  void update(void* pointer, PageModalToken token) override {
    auto& r = *static_cast<Record*>(pointer);
    if (r.retired || !runtime_->valid(token)) return;
    if (r.seen == graph_.revision() && r.palette == &current_theme()) return;
    render(r);
  }
  ControlModalDismissPolicy dismiss_policy(void*) const override {
    return ControlModalDismissPolicy::DISMISS;
  }
  void retire(void* pointer, PageModalClose) override {
    auto& r = *static_cast<Record*>(pointer);
    r.retired = true;
    r.gestures.invalidate();
    if (r.view.overlay && ready()) espcontrol::lvgl_flags::set<LV_OBJ_FLAG_HIDDEN>(r.view.overlay, true);
    if (r.view.overlay && control_modal_active().overlay == r.view.overlay) control_modal_service().reset_active();
  }
  void destroy(void* pointer) override {
    auto* r = static_cast<Record*>(pointer);
    assert(r == record_ && r->retired);
    if (r->view.overlay) lv_obj_delete(r->view.overlay);
    r->view = {};
    if (r->owner) lv_obj_delete(r->owner);
    assert(r->gestures.live() == 0);
    if (control_modal_active().kind == ControlModalKind::NONE) set_clock_bar_modal_label("");
    record_ = nullptr;
    release(r);
  }
  // Test/diagnostic view of the open panel's widgets.
  const SolarModalView* view() const {
    return record_ && !record_->retired ? &record_->view : nullptr;
  }

 private:
  struct Record {
    Record(PageSolarModalPort& port, PageModalToken token, ConfigurationHandle handle)
        : token(token), handle(handle), gestures(port.allocator_, GESTURE_CAPACITY, token, &port, gesture_valid) {}
    PageModalToken token;
    ConfigurationHandle handle;
    PageModalGestures gestures;
    SolarModalStyle modal;
    SolarModalView view;
    std::string options, title;
    bool configured[solar::FIELD_COUNT]{};
    solar::Mode mode{solar::Mode::LIVE};
    bool invert{false};
    lv_obj_t* owner{nullptr};
    uint64_t seen{UINT64_MAX};
    const void* palette{nullptr};
    int radius{12};
    bool retired{false};
  };
  void release(Record* record) {
    record->~Record();
    allocator_.release(record, sizeof(Record));
  }
  void render(Record& r) {
    r.seen = graph_.revision();
    r.palette = &current_theme();
    solar::Fields fields;
    read_solar_fields(r.handle, r.options, graph_, fields);
    solar_modal_render(r.view, fields, r.mode, r.invert);
  }
  static bool gesture_valid(void* owner, PageModalToken token) {
    const auto& port = *static_cast<PageSolarModalPort*>(owner);
    return port.record_ && !port.record_->retired && port.runtime_->interactive(token);
  }
  static void close() {
    auto* port = installed_;
    if (port && port->record_ && !port->record_->retired) port->runtime_->notify_closed(port->record_->token);
  }
  PageArenaAllocator& allocator_;
  PageEntityStateRuntime& graph_;
  PageSolarModalStyle style_;
  void* owner_{nullptr};
  OriginValid valid_{nullptr};
  PageModalRuntime* runtime_{nullptr};
  Record* record_{nullptr};
  inline static PageSolarModalPort* installed_{nullptr};
};
}  // namespace espcontrol::pages

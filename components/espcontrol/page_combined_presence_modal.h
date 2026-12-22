#pragma once

#include "lvgl_object_flags.h"

// Include after the control-modal shell/HA heap helpers and the Calendar
// panel's clock-format flag (ha_calendar_modal_ui.h).
// The native Combined Presence panel: one row per person with Home/Away and
// the last arrived/left times, read from the card's declared presence and
// input_datetime edges in the entity graph. It never subscribes or sends
// requests itself, and live refreshes rewrite texts in place.
#include <cassert>
#include <ctime>
#include <new>
#include <string>

#include "combined_presence_logic.h"
#include "combined_presence_modal_ui.h"
#include "page_basic_card.h"
#include "page_lvgl_dispatch.h"
#include "page_modal_gestures.h"

namespace espcontrol::pages {
struct PageCombinedPresenceModalStyle {
  const lv_font_t *label_font{nullptr}, *small_font{nullptr}, *icon_font{nullptr};
  uint32_t accent{0xFF8C00};
  int width_compensation_percent{100}, radius{12};
  void* owner{nullptr};
  // Resolve by the opening's original configuration/card identity, including
  // hidden-page fonts; never infer the source from the current visible grid.
  bool (*resolve)(void*, PageModalToken, const ParsedCfg&, PageCombinedPresenceModalStyle&){nullptr};
};
class PageCombinedPresenceModalPort final : public PageModalPort {
 public:
  using OriginValid = bool (*)(void*, PageBindingToken);
  static constexpr size_t GESTURE_CAPACITY = 16;
  PageCombinedPresenceModalPort(PageArenaAllocator& allocator, PageEntityStateRuntime& graph,
                                PageCombinedPresenceModalStyle style, void* owner, OriginValid valid)
      : allocator_(allocator), graph_(graph), style_(style), owner_(owner), valid_(valid) {}
  ~PageCombinedPresenceModalPort() override {
    assert(!record_);
    if (installed_ == this) installed_ = nullptr;
  }
  PageCombinedPresenceModalPort(const PageCombinedPresenceModalPort&) = delete;
  PageCombinedPresenceModalPort& operator=(const PageCombinedPresenceModalPort&) = delete;
  bool install(PageModalRuntime& runtime) {
    if (!lv_is_initialized() || record_ || (installed_ && installed_ != this)) return false;
    runtime_ = &runtime;
    installed_ = this;
    return true;
  }
  bool valid_origin(PageBindingToken token) const override { return valid_ && valid_(owner_, token); }
  ControlModalKind kind(const PageStore& store, ConfigurationHandle handle) const override {
    if (!runtime_ || installed_ != this || !style_.resolve) return ControlModalKind::NONE;
    const auto* card = store.card(handle);
    return card && store.field(*card, CardField::TYPE) == "combined_presence" ? ControlModalKind::COMBINED_PRESENCE
                                                                              : ControlModalKind::NONE;
  }
  bool ready() const override {
    return lv_is_initialized() && !page_lvgl_dispatching() && !ha_read_coordinator().dispatching();
  }
  // A read-only view of the cache: while Home Assistant is away the rows
  // show their last known values or "Unavailable" instead of refusing to open.
  bool connected() const override { return true; }
  uint32_t connection_generation() const override { return 0; }
  void* create(const PageStore& store, ConfigurationHandle handle, PageModalToken token) override {
    namespace cp = combined_presence;
    if (record_ || kind(store, handle) != ControlModalKind::COMBINED_PRESENCE ||
        !ha_internal_heap_available("presence panel"))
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
    record->modal.small_font = style.small_font ? style.small_font : style.label_font;
    record->modal.icon_font = style.icon_font;
    record->modal.accent = style.accent;
    record->modal.width_compensation_percent = style.width_compensation_percent;
    record->radius = style.radius;
    const std::string names = cfg_option_value(config.options, "names");
    cp::for_each_entity(config.entity, [&](std::string_view entity) {
      const size_t i = record->count++;
      const auto name = cp::name_at(names, i);
      if (!name.empty()) {
        record->names[i] = std::string(name);
      } else {
        // No configured name: the entity's object id.
        const size_t dot = entity.find('.');
        record->names[i] = std::string(dot == std::string_view::npos ? entity : entity.substr(dot + 1));
      }
      cp::badge_text(name, entity, record->badges[i], sizeof(record->badges[i]));
    });
    record->entities = std::move(config.entity);
    record->title = config.label.empty() ? std::string(espcontrol_i18n("Presence")) : config.label;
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
    if (!combined_presence_modal_open_view(r.view, r.modal, r.owner, r.title, r.names, r.badges, r.count, close))
      return false;
    set_clock_bar_modal_label(r.title);
    if (!r.gestures.attach(r.view.overlay) || r.retired || !runtime_->valid(token)) return false;
    render(r);
    return visible(pointer);
  }
  bool visible(void* pointer) const override {
    const auto& r = *static_cast<Record*>(pointer);
    return !r.retired && r.view.overlay && control_modal_active().overlay == r.view.overlay;
  }
  // Rewrite the rows in the safe modal loop when the entity graph, the theme,
  // the clock format or the minute changed ("yest." rolls over at midnight).
  void update(void* pointer, PageModalToken token) override {
    auto& r = *static_cast<Record*>(pointer);
    if (r.retired || !runtime_->valid(token)) return;
    const auto minute = static_cast<int64_t>(std::time(nullptr)) / 60;
    if (r.seen == graph_.revision() && r.palette == &current_theme() && r.use_12h == ha_calendar_use_12h_flag() &&
        r.minute == minute)
      return;
    render(r);
  }
  ControlModalDismissPolicy dismiss_policy(void*) const override { return ControlModalDismissPolicy::DISMISS; }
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
  const CombinedPresenceModalView* view() const { return record_ && !record_->retired ? &record_->view : nullptr; }

 private:
  struct Record {
    Record(PageCombinedPresenceModalPort& port, PageModalToken token, ConfigurationHandle handle)
        : token(token), handle(handle), gestures(port.allocator_, GESTURE_CAPACITY, token, &port, gesture_valid) {}
    PageModalToken token;
    ConfigurationHandle handle;
    PageModalGestures gestures;
    CombinedPresenceModalStyle modal;
    CombinedPresenceModalView view;
    std::string entities, title;
    std::string names[combined_presence::MAX_PEOPLE];
    char badges[combined_presence::MAX_PEOPLE][combined_presence::BADGE_TEXT_MAX]{};
    size_t count{0};
    lv_obj_t* owner{nullptr};
    uint64_t seen{UINT64_MAX};
    int64_t minute{-1};
    const void* palette{nullptr};
    int radius{12};
    bool use_12h{false}, retired{false};
  };
  void release(Record* record) {
    record->~Record();
    allocator_.release(record, sizeof(Record));
  }
  void render(Record& r) {
    r.seen = graph_.revision();
    r.palette = &current_theme();
    r.use_12h = ha_calendar_use_12h_flag();
    const time_t now = std::time(nullptr);
    r.minute = static_cast<int64_t>(now) / 60;
    combined_presence::Person people[combined_presence::MAX_PEOPLE];
    const size_t count = read_combined_presence_people(r.handle, r.entities, graph_, people);
    combined_presence_modal_render(r.view, people, count, now, r.use_12h);
  }
  static bool gesture_valid(void* owner, PageModalToken token) {
    const auto& port = *static_cast<PageCombinedPresenceModalPort*>(owner);
    return port.record_ && !port.record_->retired && port.runtime_->interactive(token);
  }
  static void close() {
    auto* port = installed_;
    if (port && port->record_ && !port->record_->retired) port->runtime_->notify_closed(port->record_->token);
  }
  PageArenaAllocator& allocator_;
  PageEntityStateRuntime& graph_;
  PageCombinedPresenceModalStyle style_;
  void* owner_{nullptr};
  OriginValid valid_{nullptr};
  PageModalRuntime* runtime_{nullptr};
  Record* record_{nullptr};
  inline static PageCombinedPresenceModalPort* installed_{nullptr};
};
}  // namespace espcontrol::pages

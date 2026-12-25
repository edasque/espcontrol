#pragma once

#include "lvgl_object_flags.h"

// Include after the shared calendar panel (ha_calendar_modal_ui.h, pulled in by
// button_grid_ha_calendar.h) and the control-modal shell/HA heap helpers.
// The native events panel for a Calendar card: it shows the card's cached
// events from PageHaCalendarRuntime and never sends requests itself.
#include <algorithm>
#include <cassert>
#include <new>
#include <string>

#include "page_ha_calendar_runtime.h"
#include "page_lvgl_dispatch.h"
#include "page_modal_gestures.h"

namespace espcontrol::pages {
struct PageHaCalendarModalStyle {
  const lv_font_t *label_font{nullptr}, *small_font{nullptr}, *tiny_font{nullptr}, *icon_font{nullptr},
      *chrome_icon_font{nullptr};
  uint32_t accent_color{DEFAULT_ACCENT_COLOR};
  int width_compensation_percent{100}, radius{12};
  void* owner{nullptr};
  // Resolve by the opening's original configuration/card identity, including
  // hidden-page fonts; never infer the source from the current visible grid.
  bool (*resolve)(void*, PageModalToken, const ParsedCfg&, PageHaCalendarModalStyle&){nullptr};
};
// Status line for a panel that has no rows to show, or nullptr to show the
// rows ("No more events today" when there are none).
inline const char* page_ha_calendar_modal_status(const PageHaCalendarSnapshot& snapshot, size_t rows) {
  if (rows > 0) return nullptr;
  if (snapshot.fetch_done && !snapshot.failed) return nullptr;
  if (!snapshot.connected || !ha_calendar::epoch_valid(snapshot.now)) return "Waiting for Home Assistant";
  if (snapshot.failed) return "Could not load";
  return "Loading";
}
// Drop events that have already ended; the runtime keeps them until its next
// poll. Keeps the start order. Returns the remaining count.
inline size_t page_ha_calendar_modal_upcoming(ha_calendar::Event* events, size_t count, int64_t now) {
  if (!events || !ha_calendar::epoch_valid(now)) return count;
  size_t kept = 0;
  for (size_t i = 0; i < count; ++i)
    if (static_cast<int64_t>(events[i].end) > now) {
      if (kept != i) events[kept] = events[i];
      ++kept;
    }
  return kept;
}
class PageHaCalendarModalPort final : public PageModalPort {
 public:
  using OriginValid = bool (*)(void*, PageBindingToken);
  static constexpr size_t GESTURE_CAPACITY = 16;
  PageHaCalendarModalPort(PageArenaAllocator& allocator, PageHaCalendarRuntime& calendars,
                          PageHaCalendarModalStyle style, void* owner, OriginValid valid)
      : allocator_(allocator), calendars_(calendars), style_(style), owner_(owner), valid_(valid) {}
  ~PageHaCalendarModalPort() override {
    assert(!record_);
    if (installed_ == this) installed_ = nullptr;
  }
  PageHaCalendarModalPort(const PageHaCalendarModalPort&) = delete;
  PageHaCalendarModalPort& operator=(const PageHaCalendarModalPort&) = delete;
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
    if (!card || store.field(*card, CardField::TYPE) != "ha_calendar") return ControlModalKind::NONE;
    // Only cards the runtime polls have events to show.
    PageHaCalendarSnapshot snapshot;
    return calendars_.snapshot(handle, snapshot) ? ControlModalKind::HA_CALENDAR : ControlModalKind::NONE;
  }
  bool ready() const override {
    return lv_is_initialized() && !page_lvgl_dispatching() && !ha_read_coordinator().dispatching();
  }
  // A read-only view of cached events: it stays usable offline and shows
  // "Waiting for Home Assistant" only when nothing has been loaded yet.
  bool connected() const override {
    return true;
  }
  uint32_t connection_generation() const override {
    return 0;
  }
  void* create(const PageStore& store, ConfigurationHandle handle, PageModalToken token) override {
    if (record_ || kind(store, handle) != ControlModalKind::HA_CALENDAR ||
        !ha_internal_heap_available("calendar panel metadata"))
      return nullptr;
    const auto* card = store.card(handle);
    ParsedCfg config;
    config.entity = std::string(store.field(*card, CardField::ENTITY));
    config.label = std::string(store.field(*card, CardField::LABEL));
    config.type = std::string(store.field(*card, CardField::TYPE));
    config.options = std::string(store.field(*card, CardField::OPTIONS));
    auto style = style_;
    if (!style_.resolve(style_.owner, token, config, style) || !style.label_font ||
        !(style.chrome_icon_font || style.icon_font) ||
        !ha_internal_heap_available("calendar panel setup", HA_CALENDAR_MODAL_INTERNAL_FREE_MIN_BYTES,
                                    HA_CALENDAR_MODAL_INTERNAL_LARGEST_MIN_BYTES))
      return nullptr;
    auto* memory = allocator_.allocate(sizeof(Record));
    if (!memory) return nullptr;
    auto* record = new (memory) Record(*this, token, handle);
    if (!record->gestures.available()) {
      release(record);
      return nullptr;
    }
    auto& modal = record->modal;
    modal.label_font = style.label_font;
    modal.small_font = style.small_font;
    modal.tiny_font = style.tiny_font;
    modal.icon_font = style.icon_font;
    modal.chrome_icon_font = style.chrome_icon_font;
    modal.accent_color = style.accent_color;
    modal.width_compensation_percent = style.width_compensation_percent;
    modal.urgent_secs = ha_calendar::normalize_urgent_minutes(cfg_option_value(config.options, "urgent_minutes")) * 60;
    modal.column = cfg_option_value(config.options, "modal_layout") == "column";
    record->radius = style.radius;
    const size_t calendars = ha_calendar::for_each_entity(config.entity, [](std::string_view) {});
    record->label = config.label.empty() ? std::string("Calendar") : std::move(config.label);
    record->title = ha_calendar_modal_title(record->label, calendars);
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
    if (!ha_calendar_modal_open_view(r.view, r.modal, r.owner, r.title, close)) return false;
    set_clock_bar_modal_label(r.label);
    if (!r.gestures.attach(r.view.overlay) || r.retired || !runtime_->valid(token)) return false;
    // Ask for fresh events; cached ones show immediately.
    calendars_.refresh(r.handle);
    if (!render(r)) return false;
    return visible(pointer);
  }
  bool visible(void* pointer) const override {
    const auto& r = *static_cast<Record*>(pointer);
    return !r.retired && r.view.overlay && control_modal_active().overlay == r.view.overlay;
  }
  // Repaint in the safe modal loop when events, the 30 s countdown tick, the
  // clock format or the theme changed.
  void update(void* pointer, PageModalToken token) override {
    auto& r = *static_cast<Record*>(pointer);
    if (r.retired || !runtime_->valid(token)) return;
    if (r.seen == calendars_.revision() && r.palette == &current_theme() &&
        r.use_12h == ha_calendar_use_12h_flag())
      return;
    if (!render(r)) runtime_->notify_closed(r.token, PageModalClose::REPLACED);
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
  const HaCalendarModalView* view() const {
    return record_ && !record_->retired ? &record_->view : nullptr;
  }

 private:
  struct Record {
    Record(PageHaCalendarModalPort& port, PageModalToken token, ConfigurationHandle handle)
        : token(token), handle(handle), gestures(port.allocator_, GESTURE_CAPACITY, token, &port, gesture_valid) {}
    PageModalToken token;
    ConfigurationHandle handle;
    PageModalGestures gestures;
    HaCalendarModalStyle modal;
    HaCalendarModalView view;
    std::string label, title;
    ha_calendar::Event events[HA_CALENDAR_MAX_EVENTS];
    lv_obj_t* owner{nullptr};
    uint64_t seen{UINT64_MAX};
    const void* palette{nullptr};
    int radius{12};
    bool use_12h{false}, retired{false};
  };
  void release(Record* record) {
    record->~Record();
    allocator_.release(record, sizeof(Record));
  }
  // Rebuild rows from a copy of the runtime's events. Never keeps pointers
  // into runtime storage, which is replaced on configuration changes.
  bool render(Record& r) {
    PageHaCalendarSnapshot snapshot;
    if (!calendars_.snapshot(r.handle, snapshot) || !r.view.list) return false;
    size_t count = calendars_.events(r.handle, r.events, HA_CALENDAR_MAX_EVENTS);
    count = page_ha_calendar_modal_upcoming(r.events, count, snapshot.now);
    r.seen = calendars_.revision();
    r.palette = &current_theme();
    r.use_12h = ha_calendar_use_12h_flag();
    // Keep the reading position across the periodic re-render.
    const lv_coord_t scroll = lv_obj_get_scroll_y(r.view.list);
    if (r.view.title_lbl)
      lv_obj_set_style_text_color(r.view.title_lbl, lv_color_hex(theme_display_color(current_theme().text_primary)),
                                  LV_PART_MAIN);
    if (const char* status = page_ha_calendar_modal_status(snapshot, count)) {
      ha_calendar_modal_view_clear(r.view);
      ha_calendar_modal_view_set_status(r.view, r.modal, status);
    } else {
      ha_calendar_modal_render_rows(r.view, r.modal, r.events, static_cast<int>(count),
                                    static_cast<time_t>(snapshot.now), r.use_12h);
    }
    if (scroll > 0) {
      lv_obj_update_layout(r.view.list);
      lv_obj_scroll_to_y(r.view.list, scroll, LV_ANIM_OFF);
    }
    return true;
  }
  static bool gesture_valid(void* owner, PageModalToken token) {
    const auto& port = *static_cast<PageHaCalendarModalPort*>(owner);
    return port.record_ && !port.record_->retired && port.runtime_->interactive(token);
  }
  static void close() {
    auto* port = installed_;
    if (port && port->record_ && !port->record_->retired) port->runtime_->notify_closed(port->record_->token);
  }
  PageArenaAllocator& allocator_;
  PageHaCalendarRuntime& calendars_;
  PageHaCalendarModalStyle style_;
  void* owner_{nullptr};
  OriginValid valid_{nullptr};
  PageModalRuntime* runtime_{nullptr};
  Record* record_{nullptr};
  inline static PageHaCalendarModalPort* installed_{nullptr};
};
}  // namespace espcontrol::pages

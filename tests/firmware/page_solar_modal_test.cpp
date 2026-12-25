// Native Solar breakdown panel: the production port and shared panel UI with
// real LVGL, a real entity graph and a doubled HA transport/shell.
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

#include "lvgl.h"
#include "i18n_generated.h"
#include "button_grid_config_parser.h"
#include "lvgl_object_flags.h"
#include "modal_test_router.h"
#include "page_card_dependencies.h"
#include "page_entity_state_runtime.h"
#include "page_modal_runtime.h"
#include "panel_config_document.h"
#include "theme_palette.h"

using namespace espcontrol;
using namespace espcontrol::pages;
using namespace espcontrol::configuration;

static size_t lv_live_bytes = 0;
struct alignas(std::max_align_t) Allocation {
  size_t bytes;
};
extern "C" {
void lv_mem_init() {}
void lv_mem_deinit() {}
lv_mem_pool_t lv_mem_add_pool(void*, size_t) { return nullptr; }
void lv_mem_remove_pool(lv_mem_pool_t) {}
void* lv_malloc_core(size_t size) {
  auto* p = static_cast<Allocation*>(std::malloc(size + sizeof(Allocation)));
  assert(p);
  p->bytes = size;
  lv_live_bytes += size;
  return p + 1;
}
void lv_free_core(void* ptr) {
  if (!ptr) return;
  auto* p = static_cast<Allocation*>(ptr) - 1;
  lv_live_bytes -= p->bytes;
  std::free(p);
}
void* lv_realloc_core(void* ptr, size_t size) {
  void* p = lv_malloc_core(size);
  if (ptr) {
    std::memcpy(p, ptr, std::min(size, (static_cast<Allocation*>(ptr) - 1)->bytes));
    lv_free_core(ptr);
  }
  return p;
}
void lv_mem_monitor_core(lv_mem_monitor_t* out) { *out = {}; }
lv_result_t lv_mem_test_core() { return LV_RESULT_OK; }
}

// ── Doubles for the firmware helpers the shared panel and port include after ──
#define ESP_LOGW(...) ((void)0)
void apply_width_compensation(lv_obj_t*, int) {}
const char* find_icon(const char* name) { return name; }
struct Coordinator {
  bool inside = false;
  bool dispatching() const { return inside; }
} coordinator;
auto& ha_read_coordinator() { return coordinator; }
static bool enough_heap = true;
bool ha_internal_heap_available(const char*, size_t = 0, size_t = 0) { return enough_heap; }
ControlModalStateService<lv_obj_t> modal_service;
auto& control_modal_active() { return modal_service.active(); }
auto& control_modal_service() { return modal_service; }
static std::string clock_label;
void set_clock_bar_modal_label(const std::string& label) { clock_label = label; }
struct ControlModalLayout {
  lv_coord_t short_side = 480, inset = 12, back_size = 32, panel_w = 456, panel_h = 456;
};
struct ControlModalShell {
  lv_obj_t *overlay = nullptr, *panel = nullptr, *close_btn = nullptr;
  ControlModalLayout layout;
  lv_coord_t content_w = 432;
};
lv_coord_t control_modal_scaled_px(lv_coord_t px, lv_coord_t) { return px; }
static lv_obj_t* close_button = nullptr;
static int shell_radius = -1;
static bool shell_fails = false;
ControlModalShell control_modal_open_shell(ControlModalKind kind, lv_obj_t* owner, int, const lv_font_t* icon,
                                           ControlModalCloseCallback close) {
  assert(kind == ControlModalKind::SOLAR && icon && close);
  // The native panel borrows a hidden owner for its corner radius only.
  assert(owner && lv_obj_has_flag(owner, LV_OBJ_FLAG_HIDDEN));
  shell_radius = lv_obj_get_style_radius(owner, LV_PART_MAIN);
  ControlModalShell shell;
  if (shell_fails) return shell;
  shell.overlay = lv_obj_create(lv_layer_top());
  shell.panel = modal_test_create_panel(shell.overlay);
  shell.close_btn = close_button = lv_button_create(shell.panel);
  lv_obj_add_event_cb(
      close_button,
      [](lv_event_t* event) {
        // Mirrors control_modal_force_close_active().
        auto callback = reinterpret_cast<ControlModalCloseCallback>(lv_event_get_user_data(event));
        callback();
        modal_service.clear_active(ControlModalKind::SOLAR);
      },
      LV_EVENT_CLICKED, reinterpret_cast<void*>(close));
  modal_service.set_active(kind, shell.overlay, close, ControlModalDismissPolicy::DISMISS);
  return shell;
}
lv_obj_t* control_modal_create_title(lv_obj_t* parent, const std::string& text, lv_coord_t width,
                                     const lv_font_t* font, int) {
  auto* title = lv_label_create(parent);
  lv_label_set_text(title, text.c_str());
  lv_obj_set_width(title, width);
  if (font) lv_obj_set_style_text_font(title, font, LV_PART_MAIN);
  return title;
}
lv_obj_t* control_modal_create_scroll_list(lv_obj_t* parent, lv_coord_t width, lv_coord_t height,
                                           lv_coord_t gap) {
  auto* list = lv_obj_create(parent);
  lv_obj_set_size(list, width, height);
  lv_obj_set_style_pad_row(list, gap, LV_PART_MAIN);
  lv_obj_set_layout(list, LV_LAYOUT_FLEX);
  lv_obj_set_style_flex_flow(list, LV_FLEX_FLOW_COLUMN, LV_PART_MAIN);
  return list;
}

#include "solar_modal_ui.h"
#include "page_solar_modal.h"

namespace {
struct Arena : PageArenaAllocator {
  std::unordered_map<void*, size_t> live;
  int remaining = -1;
  void* allocate(size_t size) override {
    if (remaining == 0) return nullptr;
    if (remaining > 0) --remaining;
    void* p = std::malloc(size);
    assert(p);
    live[p] = size;
    return p;
  }
  void release(void* p, size_t size) override {
    assert(live.at(p) == size);
    live.erase(p);
    std::free(p);
  }
};
struct Subscriptions : PageEntitySubscriptions {
  struct Binding {
    const char *entity, *attribute;
    void* owner;
    uint32_t revision, channel;
    Deliver deliver;
  };
  std::vector<Binding> bindings;
  bool subscribe(const char* entity, const char* attribute, void* owner, uint32_t revision, uint32_t channel,
                 Deliver deliver) override {
    bindings.push_back({entity, attribute, owner, revision, channel, deliver});
    return true;
  }
  void release(void* owner) override {
    bindings.erase(std::remove_if(bindings.begin(), bindings.end(), [owner](const auto& b) { return b.owner == owner; }),
                   bindings.end());
  }
  uint32_t connection_generation() const override { return 1; }
  void send(const char* entity, const char* attribute, std::string_view value) {
    for (auto& b : bindings)
      if (std::strcmp(b.entity, entity) == 0 && std::strcmp(b.attribute, attribute) == 0)
        b.deliver(b.owner, b.revision, b.channel, value);
  }
};
const DeviceUiLimits& large_profile() {
  for (const auto& limits : DEVICE_UI_PROFILES)
    if (limits.slot_count == 20) return limits;
  std::abort();
}
struct Fixture {
  explicit Fixture(const std::vector<std::string>& cards, uint32_t generation = 17) {
    const auto& limits = large_profile();
    PanelConfigWriter writer(document.data(), document.size());
    assert(writer.begin() == PanelConfigStatus::OK);
    assert(writer.append_device_profile(reinterpret_cast<const uint8_t*>(limits.device_profile),
                                        std::strlen(limits.device_profile)) == PanelConfigStatus::OK);
    for (size_t i = 0; i < cards.size(); ++i)
      assert(writer.append_button(i + 1, reinterpret_cast<const uint8_t*>(cards[i].data()), cards[i].size()) ==
             PanelConfigStatus::OK);
    assert(writer.finish(&size) == PanelConfigStatus::OK);
    assert(PageStore::stage_v1(document.data(), size, limits, generation, storage.data(), storage.size(),
                               &store) == PageStoreStatus::OK);
  }
  std::array<uint8_t, 8192> document{};
  size_t size = 0;
  alignas(std::max_align_t) std::array<uint8_t, 65536> storage{};
  PageStore store;
};
void click(lv_obj_t* button) {
  lv_obj_send_event(button, LV_EVENT_PRESSED, nullptr);
  lv_obj_send_event(button, LV_EVENT_RELEASED, nullptr);
  lv_obj_send_event(button, LV_EVENT_CLICKED, nullptr);
}
bool is(lv_obj_t* label, const char* expected) { return std::strcmp(lv_label_get_text(label), expected) == 0; }
bool hidden(lv_obj_t* object) { return lv_obj_has_flag(object, LV_OBJ_FLAG_HIDDEN); }
uint32_t color(lv_obj_t* label) { return lv_color_to_u32(lv_obj_get_style_text_color(label, LV_PART_MAIN)) & 0xFFFFFF; }
size_t objects(lv_obj_t* root) {
  size_t count = 1;
  for (uint32_t i = 0; i < lv_obj_get_child_count(root); ++i) count += objects(lv_obj_get_child(root, i));
  return count;
}

struct Settings {
  bool allowed = true;
  PageModalToken styled{};
  ParsedCfg config;
};

void breakdown_panel() {
  Fixture fixture({";Ignored;;;;;solar;;m=today,p=prod,consumption=sensor.home,n=,b=batt,tg=export,inv",
                   ";;;;;;solar;;m=flow,n=net", "sensor.x;;;;;;sensor;;"});
  Arena arena;
  Subscriptions subscriptions;
  PageCardDependencies dependencies;
  PageEntityStateRuntime graph(dependencies, arena, subscriptions, {64, 64, 4096});
  assert(graph.prepare(fixture.store));
  graph.activate_prepared(fixture.store);
  Settings settings;
  PageSolarModalStyle style;
  style.owner = &settings;
  style.resolve = [](void* owner, PageModalToken token, const ParsedCfg& config, PageSolarModalStyle& out) {
    auto& s = *static_cast<Settings*>(owner);
    s.styled = token;
    s.config = config;
    out.label_font = out.icon_font = &lv_font_montserrat_14;
    out.value_font = &lv_font_montserrat_14;
    out.radius = 9;
    return s.allowed;
  };
  {
    PageSolarModalPort port(arena, graph, style, nullptr, [](void*, PageBindingToken) { return true; });
    auto router = modal_test_router<ControlModalKind::SOLAR>(port);
    PageModalRuntime modal(router);
    assert(port.install(modal));
    assert(modal.prepare(fixture.store));
    modal.activate_prepared(fixture.store);
    const auto baseline = arena.live.size();

    // Only Solar cards are admitted.
    assert(modal.card_kind({17, 0}) == ControlModalKind::SOLAR && modal.card_kind({17, 1}) == ControlModalKind::SOLAR);
    assert(modal.card_kind({17, 2}) == ControlModalKind::NONE && !modal.request_card({17, 2}));

    // Nothing known yet: no hero, "--" rows for the configured sensors only,
    // in panel order (Net, Production, Consumption, To Grid, From Grid, Battery).
    assert(modal.request_card({17, 0}));
    modal.loop();
    const auto* view = port.view();
    assert(view && view->overlay && settings.styled.card == 0 && settings.config.type == "solar");
    assert(shell_radius == 9 && clock_label == "Solar Today" && is(view->title_lbl, "Solar Today"));
    assert(hidden(view->hero_row) && view->row_count == 4);
    assert(view->rows[0].field == solar::PRODUCTION && is(view->rows[0].name, "Production") &&
           is(view->rows[0].icon, "Solar Power"));
    assert(view->rows[1].field == solar::CONSUMPTION && view->rows[2].field == solar::TO_GRID &&
           view->rows[3].field == solar::BATTERY && is(view->rows[3].name, "Battery"));
    for (size_t i = 0; i < view->row_count; ++i) assert(is(view->rows[i].value, "--"));
    lv_obj_update_layout(view->panel);
    const auto top = lv_obj_get_y(view->list);
    assert(top == view->after_title_y);
    const auto widgets = objects(view->overlay);
    auto* production = view->rows[0].value;

    // Live updates rewrite the panel in place: inverted production makes the
    // hero red and pushes the list below it.
    subscriptions.send("sensor.prod", "unit_of_measurement", "W");
    subscriptions.send("sensor.prod", "", "1500");
    modal.loop();
    assert(port.view() == view && view->rows[0].value == production);
    assert(!hidden(view->hero_row) && is(view->hero_val, "-1.5") && is(view->hero_unit, "kW") &&
           color(view->hero_val) == solar::HERO_NEGATIVE_COLOR && color(view->hero_unit) == solar::HERO_NEGATIVE_COLOR);
    assert(is(production, "-1.5 kW") && is(view->rows[1].value, "--"));
    lv_obj_update_layout(view->panel);
    assert(lv_obj_get_y(view->list) == view->after_title_y + view->hero_h + view->gap);
    // Net cascade: production − consumption when the units match.
    subscriptions.send("sensor.home", "unit_of_measurement", "W");
    subscriptions.send("sensor.home", "", "500");
    subscriptions.send("sensor.batt", "unit_of_measurement", "%");
    subscriptions.send("sensor.batt", "", "85");
    subscriptions.send("sensor.export", "", "idle");
    modal.loop();
    assert(is(view->hero_val, "-2.0") && is(view->hero_unit, "kW"));
    assert(is(view->rows[1].value, "500 W") && is(view->rows[2].value, "idle") && is(view->rows[3].value, "85 %"));
    // Consumption alone (production unavailable) is green and keeps its unit.
    subscriptions.send("sensor.prod", "", "unavailable");
    modal.loop();
    assert(is(production, "--") && is(view->hero_val, "500") && is(view->hero_unit, "W") &&
           color(view->hero_val) == solar::HERO_POSITIVE_COLOR);
    assert(objects(view->overlay) == widgets);
    // An unchanged graph does not re-render.
    const auto live = lv_live_bytes;
    for (int i = 0; i < 20; ++i) modal.loop();
    assert(lv_live_bytes == live);

    // Closing returns every allocation.
    click(close_button);
    modal.loop();
    assert(!port.view() && arena.live.size() == baseline && clock_label.empty());
    assert(control_modal_active().kind == ControlModalKind::NONE);
    const auto lv_baseline = lv_live_bytes;

    // A Flow card with only a net sensor: one row, "Solar Now".
    subscriptions.send("sensor.net", "unit_of_measurement", "kW");
    subscriptions.send("sensor.net", "", "2.34");
    assert(modal.request_card({17, 1}));
    modal.loop();
    view = port.view();
    assert(view && is(view->title_lbl, "Solar Now") && view->row_count == 1 && is(view->rows[0].name, "Net"));
    assert(is(view->rows[0].value, "2.3 kW") && is(view->hero_val, "2.3") && hidden(view->hero_unit) == false);
    click(close_button);
    modal.loop();
    assert(!port.view() && arena.live.size() == baseline && lv_live_bytes == lv_baseline);

    // Repeated openings stay bounded.
    for (int i = 0; i < 200; ++i) {
      assert(modal.request_card({17, static_cast<CardId>(i % 2)}));
      modal.loop();
      assert(port.view());
      click(close_button);
      modal.loop();
      assert(!port.view());
    }
    assert(arena.live.size() == baseline && lv_live_bytes == lv_baseline);

    // Failures never leave a half-open panel behind.
    enough_heap = false;
    assert(modal.request_card({17, 0}));
    modal.loop();
    assert(!port.view() && arena.live.size() == baseline);
    enough_heap = true;
    settings.allowed = false;
    assert(modal.request_card({17, 0}));
    modal.loop();
    assert(!port.view() && arena.live.size() == baseline);
    settings.allowed = true;
    arena.remaining = 0;
    assert(modal.request_card({17, 0}));
    modal.loop();
    assert(!port.view() && arena.live.size() == baseline);
    arena.remaining = -1;
    shell_fails = true;
    assert(modal.request_card({17, 0}));
    modal.loop();
    assert(!port.view() && arena.live.size() == baseline && lv_live_bytes == lv_baseline);
    shell_fails = false;
    assert(control_modal_active().kind == ControlModalKind::NONE);
    modal.stop();
    modal.loop();
  }
  graph.retire_active();
}
}  // namespace

int main() {
  lv_init();
  auto* display = lv_display_create(480, 480);
  assert(display);
  lv_timer_pause(lv_display_get_refr_timer(display));
  breakdown_panel();
  lv_display_delete(display);
  lv_deinit();
  assert(lv_live_bytes == 0);
  std::puts("page_solar_modal_test passed");
  return 0;
}

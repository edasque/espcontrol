// Native Combined Presence panel: the production port and panel UI with real
// LVGL, a real entity graph and a doubled HA transport/shell.
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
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
  assert(kind == ControlModalKind::COMBINED_PRESENCE && icon && close);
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
        modal_service.clear_active(ControlModalKind::COMBINED_PRESENCE);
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
  lv_obj_set_style_border_width(list, 0, LV_PART_MAIN);  // as in production: rows get the full width
  lv_obj_set_style_pad_all(list, 0, LV_PART_MAIN);
  lv_obj_set_style_pad_row(list, gap, LV_PART_MAIN);
  lv_obj_set_layout(list, LV_LAYOUT_FLEX);
  lv_obj_set_style_flex_flow(list, LV_FLEX_FLOW_COLUMN, LV_PART_MAIN);
  return list;
}

static bool use_12h = false;
bool& ha_calendar_use_12h_flag() { return use_12h; }

#include "page_combined_presence_modal.h"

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

// Today's local date at hh:mm, as an input_datetime state.
std::string today_at(int hour, int minute, int days_back = 0) {
  const time_t now = std::time(nullptr);
  struct tm local = {};
  localtime_r(&now, &local);
  local.tm_mday -= days_back;
  local.tm_hour = 12;
  local.tm_isdst = -1;
  const time_t shifted = std::mktime(&local);
  localtime_r(&shifted, &local);
  char text[32];
  std::snprintf(text, sizeof(text), "%04d-%02d-%02d %02d:%02d:00", local.tm_year + 1900, local.tm_mon + 1,
                local.tm_mday, hour, minute);
  return text;
}

void presence_panel() {
  Fixture fixture({"~switch.alex_presence%2Cswitch.sam_presence%2C%20%2Cswitch.kim_presence,,,,,,combined_presence,,"
                   "names%3DAlex%252CJ",
                   "switch.a;Family;;;;;combined_presence;;", "sensor.x;;;;;;sensor;;"});
  Arena arena;
  Subscriptions subscriptions;
  PageCardDependencies dependencies;
  PageEntityStateRuntime graph(dependencies, arena, subscriptions, {64, 64, 4096});
  assert(graph.prepare(fixture.store));
  graph.activate_prepared(fixture.store);
  Settings settings;
  PageCombinedPresenceModalStyle style;
  style.owner = &settings;
  style.resolve = [](void* owner, PageModalToken token, const ParsedCfg& config,
                     PageCombinedPresenceModalStyle& out) {
    auto& s = *static_cast<Settings*>(owner);
    s.styled = token;
    s.config = config;
    out.label_font = out.icon_font = out.small_font = &lv_font_montserrat_14;
    out.accent = 0x2196F3;
    out.radius = 9;
    return s.allowed;
  };
  {
    PageCombinedPresenceModalPort port(arena, graph, style, nullptr, [](void*, PageBindingToken) { return true; });
    auto router = modal_test_router<ControlModalKind::COMBINED_PRESENCE>(port);
    PageModalRuntime modal(router);
    assert(port.install(modal));
    assert(modal.prepare(fixture.store));
    modal.activate_prepared(fixture.store);
    const auto baseline = arena.live.size();

    // Only Combined Presence cards are admitted.
    assert(modal.card_kind({17, 0}) == ControlModalKind::COMBINED_PRESENCE &&
           modal.card_kind({17, 1}) == ControlModalKind::COMBINED_PRESENCE);
    assert(modal.card_kind({17, 2}) == ControlModalKind::NONE && !modal.request_card({17, 2}));

    // Nothing known yet: one row per person (blank entry skipped), names from
    // the option or the object id, "Unavailable" and no times.
    assert(modal.request_card({17, 0}));
    modal.loop();
    const auto* view = port.view();
    assert(view && view->overlay && settings.styled.card == 0 && settings.config.type == "combined_presence");
    assert(shell_radius == 9 && clock_label == "Presence" && is(view->title_lbl, "Presence"));
    assert(view->row_count == 3);
    assert(is(view->rows[0].name, "Alex") && is(view->rows[0].badge_text, "Al"));
    assert(is(view->rows[1].name, "J") && is(view->rows[1].badge_text, "J"));
    assert(is(view->rows[2].name, "kim_presence") && is(view->rows[2].badge_text, "K"));
    for (size_t i = 0; i < view->row_count; ++i) {
      assert(is(view->rows[i].status, "Unavailable"));
      assert(is(view->rows[i].arrived, "arrived \xE2\x80\x94") && is(view->rows[i].left, "left \xE2\x80\x94"));
    }
    const auto widgets = objects(view->overlay);
    auto* status = view->rows[0].status;

    // Live updates rewrite the rows in place.
    subscriptions.send("switch.alex_presence", "", "on");
    subscriptions.send("switch.sam_presence", "", "off");
    subscriptions.send("input_datetime.alex_presence_last_arrived", "", today_at(8, 42));
    subscriptions.send("input_datetime.sam_presence_last_away", "", today_at(20, 5));
    modal.loop();
    assert(port.view() == view && view->rows[0].status == status);
    assert(is(view->rows[0].status, "Home") && color(view->rows[0].status) == 0x2196F3);
    assert(lv_obj_get_style_bg_opa(view->rows[0].badge, LV_PART_MAIN) == LV_OPA_COVER);
    assert(is(view->rows[0].arrived, "arrived 8:42") && is(view->rows[0].left, "left \xE2\x80\x94"));
    assert(is(view->rows[1].status, "Away") && is(view->rows[1].left, "left 20:05"));
    assert(lv_obj_get_style_bg_opa(view->rows[1].badge, LV_PART_MAIN) == LV_OPA_TRANSP);
    // The 12-hour clock re-renders without a graph change.
    use_12h = true;
    modal.loop();
    assert(is(view->rows[1].left, "left 8:05 PM"));
    assert(is(view->rows[0].arrived, "arrived 8:42 AM"));
    // The longest 12-hour line fits its column; the times get over half the
    // row and the name/status column keeps the rest.
    subscriptions.send("input_datetime.sam_presence_last_arrived", "", today_at(23, 42, 1));
    modal.loop();
    assert(is(view->rows[1].arrived, "arrived yest. 11:42 PM"));
    lv_obj_update_layout(view->overlay);
    {
      lv_point_t size{};
      lv_text_get_size(&size, "arrived yest. 11:42 PM", &lv_font_montserrat_14, 0, 0, LV_COORD_MAX,
                       LV_TEXT_FLAG_NONE);
      const auto* times = lv_obj_get_parent(view->rows[1].arrived);
      const auto* info = lv_obj_get_parent(view->rows[1].status);
      const auto row_w = lv_obj_get_width(view->rows[1].row);
      assert(lv_obj_get_width(view->rows[1].arrived) >= size.x);
      assert((lv_obj_get_width(times) + 1) * 100 > row_w * 45 && lv_obj_get_width(times) * 100 <= row_w * 60);
      assert(lv_obj_get_width(info) >= 40 && lv_obj_get_x2(times) <= lv_obj_get_x2(view->rows[1].row));
    }
    subscriptions.send("input_datetime.sam_presence_last_arrived", "", "unknown");
    modal.loop();
    use_12h = false;
    modal.loop();
    assert(is(view->rows[1].left, "left 20:05"));
    // Garbage, the 1970 initial value and far-future values read as unknown.
    for (const char* bad : {"garbage", "1970-01-01 00:00:00", "2199-01-01 00:00:00", "unknown", ""}) {
      subscriptions.send("input_datetime.alex_presence_last_arrived", "", bad);
      modal.loop();
      assert(is(view->rows[0].arrived, "arrived \xE2\x80\x94"));
    }
    // Home Assistant goes away: the presence reads unavailable.
    subscriptions.send("switch.alex_presence", "", "unavailable");
    modal.loop();
    assert(is(view->rows[0].status, "Unavailable"));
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

    // A labelled card titles the panel with its label.
    assert(modal.request_card({17, 1}));
    modal.loop();
    view = port.view();
    assert(view && is(view->title_lbl, "Family") && view->row_count == 1 && is(view->rows[0].name, "a"));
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

    // A runtime configuration change closes the panel instead of reading
    // replaced storage.
    assert(modal.request_card({17, 0}));
    modal.loop();
    assert(port.view());
    Fixture next({"switch.other;;;;;;combined_presence;;"}, 18);
    assert(graph.prepare(next.store));
    graph.activate_prepared(next.store);
    assert(modal.prepare(next.store));
    modal.activate_prepared(next.store);
    modal.loop();
    modal.loop();
    assert(!port.view() && arena.live.size() == baseline && lv_live_bytes == lv_baseline);
    modal.stop();
    modal.loop();
  }
  graph.retire_active();
}
}  // namespace

int main() {
  setenv("TZ", "EST5EDT,M3.2.0,M11.1.0", 1);
  tzset();
  lv_init();
  auto* display = lv_display_create(480, 480);
  assert(display);
  lv_timer_pause(lv_display_get_refr_timer(display));
  presence_panel();
  lv_display_delete(display);
  lv_deinit();
  assert(lv_live_bytes == 0);
  std::puts("page_combined_presence_modal_test passed");
  return 0;
}

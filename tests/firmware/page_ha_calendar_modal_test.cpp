// Native Calendar events panel: the production port and shared panel UI with
// real LVGL, a real PageHaCalendarRuntime and a doubled HA transport/shell.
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
#include "page_ha_calendar_runtime.h"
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
constexpr uint32_t DEFAULT_ACCENT_COLOR = 0xFF8C00;
#define ESP_LOGW(...) ((void)0)
void apply_width_compensation(lv_obj_t*, int) {}
struct Coordinator {
  bool inside = false;
  bool dispatching() const { return inside; }
} coordinator;
auto& ha_read_coordinator() { return coordinator; }
static bool enough_heap = true;
bool ha_internal_heap_available(const char*, size_t = 0, size_t = 0) { return enough_heap; }
constexpr size_t HA_CALENDAR_MODAL_INTERNAL_FREE_MIN_BYTES = 24 * 1024;
constexpr size_t HA_CALENDAR_MODAL_INTERNAL_LARGEST_MIN_BYTES = 8 * 1024;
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
  assert(kind == ControlModalKind::HA_CALENDAR && icon && close);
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
        modal_service.clear_active(ControlModalKind::HA_CALENDAR);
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

#include "ha_calendar_modal_ui.h"
#include "page_ha_calendar_modal.h"

namespace {
constexpr int64_t T = 1800000000;  // 2027-01-15 08:00:00 UTC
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
struct Transport : PageHaCalendarRequests {
  void* owner = nullptr;
  PageHaCalendarToken token;
  Receive receive = nullptr;
  bool online = true;
  uint32_t clock = 100, connection = 1;
  int64_t wall = T;
  size_t starts = 0;
  bool connected() const override { return online; }
  uint32_t connection_generation() const override { return connection; }
  uint32_t now_ms() const override { return clock; }
  int64_t epoch() const override { return wall; }
  bool start(void* o, PageHaCalendarToken t, std::string_view, Receive r) override {
    owner = o;
    token = t;
    receive = r;
    ++starts;
    return true;
  }
  void cancel(void*, PageHaCalendarToken) override { receive = nullptr; }
  bool pending() const { return receive != nullptr; }
  void reply(const std::string& payload, bool success = true) {
    auto callback = receive;
    receive = nullptr;
    assert(callback);
    callback(owner, token, payload, success);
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
std::string line(int64_t start, int64_t end, const char* title) {
  return std::to_string(start) + "|" + std::to_string(end) + "|" + title + "\n";
}
void click(lv_obj_t* button) {
  lv_obj_send_event(button, LV_EVENT_PRESSED, nullptr);
  lv_obj_send_event(button, LV_EVENT_RELEASED, nullptr);
  lv_obj_send_event(button, LV_EVENT_CLICKED, nullptr);
}
const char* text(lv_obj_t* label) { return lv_label_get_text(label); }
bool is(lv_obj_t* label, const char* expected) { return std::strcmp(text(label), expected) == 0; }
// Rows and dividers alternate in the list; return the row objects only.
std::vector<lv_obj_t*> rows(const HaCalendarModalView& view) {
  std::vector<lv_obj_t*> out;
  for (uint32_t i = 0; i < lv_obj_get_child_count(view.list); ++i) {
    auto* child = lv_obj_get_child(view.list, i);
    if (lv_obj_get_child_count(child) > 0) out.push_back(child);
  }
  return out;
}
const char* status(const HaCalendarModalView& view) {
  return view.status_lbl && !lv_obj_has_flag(view.status_lbl, LV_OBJ_FLAG_HIDDEN) ? text(view.status_lbl) : nullptr;
}
uint32_t color(lv_obj_t* label) { return lv_color_to_u32(lv_obj_get_style_text_color(label, LV_PART_MAIN)) & 0xFFFFFF; }

void pure_helpers() {
  PageHaCalendarSnapshot snapshot;
  snapshot.now = T;
  snapshot.connected = true;
  assert(std::strcmp(page_ha_calendar_modal_status(snapshot, 0), "Loading") == 0);
  snapshot.failed = true;
  assert(std::strcmp(page_ha_calendar_modal_status(snapshot, 0), "Could not load") == 0);
  snapshot.connected = false;
  assert(std::strcmp(page_ha_calendar_modal_status(snapshot, 0), "Waiting for Home Assistant") == 0);
  snapshot.connected = true;
  snapshot.now = 0;  // the clock has not synchronised yet
  snapshot.failed = false;
  assert(std::strcmp(page_ha_calendar_modal_status(snapshot, 0), "Waiting for Home Assistant") == 0);
  snapshot.now = T;
  snapshot.fetch_done = true;
  assert(page_ha_calendar_modal_status(snapshot, 0) == nullptr);  // "No more events today"
  snapshot.failed = true;
  assert(std::strcmp(page_ha_calendar_modal_status(snapshot, 0), "Could not load") == 0);
  snapshot.connected = false;
  assert(page_ha_calendar_modal_status(snapshot, 2) == nullptr);  // cached rows win offline
  ha_calendar::Event events[4]{};
  const int64_t ends[] = {T - 60, T + 60, T, T + 1};
  for (int i = 0; i < 4; ++i) {
    events[i].start = static_cast<time_t>(T - 600 + i);
    events[i].end = static_cast<time_t>(ends[i]);
  }
  assert(page_ha_calendar_modal_upcoming(events, 4, T) == 2);
  assert(events[0].start == T - 599 && events[1].start == T - 597);
  assert(page_ha_calendar_modal_upcoming(events, 2, 0) == 2);  // no clock: keep everything
  char buffer[HA_CALENDAR_TIME_DISPLAY_MAX_LEN];
  ha_calendar_modal_event_time(buffer, sizeof(buffer), static_cast<time_t>(T + 13 * 3600), false);
  assert(std::strcmp(buffer, "21:00") == 0);
  ha_calendar_modal_event_time(buffer, sizeof(buffer), static_cast<time_t>(T + 13 * 3600), true);
  assert(std::strcmp(buffer, "9:00") == 0);
  assert(ha_calendar_modal_title("Work", 1) == "Work \xc2\xb7 Today");
  assert(ha_calendar_modal_title("Work", 2) == "Today");
}

struct Settings {
  bool allowed = true;
  PageModalToken styled{};
  ParsedCfg config;
};

void events_panel() {
  Fixture fixture({"calendar.work;Work;;;;;ha_calendar;;",
                   "calendar.work,calendar.home;;;;;;ha_calendar;;modal_layout=column,urgent_minutes=10",
                   "sensor.x;;;;;;sensor;;", "calendar.missing;;;;;;sensor;;"});
  Arena arena;
  Transport transport;
  PageHaCalendarRuntime calendars(arena, transport);
  assert(calendars.prepare(fixture.store));
  calendars.activate_prepared(fixture.store);
  Settings settings;
  PageHaCalendarModalStyle style;
  style.owner = &settings;
  style.resolve = [](void* owner, PageModalToken token, const ParsedCfg& config, PageHaCalendarModalStyle& out) {
    auto& s = *static_cast<Settings*>(owner);
    s.styled = token;
    s.config = config;
    out.label_font = out.small_font = out.tiny_font = out.chrome_icon_font = &lv_font_montserrat_14;
    out.accent_color = 0x2196F3;
    out.radius = 7;
    return s.allowed;
  };
  {
    PageHaCalendarModalPort port(arena, calendars, style, nullptr, [](void*, PageBindingToken) { return true; });
    auto router = modal_test_router<ControlModalKind::HA_CALENDAR>(port);
    PageModalRuntime modal(router);
    assert(port.install(modal));
    assert(modal.prepare(fixture.store));
    modal.activate_prepared(fixture.store);
    const auto baseline = arena.live.size();

    // Only Calendar cards the runtime polls are admitted.
    assert(!modal.request_card({17, 2}) && !modal.request_card({17, 3}));
    assert(modal.card_kind({17, 0}) == ControlModalKind::HA_CALENDAR);

    // Opening before the first poll: cached nothing, so "Loading".
    assert(modal.request_card({17, 0}));
    modal.loop();
    const auto* view = port.view();
    assert(view && view->overlay && settings.styled.card == 0 && settings.config.entity == "calendar.work");
    assert(shell_radius == 7 && clock_label == "Work");
    assert(is(view->title_lbl, "Work \xc2\xb7 Today"));
    assert(status(*view) && std::strcmp(status(*view), "Loading") == 0 && rows(*view).empty());

    // Opening asked for fresh events: the poll starts once the runtime is ready.
    transport.clock += PageHaCalendarRuntime::READY_DELAY_MS;
    calendars.loop();
    assert(transport.pending());
    // Running, imminent (5 min default), later, and an event that has ended.
    transport.reply(line(T - 600, T + 1200, "Standup") + line(T + 180, T + 1800, "Review") +
                    line(T + 3 * 3600 + 660, T + 4 * 3600, "") + line(T - 3600, T - 1800, "Gone"));
    modal.loop();
    auto shown = rows(*view);
    assert(shown.size() == 3 && status(*view) == nullptr);
    // Compact rows: title, then [time range][countdown].
    auto* title0 = lv_obj_get_child(shown[0], 0);
    auto* meta0 = lv_obj_get_child(shown[0], 1);
    assert(is(title0, "Standup") && is(lv_obj_get_child(meta0, 0), "7:50 \xe2\x80\x93 8:20") &&
           is(lv_obj_get_child(meta0, 1), "Now"));
    assert(color(title0) == 0x2196F3 && lv_obj_get_style_bg_opa(shown[0], LV_PART_MAIN) == LV_OPA_20);
    auto* title1 = lv_obj_get_child(shown[1], 0);
    assert(is(title1, "Review") && is(lv_obj_get_child(lv_obj_get_child(shown[1], 1), 1), "In 3 min"));
    assert(color(title1) == 0x2196F3 && lv_obj_get_style_bg_opa(shown[1], LV_PART_MAIN) == LV_OPA_TRANSP);
    auto* title2 = lv_obj_get_child(shown[2], 0);
    assert(is(title2, "(untitled)") && is(lv_obj_get_child(lv_obj_get_child(shown[2], 1), 1), "In 3h 11m"));
    assert(color(title2) != 0x2196F3);

    // The 30 s tick re-renders countdowns without HA traffic; 12h follows the clock setting.
    transport.wall += 60;
    calendars.loop();
    ha_calendar_set_use_12h(true);
    modal.loop();
    shown = rows(*view);
    assert(is(lv_obj_get_child(lv_obj_get_child(shown[1], 1), 1), "In 2 min"));
    assert(is(lv_obj_get_child(lv_obj_get_child(shown[0], 1), 0), "7:50 \xe2\x80\x93 8:20"));
    ha_calendar_set_use_12h(false);

    // Offline keeps showing cached rows.
    transport.online = false;
    calendars.loop();
    modal.loop();
    assert(rows(*view).size() == 3 && status(*view) == nullptr);
    transport.online = true;
    calendars.loop();

    // Closing returns every allocation.
    click(close_button);
    modal.loop();
    assert(!port.view() && arena.live.size() == baseline && clock_label.empty());
    assert(control_modal_active().kind == ControlModalKind::NONE);
    // LVGL keeps the top layer's child table after its first child; measure from here.
    const auto lv_baseline = lv_live_bytes;

    // Column layout, merged calendars and a 10 minute urgency window.
    settings.config = {};
    assert(modal.request_card({17, 1}));
    modal.loop();
    view = port.view();
    assert(view && is(view->title_lbl, "Today") && clock_label == "Calendar");
    // calendar.home has not answered yet, but calendar.work's events show.
    shown = rows(*view);
    assert(shown.size() == 3);
    // Column rows: [start/end][accent bar][title/countdown].
    auto* times = lv_obj_get_child(shown[1], 0);
    auto* info = lv_obj_get_child(shown[1], 2);
    assert(is(lv_obj_get_child(times, 0), "8:03") && is(lv_obj_get_child(times, 1), "8:30"));
    assert(is(lv_obj_get_child(info, 0), "Review") && is(lv_obj_get_child(info, 1), "In 2 min"));
    assert(lv_color_to_u32(lv_obj_get_style_bg_color(lv_obj_get_child(shown[1], 1), LV_PART_MAIN)) % 0x1000000 ==
           0x2196F3);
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
    Fixture next({"calendar.other;;;;;;ha_calendar;;"}, 18);
    assert(calendars.prepare(next.store));
    calendars.activate_prepared(next.store);
    modal.loop();
    modal.loop();
    assert(!port.view() && arena.live.size() == baseline && lv_live_bytes == lv_baseline);
    modal.stop();
    modal.loop();
  }
  calendars.retire_active();
  calendars.loop();
  assert(arena.live.empty());
}

void status_lines() {
  Fixture fixture({"calendar.work;;;;;;ha_calendar;;"});
  Arena arena;
  Transport transport;
  PageHaCalendarRuntime calendars(arena, transport);
  assert(calendars.prepare(fixture.store));
  calendars.activate_prepared(fixture.store);
  PageHaCalendarModalStyle style;
  style.resolve = [](void*, PageModalToken, const ParsedCfg&, PageHaCalendarModalStyle& out) {
    out.label_font = out.icon_font = &lv_font_montserrat_14;
    return true;
  };
  {
    PageHaCalendarModalPort port(arena, calendars, style, nullptr, [](void*, PageBindingToken) { return true; });
    auto router = modal_test_router<ControlModalKind::HA_CALENDAR>(port);
    PageModalRuntime modal(router);
    assert(port.install(modal));
    assert(modal.prepare(fixture.store));
    modal.activate_prepared(fixture.store);
    // Offline and never loaded: the panel still opens and says why it is empty.
    transport.online = false;
    calendars.loop();
    assert(modal.request_card({17, 0}));
    modal.loop();
    const auto* view = port.view();
    assert(view && std::strcmp(status(*view), "Waiting for Home Assistant") == 0);
    assert(is(view->title_lbl, "Calendar \xc2\xb7 Today"));
    // Reconnect: loading, then a failed poll.
    transport.online = true;
    transport.connection = 2;
    calendars.loop();
    modal.loop();
    assert(std::strcmp(status(*view), "Loading") == 0);
    transport.clock += PageHaCalendarRuntime::READY_DELAY_MS;
    calendars.loop();
    transport.reply({}, false);
    modal.loop();
    assert(std::strcmp(status(*view), "Could not load") == 0 && rows(*view).empty());
    // The retry succeeds with nothing left today.
    transport.clock += PageHaCalendarRuntime::RETRY_MS;
    calendars.loop();
    transport.reply("");
    modal.loop();
    assert(std::strcmp(status(*view), "No more events today") == 0 && rows(*view).empty());
    click(close_button);
    modal.loop();
    assert(!port.view());
    modal.stop();
    modal.loop();
  }
  calendars.retire_active();
  calendars.loop();
  assert(arena.live.empty());
}
}  // namespace

int main() {
  setenv("TZ", "UTC0", 1);
  tzset();
  lv_init();
  auto* display = lv_display_create(480, 480);
  assert(display);
  lv_timer_pause(lv_display_get_refr_timer(display));
  pure_helpers();
  events_panel();
  status_lines();
  lv_display_delete(display);
  lv_deinit();
  assert(lv_live_bytes == 0);
  std::puts("page_ha_calendar_modal_test passed");
  return 0;
}

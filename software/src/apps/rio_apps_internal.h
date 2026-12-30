#pragma once
// Private view types and shared rendering primitives. No application state ownership.
#include "rio_ui_i18n.h"
#include "rio_version.h"
#include "rio_theme.h"
#include "rio_local_music.h"
#include "rio_ui.h"
#include "rio_launcher.h"
#include "rio_launcher_icons.h"
#include "../assets/rio_font_cjk.h"
#include "rio_fitness_ui.h"
#include "rio_app_digits.h"
#include <cstdio>
#include <cstring>
#include <ctime>
#include <new>
#include <algorithm>
#include <cstdlib>
#include <cmath>
LV_FONT_DECLARE(rio_google_sans_16)
LV_FONT_DECLARE(rio_google_sans_18)
LV_FONT_DECLARE(rio_google_sans_20)
LV_FONT_DECLARE(rio_google_sans_bold_26)
LV_FONT_DECLARE(rio_google_sans_42)

namespace rio_apps_detail {
constexpr uint32_t BG = 0x000000, CARD = 0x1C1D21, TEXT = 0xF6F3F8, MUTED = 0xA5A2AA, BLUE = 0xADC6F9,
                   ON_BLUE = 0x112A4B, YELLOW = 0xFFD17D, PINK = 0xF59A9E, GREEN = 0xAED8B0,
                   PURPLE = 0xC9B9EF, TEAL = 0xA2D9D1;
constexpr uint32_t enc(RioApp app, unsigned op) { return (uint32_t(app) << 16) | op; }
struct Binding {
    RioCallbacks cb{};
    RioAction action{};
    uint32_t value{};
};
struct AppView {
    lv_obj_t *view = nullptr;
    lv_obj_t *main = nullptr;
    lv_obj_t *scroll = nullptr;
    lv_obj_t *title = nullptr;
    lv_obj_t *clock = nullptr;
    lv_obj_t *primary = nullptr;
    lv_obj_t *secondary = nullptr;
    lv_obj_t *detail = nullptr;
    lv_obj_t *action_text = nullptr;
    lv_obj_t *arc = nullptr;
    lv_obj_t *plus = nullptr;
    lv_obj_t *minus = nullptr;
    lv_obj_t *reset = nullptr;
    lv_obj_t *art[10]{};
    float sand = 1.f;
    lv_obj_t *gallery[6]{};
    int gallery_n = 0, gallery_group = 0;
    uint8_t gallery_ids[6]{};
    lv_obj_t *zones[3]{};
    lv_obj_t *calendar = nullptr;
    int calendar_day = -1;
    RioCallbacks cb{};
    RioDeviceProfile profile = RIO_PROFILE_REFERENCE;
    RioPage page = RIO_HOME;
    RioApp app = RIO_APP_ABOUT;
    Binding binding[40]{};
    size_t used = 0;
    uint32_t timer_max = 0;
    uint8_t focus = 0xff;
    lv_obj_t *notification_cta[8]{};
    lv_obj_t *service_rows[8]{}, *service_titles[8]{}, *service_bodies[8]{}, *service_meta[8]{};
    size_t service_bindings[8]{};
    lv_obj_t *service_status = nullptr;
    lv_obj_t *service_end = nullptr;
    lv_obj_t *service_controls[5]{};
    bool service_layout = false, agenda = false;
    lv_obj_t *utility[6]{};
};
struct Btn {
    lv_obj_t *o;
    lv_obj_t *t;
};
struct Item {
    RioApp app;
    const char *name;
    const char *hint;
    const char *icon;
    uint32_t color;
};
const Item items[] = {
    {RIO_APP_CLOCK, "Clock", "time and date", LV_SYMBOL_REFRESH, BLUE},
    {RIO_APP_MUSIC, "Music", "phone playback", LV_SYMBOL_AUDIO, PINK},
    {RIO_APP_CALENDAR, "Calendar", "month and date", LV_SYMBOL_LIST, BLUE},
    {RIO_APP_WEATHER, "Weather", "connect a provider", LV_SYMBOL_TINT, TEAL},
    {RIO_APP_ALARM, "Alarm", "daily local time", LV_SYMBOL_BELL, YELLOW},
    {RIO_APP_TIMER, "Timer", "countdown", LV_SYMBOL_REFRESH, YELLOW},
    {RIO_APP_STOPWATCH, "Stopwatch", "elapsed time", LV_SYMBOL_PLAY, BLUE},
    {RIO_APP_SETTINGS, "Settings", "sound and preferences", LV_SYMBOL_SETTINGS, YELLOW},
    {RIO_APP_BATTERY, "Battery", "power status", LV_SYMBOL_BATTERY_FULL, GREEN},
    {RIO_APP_WORLD_CLOCK, "World clock", "UTC and local times", LV_SYMBOL_GPS, PURPLE},
    {RIO_APP_NOTIFICATIONS, "Notifications", "pair your phone", LV_SYMBOL_ENVELOPE, BLUE},
    {RIO_APP_LEVEL, "Level", "sensor required", LV_SYMBOL_MINUS, GREEN},
    {RIO_APP_NOISE, "Noise", "sensor required", LV_SYMBOL_VOLUME_MAX, PINK},
    {RIO_APP_CAMERA, "Camera", "phone remote", LV_SYMBOL_IMAGE, PURPLE},
    {RIO_APP_ABOUT, "About", "RiOS watch", LV_SYMBOL_LIST, TEAL},
    {RIO_APP_CALCULATOR, "Calculator", "local arithmetic", LV_SYMBOL_PLUS, PURPLE},
    {RIO_APP_FLASHLIGHT, "Flashlight", "white screen light", LV_SYMBOL_TINT, YELLOW},
    {RIO_APP_CONTROLS, "Quick controls", "display and sound", LV_SYMBOL_SETTINGS, BLUE},
    {RIO_APP_HEALTH, "Health", "sensor data", LV_SYMBOL_PLUS, GREEN},
    {RIO_APP_FILES, "Files", "resource explorer", LV_SYMBOL_DIRECTORY, TEAL},
    {RIO_APP_WORKOUT, "Workout", "GPS or indoor session", LV_SYMBOL_PLAY, GREEN},
    {RIO_APP_HEALTH_HISTORY, "Health history", "local sensor records", LV_SYMBOL_LIST, TEAL},
    {RIO_APP_MINI_APPS, "Mini apps", "owner signed", LV_SYMBOL_LIST, TEAL},
    {RIO_APP_PHONE, "Phone", "paired call controls", LV_SYMBOL_CALL, GREEN},
    {RIO_APP_LOCAL_MUSIC, "On watch", "local playlist", LV_SYMBOL_AUDIO, PINK},
    {RIO_APP_CONNECTORS, "Connectors", "owner-approved services", LV_SYMBOL_LIST, TEAL},
    {RIO_APP_SKILLS, "Skills", "owner-selected guidance", LV_SYMBOL_LIST, PURPLE},
    {RIO_APP_AUTOMATIONS, "Automations", "schedules & hooks", LV_SYMBOL_REFRESH, TEAL}};

const lv_font_t *latin_font(unsigned px);
const lv_font_t *font(unsigned px);
void plain(lv_obj_t *o, uint32_t col = BG, lv_opa_t opa = LV_OPA_COVER, int radius = 0);
lv_obj_t *box(lv_obj_t *p, int x, int y, int w, int h, uint32_t col = BG, int r = 0);
lv_obj_t *label(lv_obj_t *p, const char *txt, int x, int y, int w, unsigned size, uint32_t col = TEXT,
                lv_text_align_t align = LV_TEXT_ALIGN_CENTER);
void text(lv_obj_t *o, const char *s);
void click(lv_event_t *e);
void bind(AppView *a, lv_obj_t *o, RioAction act, uint32_t val = 0);
Btn button(AppView *a, lv_obj_t *p, const char *name, int x, int y, int w, int h, RioAction act,
           uint32_t v = 0, bool primary = false);
Btn app_btn(AppView *a, const char *name, int x, int y, int w, int h, unsigned op, bool primary = false);
void hcenter(lv_obj_t *o);
void header(AppView *a, const RioModel *m, const char *name);
void numeral(lv_obj_t *o, const char *value);
void digits(AppView *a, const char *value, int y = 143, uint32_t col = TEXT);
const Item *item_for(RioApp id);
void gallery_focus(AppView *a, uint8_t id);
void gallery_swipe(lv_event_t *e);
void gallery(AppView *a, const RioModel *m);
bool valid_time(const RioModel *m, std::time_t &now, std::tm &local);
const char *notice_time(const RioModel *m, const char *raw, char *out, size_t cap);
void show_pair(AppView *a, const char *icon, const char *title, const char *explain, const char *footer);
void level_ring(AppView *a, uint32_t col, int value, int maximum);
lv_obj_t *dial(lv_obj_t *p, int diameter, int width, uint32_t color, int start = 0, int end = 360,
               bool progress = false);
lv_obj_t *stroke(lv_obj_t *p, const lv_point_precise_t *points, size_t n, uint32_t col, int width = 2);
void disk(lv_obj_t *p, int x, int y, int d);
void sand_draw(lv_event_t *e);
void timer_glass(AppView *a);
const char *app_name(RioApp app);
void data_scroll(AppView *a, int y, int h);
void data_rows(AppView *a, bool music);
void show_row(AppView *a, unsigned i, bool visible, uint32_t id, bool clickable);
bool available(RioServiceNumber x);
bool current_or_stale(RioServiceNumber x);
void control_enabled(lv_obj_t *o, bool enabled);
void detail(AppView *a, const RioModel *m);
void clear_fields(AppView *a);
void build(AppView *a, const RioModel *m);
void update_primary_binding(AppView *a, bool ringing);
void update(AppView *a, const RioModel *m);
void destroy(lv_event_t *e);
}

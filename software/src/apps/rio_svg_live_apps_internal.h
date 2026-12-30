#pragma once
// Private view types and shared rendering primitives. No application state ownership.
#include "rio_ui_i18n.h"
#include "rio_svg_live_apps.h"
#include "rio_app.h"
#include "rio_local_music.h"
#include "../assets/rio_font_cjk.h"
#include <cstdio>
#include <cstring>
#include <cmath>
#include <algorithm>
#include <new>
#include <vector>
LV_FONT_DECLARE(rio_google_sans_14)
LV_FONT_DECLARE(rio_google_sans_16)
LV_FONT_DECLARE(rio_google_sans_18)
LV_FONT_DECLARE(rio_google_sans_20)
LV_FONT_DECLARE(rio_google_sans_42)
LV_FONT_DECLARE(rio_google_sans_bold_16)
LV_FONT_DECLARE(rio_google_sans_bold_26)
namespace rio_svg_live_apps {
using namespace rio_svg_native;
const uint32_t ink = 0xE8E7ED, sub = 0x9A9CA6, dim = 0x6E707A, blue = 0xA8C7FA, mint = 0xA4DCC5,
               amber = 0xFFD39C, yellow = 0xFDD663, lilac = 0xD4B9F8, red = 0xF28B82, green = 0x9FE6B8,
               pink = 0xF2B8D0, cyan = 0x8FD8E8, card = 0x16171C;
enum Cmd : unsigned {
    BACK = 1000,
    TOGGLE = 1001,
    MINUS,
    PLUS,
    RESET,
    LAP,
    PREV,
    NEXT,
    TYPE,
    SOURCE,
    HISTORY,
    ANSWER,
    HANGUP,
    VOL_DOWN,
    VOL_UP
};
struct Binding {
    struct View *v;
    unsigned cmd;
};
struct View {
    rio_svg_native::View *scene = nullptr;
    lv_obj_t *layer = nullptr;
    RioCallbacks cb{};
    RioModel m{};
    unsigned id = 0;
    lv_obj_t *primary = nullptr, *detail = nullptr, *caption = nullptr, *extra = nullptr, *alt = nullptr,
             *ring = nullptr, *visual = nullptr, *ctrl[5]{}, *ct[5]{}, *metric[3]{}, *forecast[5]{},
             *forecast_time[5]{}, *rings[5]{}, *rim_event[RIO_MAX_EVENTS]{}, *agenda[RIO_MAX_EVENTS]{},
             *route[RIO_FITNESS_POINTS]{};
    lv_point_precise_t route_points[RIO_FITNESS_POINTS][2]{};
    lv_obj_t *bubble = nullptr;
    Binding bindings[16]{};
    unsigned binding_count = 0;
    uint8_t battery_history[16]{};
    unsigned history_count = 0;
    uint32_t history_tick = 0;
    float fraction = 0;
};
static const lv_point_precise_t hourglass[] = {{2, 2},   {142, 2},  {74, 111}, {74, 118}, {142, 229},
                                               {2, 229}, {70, 118}, {70, 111}, {2, 2}};

void plain(lv_obj_t *o);
void vis(lv_obj_t *o, bool on);
void move(lv_obj_t *o, int x, int y, int w, int h);
const lv_font_t *font(int sz);
lv_obj_t *box(lv_obj_t *p, int x, int y, int w, int h, uint32_t c, int r = 22);
lv_obj_t *label(lv_obj_t *p, int x, int y, int w, int sz, uint32_t c, const char *s,
                       lv_text_align_t align = LV_TEXT_ALIGN_CENTER);
void txt(lv_obj_t *o, const char *s);
void send(View *v, RioAction a, uint32_t val = 0);
void op(View *v, unsigned op);
void handle(View *v, unsigned c);
void event(lv_event_t *e);
lv_obj_t *button(View *v, int x, int y, int w, int h, const char *t, unsigned cmd, uint32_t bg = card,
                        uint32_t fg = ink, lv_obj_t **out = nullptr);
void ctl(View *v, unsigned i, int x, int y, int w, int h, const char *t, unsigned cmd,
                uint32_t bg = card, uint32_t fg = ink);
void enable(lv_obj_t *o, bool yes);
lv_obj_t *arc(lv_obj_t *p, int d, int wid, uint32_t color, int range = 100);
void title(View *v, const char *s);
bool number(const RioServiceNumber &n);
void fmt_time(char *out, size_t n, uint32_t seconds);
int local_min(int64_t utc, int offset);
void time_format(char *out, size_t n, int64_t utc, int offset);
void sand_draw(lv_event_t *e);
void destroy(lv_event_t *e);
}

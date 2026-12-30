// Native view implementation, separated by responsibility.
#include "rio_svg_live_apps_internal.h"

namespace rio_svg_live_apps {
unsigned screen(const RioModel &m) {
    if (m.page != RIO_APP_DETAIL && m.page != RIO_MUSIC)
        return screen_count;
    if (m.device_profile == RIO_PROFILE_WAVESHARE_146 && m.app == RIO_APP_CALENDAR)
        return screen_count;
    const char *id = nullptr;
    switch (m.app) {
    case RIO_APP_CALENDAR:
        id = "3-island-apps/09-calendar-halo";
        break;
    case RIO_APP_TIMER:
        id = "3-island-apps/10-timer-hourglass";
        break;
    case RIO_APP_ALARM:
        id = "3-island-apps/11-alarm-sunrise";
        break;
    case RIO_APP_STOPWATCH:
        id = "3-island-apps/12-stopwatch-rings";
        break;
    case RIO_APP_WEATHER:
        id = "3-island-apps/13-weather-sunpath";
        break;
    case RIO_APP_MUSIC:
    case RIO_APP_LOCAL_MUSIC:
        id = "3-island-apps/14-music-vinyl";
        break;
    case RIO_APP_HEALTH:
        id = "3-island-apps/15-heart-pulse-bezel";
        break;
    case RIO_APP_PHONE:
        id = m.watch_services.phone.state == RIO_CALL_RINGING ? "3-island-apps/06-call-expanded"
                                                              : "3-island-apps/16-call-voice-ring";
        break;
    case RIO_APP_WORKOUT:
        id = "3-island-apps/17-workout-route";
        break;
    case RIO_APP_BATTERY:
        id = "3-island-apps/20-battery";
        break;
    case RIO_APP_WORLD_CLOCK:
        id = "4-onboarding/18-world-daynight";
        break;
    case RIO_APP_NOISE:
        id = "4-onboarding/19-noise-ripples";
        break;
    case RIO_APP_LEVEL:
        id = "4-onboarding/20-level-liquid";
        break;
    default:
        break;
    }
    return id ? find_screen(id) : screen_count;
}

View *create(rio_svg_native::View *scene, unsigned id, const RioModel &m, RioCallbacks cb) {
    auto *v = new (std::nothrow) View;
    if (!v)
        return nullptr;
    v->scene = scene;
    v->id = id;
    v->m = m;
    v->cb = cb;
    auto *root_ = root(scene);
    const auto &s = screens[id];
    // Source fixtures are NEVER used as live numeric or device state. Retain only
    // non-data artwork for sunrise and vinyl; everything else is reconstructed from actual services.
    for (unsigned i = 0; i < s.count; i++) {
        const auto &n = s.nodes[i];
        bool keep = n.kind == LABEL && n.slot && !strcmp(n.slot, "time");
        if (m.app == RIO_APP_ALARM && n.kind == ART && i <= 8)
            keep = true;
        if ((m.app == RIO_APP_MUSIC || m.app == RIO_APP_LOCAL_MUSIC) && n.kind != LABEL && i >= 1 && i <= 18)
            keep = true;
        vis(node(scene, i), keep);
    }
    v->layer = lv_obj_create(root_);
    plain(v->layer);
    move(v->layer, 0, 0, 466, 466);
    lv_obj_set_style_bg_opa(v->layer, 0, 0);
    lv_obj_add_event_cb(v->layer, destroy, LV_EVENT_DELETE, v);
    switch (m.app) {
    case RIO_APP_TIMER: {
        auto *o = lv_line_create(v->layer);
        plain(o);
        lv_line_set_points(o, hourglass, 9);
        lv_obj_set_pos(o, 160, 84);
        lv_obj_set_style_line_width(o, 2, 0);
        lv_obj_set_style_line_color(o, lv_color_hex(0x41434A), 0);
        v->visual = lv_obj_create(v->layer);
        plain(v->visual);
        move(v->visual, 160, 86, 145, 230);
        lv_obj_set_style_bg_opa(v->visual, 0, 0);
        lv_obj_add_event_cb(v->visual, sand_draw, LV_EVENT_DRAW_MAIN, v);
        v->primary = label(v->layer, 100, 324, 266, 42, ink, "--:--");
        v->detail = label(v->layer, 70, 378, 326, 14, sub, "Timer");
        ctl(v, 0, 112, 400, 62, 34, "-1", MINUS);
        ctl(v, 1, 180, 396, 106, 40, "Start", TOGGLE, blue, 0x102436);
        ctl(v, 2, 292, 400, 62, 34, "+1", PLUS);
        if (m.device_profile == RIO_PROFILE_WAVESHARE_146)
            ctl(v, 3, 324, 72, 64, 30, "Reset", RESET);
        break;
    }
    case RIO_APP_ALARM:
        v->primary = label(v->layer, 80, 83, 306, 42, ink, "--:--");
        v->detail = label(v->layer, 70, 154, 326, 14, sub, "Daily alarm");
        ctl(v, 0, 98, 340, 74, 44, "-5 min", MINUS);
        ctl(v, 1, 179, 335, 108, 52, "Enable", TOGGLE, amber, 0x322209);
        ctl(v, 2, 294, 340, 74, 44, "+5 min", PLUS);
        break;
    case RIO_APP_STOPWATCH: {
        uint32_t colors[] = {green, blue, red, lilac, 0xF1F1F4};
        for (int i = 0; i < 5; i++)
            v->rings[i] = arc(v->layer, 436 - i * 39, 9, colors[i], 3600);
        v->primary = label(v->layer, 95, 179, 276, 42, ink, "00:00");
        v->detail = label(v->layer, 90, 247, 286, 14, sub, "Stopwatch");
        ctl(v, 0, 171, 288, 55, 55, "Lap", LAP);
        ctl(v, 1, 239, 288, 55, 55, "Start", TOGGLE, red, 0x3C1616);
        ctl(v, 2, 183, 355, 100, 36, "Reset", RESET);
        break;
    }
    case RIO_APP_CALENDAR: {
        const uint32_t colors[] = {blue, mint, red, lilac};
        for (unsigned i = 0; i < RIO_MAX_EVENTS; i++)
            v->rim_event[i] = arc(v->layer, 438, 12, colors[i], 1440);
        v->detail = label(v->layer, 95, 143, 276, 14, red, "Calendar");
        v->primary = label(v->layer, 70, 175, 326, 26, ink, "No events");
        v->caption = label(v->layer, 70, 221, 326, 16, sub, "");
        v->extra = label(v->layer, 70, 260, 326, 14, sub, "");
        for (unsigned i = 0; i < RIO_MAX_EVENTS; i++) {
            v->agenda[i] = label(v->layer, 83, 111 + 48 * i, 300, 16, ink, "", LV_TEXT_ALIGN_LEFT);
            vis(v->agenda[i], false);
        }
        ctl(v, 0, 155, 334, 156, 43, "Agenda", TOGGLE);
        break;
    }
    case RIO_APP_WEATHER:
        v->ring = arc(v->layer, 430, 4, yellow, 1440);
        v->primary = label(v->layer, 70, 132, 326, 42, ink, "--°");
        v->detail = label(v->layer, 65, 206, 336, 16, sub, "Weather");
        v->caption = label(v->layer, 70, 235, 326, 14, dim, "");
        for (int i = 0; i < 5; i++) {
            v->forecast[i] = label(v->layer, 78 + i * 62, 301, 60, 18, ink, "—");
            v->forecast_time[i] = label(v->layer, 78 + i * 62, 325, 60, 14, dim, "");
        }
        ctl(v, 0, 150, 378, 166, 40, "Refresh", TOGGLE);
        break;
    case RIO_APP_LOCAL_MUSIC:
    case RIO_APP_MUSIC:
        v->ring = arc(v->layer, 444, 5, pink, 100);
        v->primary = label(v->layer, 80, 386, 306, 16, ink, "No track");
        v->detail = label(v->layer, 90, 408, 286, 14, sub, "");
        ctl(v, 0, 136, 274, 55, 49, "<", PREV);
        ctl(v, 1, 202, 269, 62, 62, "Play", TOGGLE, 0xE8E7ED, 0x16171C);
        ctl(v, 2, 275, 274, 55, 49, ">", NEXT);
        if (m.app == RIO_APP_LOCAL_MUSIC)
            ctl(v, 3, 189, 337, 88, 32, "Stop", RESET);
        break;
    case RIO_APP_BATTERY:
        v->ring = arc(v->layer, 450, 9, green);
        v->detail = label(v->layer, 90, 101, 286, 18, green, "Battery");
        v->primary = label(v->layer, 80, 144, 306, 42, ink, "—%");
        v->caption = label(v->layer, 70, 216, 326, 14, sub, "");
        v->extra = label(v->layer, 70, 368, 326, 14, dim, "Session history");
        for (int i = 0; i < 16; i++) {
            v->route[i] = box(v->layer, 108 + i * 16, 330, 10, 1, 0x32584B, 3);
            vis(v->route[i], false);
        }
        break;
    case RIO_APP_HEALTH:
        v->ring = arc(v->layer, 432, 4, red, 220);
        label(v->layer, 94, 93, 278, 20, red, "Heart rate");
        v->primary = label(v->layer, 90, 167, 286, 42, ink, "—");
        v->detail = label(v->layer, 75, 233, 316, 16, sub, "BPM");
        v->caption = label(v->layer, 70, 272, 326, 14, sub, "");
        ctl(v, 0, 160, 354, 146, 42, "History", HISTORY);
        break;
    case RIO_APP_NOISE:
        for (int i = 0; i < 5; i++)
            v->rings[i] = arc(v->layer, 400 - i * 32, 2, i < 2 ? yellow : green, 160);
        v->primary = label(v->layer, 90, 188, 286, 42, ink, "—");
        v->detail = label(v->layer, 80, 245, 306, 16, green, "dBFS");
        v->caption = label(v->layer, 75, 280, 316, 14, sub, "Digital level");
        break;
    case RIO_APP_LEVEL: {
        v->visual = box(v->layer, 0, 233, 466, 233, 0x304A54, 0);
        v->bubble = box(v->layer, 217, 217, 32, 32, cyan, 16);
        auto *target = arc(v->layer, 62, 1, sub, 360);
        lv_arc_set_value(target, 360);
        lv_obj_align(target, LV_ALIGN_CENTER, 0, 0);
        v->primary = label(v->layer, 80, 115, 306, 42, ink, "—°");
        v->detail = label(v->layer, 70, 179, 326, 14, sub, "Accelerometer");
        break;
    }
    case RIO_APP_WORLD_CLOCK: {
        v->ring = arc(v->layer, 444, 35, 0x4F566E, 1440);
        v->primary = label(v->layer, 80, 153, 306, 42, ink, "--:--");
        v->detail = label(v->layer, 70, 219, 326, 18, sub, "Local time");
        v->caption = label(v->layer, 70, 257, 326, 14, sub, "");
        v->extra = label(v->layer, 70, 293, 326, 14, sub, "");
        break;
    }
    case RIO_APP_WORKOUT: {
        v->ring = arc(v->layer, 448, 8, green, 100);
        v->primary = label(v->layer, 75, 59, 316, 42, ink, "— km");
        v->detail = label(v->layer, 70, 115, 326, 14, green, "Workout");
        for (int i = 0; i < 3; i++)
            v->metric[i] = label(v->layer, 80 + 104 * i, 308, 98, 20, ink, "—");
        label(v->layer, 80, 336, 98, 14, sub, "Pace");
        label(v->layer, 184, 336, 98, 14, sub, "BPM");
        label(v->layer, 288, 336, 98, 14, sub, "Time");
        for (unsigned i = 0; i < RIO_FITNESS_POINTS; i++) {
            v->route[i] = lv_line_create(v->layer);
            plain(v->route[i]);
            lv_obj_set_style_line_width(v->route[i], 4, 0);
            lv_obj_set_style_line_color(v->route[i], lv_color_hex(green), 0);
            lv_obj_set_style_line_rounded(v->route[i], true, 0);
            vis(v->route[i], false);
        }
        ctl(v, 0, 88, 370, 90, 38, "Mode", TYPE);
        ctl(v, 1, 183, 366, 100, 46, "Start", TOGGLE, mint, 0x142820);
        ctl(v, 2, 289, 370, 89, 38, "GPS", SOURCE);
        ctl(v, 3, 183, 416, 100, 30, "History", HISTORY);
        ctl(v, 4, 289, 370, 89, 38, "End", RESET, red, 0x3C1616);
        break;
    }
    case RIO_APP_PHONE:
        v->primary = label(v->layer, 65, 122, 336, 26, ink, "Phone");
        v->detail = label(v->layer, 65, 175, 336, 16, sub, "Connecting");
        v->caption = label(v->layer, 65, 210, 336, 14, sub, "");
        ctl(v, 0, 133, 248, 82, 64, "Answer", ANSWER, green, 0x143022);
        ctl(v, 1, 251, 248, 82, 64, "End", HANGUP, red, 0x401E1C);
        break;
    default:
        break;
    }
    button(v, 70, 58, 44, 34, "<", BACK, 0x141519, sub);
    // The existing source clock is above all native arcs; on a 412px round
    // display a slim black clock island avoids intersecting the battery/world/stopwatch rims.
    for (unsigned n = 0; n < s.count; n++)
        if (s.nodes[n].kind == LABEL && s.nodes[n].slot && !strcmp(s.nodes[n].slot, "time")) {
            auto *clock = node(scene, n);
            lv_obj_set_style_bg_color(clock, lv_color_black(), 0);
            lv_obj_set_style_bg_opa(clock, m.app == RIO_APP_BATTERY ? LV_OPA_TRANSP : LV_OPA_COVER, 0);
            lv_obj_set_style_radius(clock, 10, 0);
            lv_obj_move_foreground(clock);
            break;
        }
    refresh(v, m);
    return v;
}

}

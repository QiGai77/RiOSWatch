// Native view implementation, separated by responsibility.
#include "rio_apps_internal.h"

namespace rio_apps_detail {
void detail(AppView *a, const RioModel *m) {
    header(a, m, app_name(a->app));
    switch (a->app) {
    case RIO_APP_CLOCK:
        digits(a, m->time, 165, BLUE);
        a->secondary = label(a->main, m->date, 68, 254, 330, 24, TEXT);
        button(a, a->main, "RiOS", 137, 332, 192, 65, RIO_ACT_HOME, 0, true);
        break;
    case RIO_APP_TIMER:
        a->timer_max = std::max<unsigned>(m->timer_seconds, 1);
        level_ring(a, YELLOW, m->timer_seconds, a->timer_max);
        timer_glass(a);
        digits(a, "00:00", 225);
        a->secondary = label(a->main, "Set countdown", 76, 270, 314, 16, MUTED);
        lv_obj_set_y(a->secondary, 274);
        a->minus = app_btn(a, "-1m", 105, 293, 112, 42, 4).o;
        a->plus = app_btn(a, "+1m", 249, 293, 112, 42, 3).o;
        a->action_text = app_btn(a, "Start", 89, 346, 136, 62, 1, true).t;
        a->reset = app_btn(a, "Reset", 241, 346, 136, 62, 2).o;
        break;
    case RIO_APP_STOPWATCH:
        for (int i = 0; i < 4; i++)
            a->art[i] = dial(a->main, 444 - i * 22, 6,
                             i == 0   ? GREEN
                             : i == 1 ? BLUE
                             : i == 2 ? PINK
                                      : PURPLE,
                             8, 352, true);
        digits(a, "00:00", 156);
        a->secondary = label(a->main, "Elapsed time", 68, 250, 330, 20, MUTED);
        a->action_text = app_btn(a, "Start", 89, 340, 136, 64, 1, true).t;
        a->reset = app_btn(a, "Reset", 241, 340, 136, 64, 2).o;
        break;
    case RIO_APP_ALARM: {
        auto *sky = box(a->main, 0, 0, 466, 466, 0x070B1D, 233);
        lv_obj_set_style_bg_grad_color(sky, rio_theme::color(0x59405F), 0);
        lv_obj_set_style_bg_grad_dir(sky, LV_GRAD_DIR_VER, 0);
        lv_obj_set_style_bg_main_stop(sky, 20, 0);
        lv_obj_set_style_bg_grad_stop(sky, 192, 0);
        lv_obj_move_background(sky);
        auto *sun = box(a->main, 196, 219, 74, 74, YELLOW, 37);
        lv_obj_set_style_shadow_color(sun, rio_theme::color(YELLOW), 0);
        lv_obj_set_style_shadow_width(sun, 28, 0);
        lv_obj_set_style_shadow_opa(sun, LV_OPA_50, 0);
        lv_obj_move_background(sun);
        lv_obj_move_background(sky);
        auto *horizon = box(a->main, -50, 269, 566, 300, 0x07090D, 140);
        lv_obj_move_background(horizon);
        lv_obj_move_background(sun);
        lv_obj_move_background(sky);
    }
        digits(a, "07:00", 145);
        a->secondary = label(a->main, "Every day", 68, 197, 330, 20, MUTED);
        a->minus = app_btn(a, "-5m", 103, 280, 118, 58, 4).o;
        a->plus = app_btn(a, "+5m", 245, 280, 118, 58, 3).o;
        a->action_text = app_btn(a, "Enable", 129, 348, 208, 62, 1, true).t;
        break;
    case RIO_APP_MUSIC:
        if (!m->demo) {
            a->service_layout = true;
            a->art[0] = dial(a->main, 446, 5, PINK, 8, 352, true);
            disk(a->main, 94, 110, 78);
            a->primary = label(a->main, "No track", 185, 110, 205, 24, TEXT, LV_TEXT_ALIGN_LEFT);
            lv_label_set_long_mode(a->primary, LV_LABEL_LONG_DOT);
            a->secondary = label(a->main, "Pair your phone", 185, 140, 205, 18, MUTED, LV_TEXT_ALIGN_LEFT);
            lv_label_set_long_mode(a->secondary, LV_LABEL_LONG_DOT);
            a->detail = label(a->main, "", 185, 164, 205, 16, MUTED, LV_TEXT_ALIGN_LEFT);
            a->service_controls[0] =
                button(a, a->main, LV_SYMBOL_PREV, 72, 201, 80, 61, RIO_ACT_TRACK_PREV).o;
            auto play = button(a, a->main, LV_SYMBOL_PLAY, 183, 196, 100, 70, RIO_ACT_PLAY_PAUSE, 0, true);
            a->service_controls[1] = play.o;
            a->action_text = play.t;
            a->service_controls[2] =
                button(a, a->main, LV_SYMBOL_NEXT, 314, 201, 80, 61, RIO_ACT_TRACK_NEXT).o;
            a->service_controls[3] =
                button(a, a->main, LV_SYMBOL_MINUS, 108, 270, 61, 45, RIO_ACT_VOLUME_DOWN).o;
            a->service_controls[4] =
                button(a, a->main, LV_SYMBOL_PLUS, 297, 270, 61, 45, RIO_ACT_VOLUME_UP).o;
            a->service_status = label(a->main, "", 173, 280, 120, 16, MUTED);
            data_scroll(a, 325, 111);
            data_rows(a, true);
            break;
        }
        disk(a->main, 184, 111, 98);
        a->primary = label(a->main, "No track", 66, 207, 334, 24);
        lv_label_set_long_mode(a->primary, LV_LABEL_LONG_DOT);
        a->secondary = label(a->main, "Pair your phone", 70, 246, 326, 20, MUTED);
        lv_label_set_long_mode(a->secondary, LV_LABEL_LONG_DOT);
        button(a, a->main, LV_SYMBOL_PREV, 82, 292, 82, 70, RIO_ACT_TRACK_PREV);
        a->action_text = button(a, a->main, LV_SYMBOL_PLAY, 191, 288, 84, 78, RIO_ACT_PLAY_PAUSE, 0, true).t;
        button(a, a->main, LV_SYMBOL_NEXT, 302, 292, 82, 70, RIO_ACT_TRACK_NEXT);
        button(a, a->main, LV_SYMBOL_MINUS, 159, 375, 58, 54, RIO_ACT_VOLUME_DOWN);
        button(a, a->main, LV_SYMBOL_PLUS, 249, 375, 58, 54, RIO_ACT_VOLUME_UP);
        break;
    case RIO_APP_SETTINGS:
        app_btn(a, "Black", 68, 119, 158, 54, 2, !rio_theme::light());
        app_btn(a, "White", 240, 119, 158, 54, 3, rio_theme::light());
        label(a->main, "Button color", 83, 190, 300, 18, MUTED);
        for (unsigned i = 0; i < 6; i++) {
            auto sw =
                app_btn(a, i == rio_theme::accent() ? LV_SYMBOL_OK : "", 58 + 60 * i, 224, 50, 50, 10 + i);
            lv_obj_set_style_bg_color(
                sw.o, lv_color_hex(rio_theme::light() ? rio_theme::daytime[i] : rio_theme::swatches[i]), 0);
            lv_obj_set_style_text_color(sw.t, lv_color_hex(rio_theme::light() ? 0xFFFFFF : 0x112A4B), 0);
        }
        button(a, a->main, LV_SYMBOL_MINUS, 85, 299, 68, 52, RIO_ACT_VOLUME_DOWN);
        a->secondary = label(a->main, "", 154, 312, 158, 20, TEXT);
        button(a, a->main, LV_SYMBOL_PLUS, 313, 299, 68, 52, RIO_ACT_VOLUME_UP);
        a->action_text = app_btn(a, "Mute", 143, 363, 180, 52, 1).t;
        break;
    case RIO_APP_WORKOUT:
    case RIO_APP_HEALTH_HISTORY:
        a->utility[5] = rio_fitness_view_create(a->main, m, a->cb, a->app == RIO_APP_WORKOUT);
        break;
    case RIO_APP_CALCULATOR: {
        a->primary = label(a->main, "0", 70, 99, 246, 42, BLUE, LV_TEXT_ALIGN_RIGHT);
        app_btn(a, "C", 322, 105, 66, 43, RIO_CALC_CLEAR);
        const char *keys[16] = {"7", "8", "9", "/", "4", "5", "6", "x",
                                "1", "2", "3", "-", ".", "0", "=", "+"};
        const unsigned ops[16] = {7,
                                  8,
                                  9,
                                  RIO_CALC_DIV,
                                  4,
                                  5,
                                  6,
                                  RIO_CALC_MUL,
                                  1,
                                  2,
                                  3,
                                  RIO_CALC_SUB,
                                  RIO_CALC_DOT,
                                  0,
                                  RIO_CALC_EQ,
                                  RIO_CALC_ADD};
        for (int i = 0; i < 16; i++) {
            auto b = app_btn(a, keys[i], 78 + (i % 4) * 78, 161 + (i / 4) * 58, 52, 52, ops[i], false);
            if (i % 4 == 3 || ops[i] == RIO_CALC_EQ) {
                lv_obj_set_style_bg_color(b.o, rio_theme::color(0xC67C22), 0);
                lv_obj_set_style_text_color(b.t, rio_theme::color(TEXT), 0);
            }
        }
        break;
    }
    case RIO_APP_FLASHLIGHT:
        a->utility[0] = box(a->main, 55, 124, 356, 223, CARD, 70);
        a->primary = label(a->utility[0], "Screen light", 15, 91, 326, 28, BLUE);
        a->action_text = app_btn(a, "On", 139, 354, 188, 58, 1, true).t;
        break;
    case RIO_APP_CONTROLS:
        a->secondary = label(a->main, "Brightness", 83, 122, 300, 24, MUTED);
        a->utility[0] = app_btn(a, LV_SYMBOL_MINUS, 79, 165, 76, 55, 4).o;
        a->primary = label(a->main, "--%", 157, 176, 152, 32, BLUE);
        a->utility[1] = app_btn(a, LV_SYMBOL_PLUS, 311, 165, 76, 55, 3).o;
        a->utility[2] = app_btn(a, "Sound", 76, 235, 154, 64, 1, true).t;
        a->utility[3] = app_btn(a, "DND", 236, 235, 154, 64, 2).t;
        a->service_status = label(a->main, "", 76, 317, 314, 20, MUTED);
        a->detail = label(a->main, "", 75, 355, 316, 16, MUTED);
        break;
    case RIO_APP_HEALTH: {
        dial(a->main, 444, 3, PINK, 8, 352);
        static const lv_point_precise_t heart[] = {{233, 146}, {220, 134}, {214, 125}, {215, 117}, {222, 112},
                                                   {231, 117}, {233, 120}, {238, 114}, {246, 112}, {253, 117},
                                                   {254, 126}, {247, 136}, {233, 146}};
        stroke(a->main, heart, 13, PINK, 3);
        a->utility[0] = label(a->main, "--", 78, 156, 310, 42, PINK);
        label(a->main, "Heart rate · BPM", 75, 206, 316, 18, MUTED);
        const char *names[] = {"SpO2 (%)", "Steps today"};
        for (int i = 0; i < 2; i++) {
            const int x = 73 + i * 164;
            box(a->main, x, 256, 156, 79, CARD, 25);
            label(a->main, names[i], x, 266, 156, 16, MUTED);
            a->utility[i + 1] = label(a->main, "--", x, 288, 156, 28, TEXT);
        }
        a->detail = label(a->main, "Requires actual sensors", 62, 371, 342, 16, MUTED);
        break;
    }
    case RIO_APP_BATTERY:
        level_ring(a, GREEN, m->battery, 100);
        lv_obj_set_style_arc_width(a->arc, 11, LV_PART_MAIN);
        lv_obj_set_style_arc_width(a->arc, 11, LV_PART_INDICATOR);
        lv_obj_set_style_arc_rounded(a->arc, true, LV_PART_INDICATOR);
        digits(a, "--%", 160, GREEN);
        a->secondary = label(a->main, "Power status", 63, 260, 340, 20, MUTED);
        a->detail = label(a->main, "", 63, 295, 340, 16, MUTED);
        break;
    case RIO_APP_CALENDAR: {
        a->agenda = m->calendar_agenda;
        a->art[0] = dial(a->main, 444, 5, BLUE, 10, 350, true);
        for (int i = 0; i < RIO_MAX_EVENTS && i < 8; i++) {
            a->art[i + 1] = dial(a->main, 424, 5, (i % 3 == 0) ? TEAL : (i % 3 == 1) ? PURPLE : YELLOW, 0, 1);
            lv_obj_add_flag(a->art[i + 1], LV_OBJ_FLAG_HIDDEN);
        }
        if (a->agenda) {
            a->service_status = label(a->main, "Agenda", 70, 120, 326, 20, MUTED);
            data_scroll(a, 153, 214);
            for (int i = 0; i < RIO_MAX_EVENTS; i++) {
                auto *row = box(a->scroll, 10, i * 69, 366, 63, CARD, 20);
                a->service_rows[i] = row;
                a->service_titles[i] = label(row, "", 14, 8, 338, 20, TEXT, LV_TEXT_ALIGN_LEFT);
                a->service_bodies[i] = label(row, "", 14, 35, 338, 16, MUTED, LV_TEXT_ALIGN_LEFT);
                lv_label_set_long_mode(a->service_titles[i], LV_LABEL_LONG_DOT);
                lv_obj_add_flag(row, LV_OBJ_FLAG_HIDDEN);
            }
            app_btn(a, "Month", 136, 371, 194, 52, 1, true);
            break;
        }
        std::time_t now{};
        std::tm t{};
#if LV_USE_CALENDAR
        if (valid_time(m, now, t)) {
            a->calendar = lv_calendar_create(a->main);
            lv_obj_set_pos(a->calendar, 64, 119);
            lv_obj_set_size(a->calendar, 338, 258);
            a->calendar_day = (t.tm_year + 1900) * 10000 + (t.tm_mon + 1) * 100 + t.tm_mday;
            lv_calendar_set_today_date(a->calendar, t.tm_year + 1900, t.tm_mon + 1, t.tm_mday);
            lv_calendar_set_month_shown(a->calendar, t.tm_year + 1900, t.tm_mon + 1);
            lv_obj_set_style_bg_color(a->calendar, rio_theme::color(CARD), 0);
            lv_obj_set_style_bg_opa(a->calendar, LV_OPA_COVER, 0);
            lv_obj_set_style_radius(a->calendar, 22, 0);
            lv_obj_set_style_border_width(a->calendar, 0, 0);
            lv_obj_set_style_text_font(a->calendar, font(16), 0);
            lv_obj_set_style_text_color(a->calendar, rio_theme::color(TEXT), 0);
#if LV_USE_CALENDAR_HEADER_ARROW
            lv_calendar_add_header_arrow(a->calendar);
#endif
            auto *bm = lv_calendar_get_btnmatrix(a->calendar);
            lv_obj_set_style_bg_color(bm, rio_theme::color(CARD), LV_PART_MAIN);
            lv_obj_set_style_text_color(bm, rio_theme::color(TEXT), LV_PART_ITEMS);
            lv_obj_set_style_text_font(bm, font(18), LV_PART_ITEMS);
            lv_obj_set_style_border_width(bm, 0, LV_PART_ITEMS);
            lv_obj_set_style_radius(bm, 8, LV_PART_ITEMS);
            app_btn(a, "Agenda", 139, 384, 188, 50, 1, true);
        } else
#endif
        {
            a->primary = label(a->main, m->date, 70, 172, 326, 32);
            a->secondary = label(a->main, "Sync calendar time", 65, 250, 336, 20, MUTED);
            app_btn(a, "Agenda", 139, 384, 188, 50, 1, true);
        }
        break;
    }
    case RIO_APP_WORLD_CLOCK: {
        dial(a->main, 444, 12, 0x26324C, 0, 179);
        dial(a->main, 444, 12, 0x48402A, 181, 359);
        const char *names[] = {"UTC", "Beijing  +8", "Tokyo  +9"};
        for (int i = 0; i < 3; i++) {
            auto *row = box(a->main, 42, 124 + i * 91, 382, 81, CARD, 41);
            label(row, names[i], 22, 25, 186, 20, TEXT, LV_TEXT_ALIGN_LEFT);
            a->zones[i] = label(row, "--:--", 192, 23, 158, 28, BLUE, LV_TEXT_ALIGN_RIGHT);
        }
        break;
    }
    case RIO_APP_WEATHER:
        dial(a->main, 418, 2, 0x514827, 58, 302);
        digits(a, "--", 137, TEAL);
        a->secondary = label(a->main, "No weather data", 57, 242, 352, 24, TEXT);
        a->detail = label(a->main, "Connect a provider", 60, 283, 346, 20, MUTED);
        lv_label_set_long_mode(a->detail, LV_LABEL_LONG_WRAP);
        a->service_status = label(a->main, "", 72, 329, 322, 16, MUTED);
        a->utility[0] = app_btn(a, "Refresh", 143, 363, 180, 49, 1, true).o;
        break;
    case RIO_APP_NOTIFICATIONS:
        a->service_status = label(a->main, "", 70, 119, 326, 20, MUTED);
        data_scroll(a, 153, 284);
        data_rows(a, false);
        a->utility[0] = box(a->main, 187, 159, 92, 92, CARD, 46);
        {
            auto *icon = lv_label_create(a->utility[0]);
            lv_obj_set_style_text_font(icon, font(40), 0);
            lv_obj_set_style_text_color(icon, rio_theme::color(BLUE), 0);
            lv_label_set_text(icon, LV_SYMBOL_ENVELOPE);
            lv_obj_center(icon);
        }
        a->primary = label(a->main, "", 64, 266, 338, 28, TEXT);
        a->secondary = label(a->main, "", 72, 305, 322, 20, MUTED);
        lv_label_set_long_mode(a->secondary, LV_LABEL_LONG_WRAP);
        break;
    case RIO_APP_LEVEL:
        a->art[0] = box(a->main, -60, 312, 586, 220, 0x284049);
        lv_obj_set_style_transform_pivot_x(a->art[0], 293, 0);
        lv_obj_set_style_transform_pivot_y(a->art[0], 0, 0);
        lv_obj_move_background(a->art[0]);
        {
            auto *bubble = box(a->main, 215, 295, 36, 36, 0x7BA9B4, 18);
            a->art[1] = bubble;
            lv_obj_set_style_bg_grad_color(bubble, rio_theme::color(0x344B55), 0);
            lv_obj_set_style_bg_grad_dir(bubble, LV_GRAD_DIR_VER, 0);
        }
        digits(a, "--", 139, GREEN);
        a->secondary = label(a->main, "Tilt from screen-up", 60, 239, 346, 20, MUTED);
        a->detail = label(a->main, "Sensor unavailable", 66, 281, 334, 24);
        a->service_status = label(a->main, "", 65, 340, 336, 16, MUTED);
        break;
    case RIO_APP_NOISE:
        for (int i = 0; i < 5; i++)
            a->art[i] = dial(a->main, 440 - i * 30, 2, i < 2 ? 0x514827 : 0x3C6650, 8, 352, true);
        digits(a, "--", 139, PINK);
        a->secondary = label(a->main, "dBFS", 70, 239, 326, 24, MUTED);
        a->detail = label(a->main, "Sensor unavailable", 65, 282, 336, 20);
        a->service_status = label(a->main, "Digital level, not dB SPL", 72, 345, 322, 16, MUTED);
        break;
    case RIO_APP_LOCAL_MUSIC:
        a->art[0] = dial(a->main, 446, 5, PINK, 8, 352, true);
        disk(a->main, 184, 90, 98);
        a->utility[0] = lv_image_create(a->main);
        lv_obj_set_pos(a->utility[0], 197, 99);
        a->primary = label(a->main, "", 68, 172, 330, 24);
        a->secondary = label(a->main, "", 68, 201, 330, 18, MUTED);
        a->detail = label(a->main, "", 50, 232, 366, 20, BLUE);
        for (auto *o : {a->primary, a->secondary, a->detail})
            lv_label_set_long_mode(o, LV_LABEL_LONG_DOT);
        a->service_status = label(a->main, "", 78, 264, 310, 16, MUTED);
        a->service_controls[0] = app_btn(a, LV_SYMBOL_PREV, 91, 300, 76, 58, 2).o;
        {
            auto b = app_btn(a, LV_SYMBOL_PLAY, 182, 294, 102, 70, 1, true);
            a->action_text = b.t;
            a->service_controls[1] = b.o;
        }
        a->service_controls[2] = app_btn(a, LV_SYMBOL_NEXT, 299, 300, 76, 58, 3).o;
        a->service_controls[3] = app_btn(a, "Stop", 177, 372, 112, 42, 4).o;
        break;
    case RIO_APP_PHONE:
        a->primary = label(a->main, "Not linked", 62, 127, 342, 32, BLUE);
        a->detail = label(a->main, "Connect in RiOS phone app", 68, 188, 330, 20, MUTED);
        a->service_bindings[0] = a->used;
        a->service_controls[0] =
            button(a, a->main, "Answer", 91, 248, 132, 60, RIO_ACT_PHONE_ANSWER, 0, true).o;
        a->service_bindings[1] = a->used;
        a->service_controls[1] = button(a, a->main, "Hang up", 242, 248, 132, 60, RIO_ACT_PHONE_HANGUP).o;
        a->service_status = label(a->main, "Local phone approval required", 60, 338, 346, 16, MUTED);
        break;
    case RIO_APP_AUTOMATIONS: {
        box(a->main, 77, 123, 148, 104, CARD, 24);
        box(a->main, 241, 123, 148, 104, CARD, 24);
        a->primary = label(a->main, "--", 80, 135, 142, 32, BLUE);
        a->secondary = label(a->main, "Schedules", 80, 180, 142, 18, MUTED);
        a->utility[0] = label(a->main, "--", 244, 135, 142, 32, GREEN);
        a->utility[1] = label(a->main, "Hooks", 244, 180, 142, 18, MUTED);
        a->detail = label(a->main, "Next: --", 72, 249, 322, 24, TEXT);
        a->service_status = label(a->main, "", 76, 298, 314, 18, MUTED);
        label(a->main, "Manage on computer", 78, 350, 310, 16, MUTED);
        break;
    }
    case RIO_APP_SKILLS: {
        a->service_status = label(a->main, "", 76, 113, 314, 20, MUTED);
        data_scroll(a, 143, 183);
        for (unsigned i = 0; i < RIO_MAX_SKILLS; ++i) {
            a->service_rows[i] = box(a->scroll, 18, 50 * int(i), 350, 44, CARD, 18);
            a->service_titles[i] = label(a->service_rows[i], "", 16, 11, 318, 20, TEXT, LV_TEXT_ALIGN_LEFT);
            lv_obj_add_flag(a->service_rows[i], LV_OBJ_FLAG_HIDDEN);
        }
        a->detail = label(a->main, "", 73, 331, 320, 16, MUTED);
        a->service_controls[0] = button(a, a->main, "Ask RIO", 157, 359, 152, 45, RIO_ACT_CHAT, 0, true).o;
        break;
    }
    case RIO_APP_CONNECTORS: {
        const char *names[] = {"GitHub", "Gmail", "Calendar", "Drive", "MCP"};
        for (unsigned i = 0; i < RIO_CONNECTOR_COUNT; ++i) {
            auto *row = box(a->main, 73, 109 + 45 * int(i), 320, 40, CARD, 20);
            a->service_titles[i] = label(row, names[i], 16, 9, 126, 18, TEXT, LV_TEXT_ALIGN_LEFT);
            a->service_meta[i] = label(row, "Unknown", 144, 10, 160, 16, MUTED, LV_TEXT_ALIGN_RIGHT);
        }
        a->service_status = label(a->main, "Setup on computer", 78, 331, 310, 16, MUTED);
        a->service_controls[0] = button(a, a->main, "Ask RIO", 157, 359, 152, 45, RIO_ACT_CHAT, 0, true).o;
        break;
    }
    case RIO_APP_CAMERA:
        show_pair(a, LV_SYMBOL_IMAGE, "Camera unavailable", "Connect the RIO gateway.", "No camera access");
        break;
    default:
        show_pair(a, LV_SYMBOL_LIST, "RiOS Watch",
                  m->device_profile == RIO_PROFILE_WAVESHARE_146 ? "Waveshare 1.46 · 412 x 412"
                                                                 : "Native LVGL reference",
                  "RiOS " RIO_VERSION);
        break;
    }
}

void clear_fields(AppView *a) {
    a->scroll = a->title = a->clock = a->primary = a->secondary = a->detail = a->action_text = a->arc =
        a->plus = a->minus = a->reset = a->calendar = nullptr;
    a->service_layout = false;
    a->service_status = a->service_end = nullptr;
    for (unsigned i = 0; i < 8; ++i) {
        a->notification_cta[i] = a->service_rows[i] = a->service_titles[i] = a->service_bodies[i] =
            a->service_meta[i] = nullptr;
    }
    for (auto &p : a->service_controls)
        p = nullptr;
    for (auto &p : a->utility)
        p = nullptr;
    for (auto &p : a->art)
        p = nullptr;
    a->sand = 1.f;
    a->agenda = false;
    a->gallery_n = 0;
    a->used = 0;
    a->timer_max = 0;
    a->calendar_day = -1;
    a->focus = 0xff;
    for (auto &z : a->zones)
        z = nullptr;
}

void build(AppView *a, const RioModel *m) {
    if (a->main)
        lv_obj_delete(a->main);
    clear_fields(a);
    a->profile = m->device_profile;
    a->page = m->page;
    a->app = m->page == RIO_MUSIC ? RIO_APP_MUSIC : m->app;
    a->main = box(a->view, 0, 0, RIO_W, RIO_H, BG);
    if (m->page == RIO_APPS)
        gallery(a, m);
    else
        detail(a, m);
}

}

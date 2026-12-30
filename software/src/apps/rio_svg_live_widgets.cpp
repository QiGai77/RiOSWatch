// Native view implementation, separated by responsibility.
#include "rio_svg_live_apps_internal.h"

namespace rio_svg_live_apps {
void plain(lv_obj_t *o) {
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_pad_all(o, 0, 0);
}

void vis(lv_obj_t *o, bool on) {
    if (!o)
        return;
    if (on)
        lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

void move(lv_obj_t *o, int x, int y, int w, int h) {
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
}

const lv_font_t *font(int sz) {
    static lv_font_t f14 = rio_google_sans_14, f16 = rio_google_sans_16, f18 = rio_google_sans_18,
                     f20 = rio_google_sans_20, f42 = rio_google_sans_42, b16 = rio_google_sans_bold_16,
                     b26 = rio_google_sans_bold_26;
    for (auto *p : {&f14, &f16, &f18, &f20, &f42, &b16, &b26})
        p->fallback = &rio_font_cjk;
    switch (sz) {
    case 14:
        return &f14;
    case 16:
        return &f16;
    case 17:
        return &b16;
    case 18:
        return &f18;
    case 20:
        return &f20;
    case 26:
        return &b26;
    default:
        return &f42;
    }
}

lv_obj_t *box(lv_obj_t *p, int x, int y, int w, int h, uint32_t c, int r ) {
    auto *b = lv_obj_create(p);
    plain(b);
    move(b, x, y, w, h);
    lv_obj_set_style_radius(b, r, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(c), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    return b;
}

lv_obj_t *label(lv_obj_t *p, int x, int y, int w, int sz, uint32_t c, const char *s,
                       lv_text_align_t align ) {
    auto *l = lv_label_create(p);
    plain(l);
    lv_obj_set_pos(l, x, y);
    lv_obj_set_width(l, w);
    lv_obj_set_style_text_align(l, align, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(c), 0);
    lv_obj_set_style_text_font(l, font(sz), 0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    lv_label_set_text(l, rio_ui_i18n::caption(s));
    return l;
}

void txt(lv_obj_t *o, const char *s) {
    if (o && strcmp(lv_label_get_text(o), s))
        lv_label_set_text(o, s);
}

void send(View *v, RioAction a, uint32_t val ) {
    if (v->cb.dispatch)
        v->cb.dispatch(a, val, v->cb.ctx);
}

void op(View *v, unsigned op) { send(v, RIO_ACT_APP_ACTION, (unsigned(v->m.app) << 16) | op); }

void handle(View *v, unsigned c) {
    auto a = v->m.app;
    if (c == BACK) {
        send(v, RIO_ACT_BACK);
        return;
    }
    if (c == VOL_UP || c == VOL_DOWN) {
        send(v, c == VOL_UP ? RIO_ACT_VOLUME_UP : RIO_ACT_VOLUME_DOWN);
        return;
    }
    switch (a) {
    case RIO_APP_TIMER:
        if (c == TOGGLE)
            op(v, v->m.timer_ringing ? 5 : 1);
        if (c == RESET)
            op(v, 2);
        if (c == PLUS)
            op(v, 3);
        if (c == MINUS)
            op(v, 4);
        break;
    case RIO_APP_ALARM:
        if (c == TOGGLE)
            op(v, v->m.alarm_ringing ? 5 : 1);
        if (c == PLUS)
            op(v, 3);
        if (c == MINUS)
            op(v, 4);
        if (c == RESET)
            op(v, 2);
        break;
    case RIO_APP_STOPWATCH:
        if (c == TOGGLE)
            op(v, 1);
        if (c == LAP)
            op(v, 3);
        if (c == RESET)
            op(v, 2);
        break;
    case RIO_APP_WEATHER:
        if (c == TOGGLE)
            op(v, 1);
        break;
    case RIO_APP_CALENDAR:
        if (c == TOGGLE)
            op(v, 1);
        break;
    case RIO_APP_MUSIC:
        if (c == TOGGLE)
            send(v, RIO_ACT_PLAY_PAUSE);
        if (c == PREV)
            send(v, RIO_ACT_TRACK_PREV);
        if (c == NEXT)
            send(v, RIO_ACT_TRACK_NEXT);
        if (c == HISTORY)
            send(v, RIO_ACT_PLAYLIST);
        break;
    case RIO_APP_LOCAL_MUSIC:
        if (c == TOGGLE && !rio_local_view().speaker_busy)
            op(v, 1);
        if (c == PREV)
            op(v, 2);
        if (c == NEXT)
            op(v, 3);
        if (c == RESET)
            op(v, 4);
        break;
    case RIO_APP_PHONE:
        if (c == ANSWER && rio_phone_can_answer(&v->m.watch_services.phone))
            send(v, RIO_ACT_PHONE_ANSWER, v->m.watch_services_seq);
        if (c == HANGUP && rio_phone_can_hangup(&v->m.watch_services.phone))
            send(v, RIO_ACT_PHONE_HANGUP, v->m.watch_services_seq);
        break;
    case RIO_APP_WORKOUT:
        if (c == TOGGLE)
            op(v, 1);
        if (c == RESET)
            op(v, 2);
        if (c == TYPE)
            op(v, 4);
        if (c == SOURCE)
            op(v, 3);
        if (c == HISTORY)
            op(v, 5);
        if (c == NEXT)
            op(v, 6);
        if (c == PREV)
            op(v, 7);
        break;
    case RIO_APP_HEALTH:
        if (c == HISTORY)
            send(v, RIO_ACT_DETAIL, RIO_APP_HEALTH_HISTORY);
        break;
    default:
        break;
    }
}

void event(lv_event_t *e) {
    auto *b = static_cast<Binding *>(lv_event_get_user_data(e));
    handle(b->v, b->cmd);
}

lv_obj_t *button(View *v, int x, int y, int w, int h, const char *t, unsigned cmd, uint32_t bg ,
                        uint32_t fg , lv_obj_t **out ) {
    auto *b = lv_button_create(v->layer);
    plain(b);
    move(b, x, y, w, h);
    lv_obj_set_style_bg_color(b, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(b, h / 2, 0);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    auto *l = label(b, 3, (h - 19) / 2, w - 6, 17, fg, t);
    if (out)
        *out = l;
    if (v->binding_count < 16) {
        auto &bd = v->bindings[v->binding_count++];
        bd = {v, cmd};
        lv_obj_add_event_cb(b, event, LV_EVENT_CLICKED, &bd);
    }
    return b;
}

void ctl(View *v, unsigned i, int x, int y, int w, int h, const char *t, unsigned cmd,
                uint32_t bg , uint32_t fg ) {
    v->ctrl[i] = button(v, x, y, w, h, t, cmd, bg, fg, &v->ct[i]);
}

void enable(lv_obj_t *o, bool yes) {
    if (!o)
        return;
    if (yes)
        lv_obj_clear_state(o, LV_STATE_DISABLED);
    else
        lv_obj_add_state(o, LV_STATE_DISABLED);
    lv_obj_set_style_opa(o, yes ? 255 : 100, 0);
}

lv_obj_t *arc(lv_obj_t *p, int d, int wid, uint32_t color, int range ) {
    auto *o = lv_arc_create(p);
    plain(o);
    lv_obj_set_size(o, d, d);
    lv_obj_center(o);
    lv_arc_set_rotation(o, 270);
    lv_arc_set_bg_angles(o, 0, 360);
    lv_arc_set_range(o, 0, range);
    lv_obj_set_style_arc_width(o, wid, LV_PART_MAIN);
    lv_obj_set_style_arc_color(o, lv_color_hex(0x182027), LV_PART_MAIN);
    lv_obj_set_style_arc_width(o, wid, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(o, lv_color_hex(color), LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(o, true, LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(o, 0, LV_PART_KNOB);
    lv_arc_set_value(o, 0);
    return o;
}

void title(View *v, const char *s) { label(v->layer, 124, 51, 218, 20, ink, s); }

bool number(const RioServiceNumber &n) {
    return n.status == RIO_DATA_AVAILABLE && std::isfinite(n.value);
}

void fmt_time(char *out, size_t n, uint32_t seconds) {
    snprintf(out, n, "%02u:%02u", unsigned(seconds / 60), unsigned(seconds % 60));
}

int local_min(int64_t utc, int offset) {
    int64_t val = (utc + int64_t(offset) * 60) % 86400;
    if (val < 0)
        val += 86400;
    return int(val / 60);
}

void time_format(char *out, size_t n, int64_t utc, int offset) {
    auto x = local_min(utc, offset);
    snprintf(out, n, "%02d:%02d", x / 60, x % 60);
}

void sand_draw(lv_event_t *e) {
    auto *v = static_cast<View *>(lv_event_get_user_data(e));
    auto *ly = lv_event_get_layer(e);
    lv_area_t a{};
    lv_obj_get_coords(static_cast<lv_obj_t *>(lv_event_get_target(e)), &a);
    auto tri = [&](int x, int y, int x2, int y2, int x3, int y3, uint32_t c) {
        lv_draw_triangle_dsc_t d;
        lv_draw_triangle_dsc_init(&d);
        d.color = lv_color_hex(c);
        d.opa = 255;
        d.p[0] = {a.x1 + x, a.y1 + y};
        d.p[1] = {a.x1 + x2, a.y1 + y2};
        d.p[2] = {a.x1 + x3, a.y1 + y3};
        lv_draw_triangle(ly, &d);
    };
    float f = std::clamp(v->fraction, 0.f, 1.f);
    int upper = int(std::sqrt(f) * 66), lower = int(std::sqrt(1.f - f) * 67);
    if (upper)
        tri(71 - upper, 111 - upper * 109 / 66, 71 + upper, 111 - upper * 109 / 66, 71, 111, yellow);
    if (lower) {
        int ty = 229 - lower * 109 / 67;
        tri(71 - lower, ty, 71 + lower, ty, 138, 229, 0xDAB85B);
        tri(71 - lower, ty, 138, 229, 4, 229, 0xDAB85B);
    }
    if (v->m.timer_running && f > 0.0f && f < 1.0f) {
        lv_draw_line_dsc_t l;
        lv_draw_line_dsc_init(&l);
        l.p1 = {a.x1 + 71, a.y1 + 111};
        l.p2 = {a.x1 + 71, a.y1 + 229 - lower * 109 / 67};
        l.color = lv_color_hex(yellow);
        l.width = 3;
        lv_draw_line(ly, &l);
    }
}

void destroy(lv_event_t *e) { delete static_cast<View *>(lv_event_get_user_data(e)); }

}

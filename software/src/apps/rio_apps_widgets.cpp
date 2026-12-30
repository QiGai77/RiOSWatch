// Native view implementation, separated by responsibility.
#include "rio_apps_internal.h"

namespace rio_apps_detail {
const lv_font_t *latin_font(unsigned px) {
    switch (px) {
    case 16:
        return &rio_google_sans_16;
    case 18:
        return &rio_google_sans_18;
    case 20:
    case 22:
        return &rio_google_sans_20;
    case 24:
    case 28:
    case 32:
        return &rio_google_sans_bold_26;
    case 40:
    case 42:
    case 48:
        return &rio_google_sans_42;
    default:
        return &rio_google_sans_20;
    }
}

const lv_font_t *font(unsigned px) {
    static lv_font_t localized[5]{};
    static lv_font_t symbols{};
    static bool ready = false;
    constexpr unsigned sizes[] = {16, 18, 20, 26, 42};
    if (!ready) {
        symbols = *LV_FONT_DEFAULT;
#if LV_FONT_SOURCE_HAN_SANS_SC_16_CJK
        symbols.fallback = &rio_font_cjk;
#endif
        for (int i = 0; i < 5; ++i) {
            localized[i] = *latin_font(sizes[i]);
            localized[i].fallback = &symbols;
        }
        ready = true;
    }
    return &localized[px <= 16 ? 0 : px <= 18 ? 1 : px <= 22 ? 2 : px <= 32 ? 3 : 4];
}

void plain(lv_obj_t *o, uint32_t col , lv_opa_t opa , int radius ) {
    lv_obj_remove_style_all(o);
    lv_obj_set_style_bg_color(o, rio_theme::color(col), 0);
    lv_obj_set_style_bg_opa(o, opa, 0);
    lv_obj_set_style_radius(o, radius, 0);
    lv_obj_set_style_border_width(o, 0, 0);
    lv_obj_set_style_pad_all(o, 0, 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
}

lv_obj_t *box(lv_obj_t *p, int x, int y, int w, int h, uint32_t col , int r ) {
    auto *o = lv_obj_create(p);
    plain(o, col, LV_OPA_COVER, r);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    return o;
}

lv_obj_t *label(lv_obj_t *p, const char *txt, int x, int y, int w, unsigned size, uint32_t col ,
                lv_text_align_t align ) {
    auto *o = lv_label_create(p);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_width(o, w);
    lv_obj_set_style_text_font(o, font(size), 0);
    lv_obj_set_style_text_color(o, rio_theme::color(col), 0);
    lv_obj_set_style_text_align(o, align, 0);
    lv_obj_set_style_text_letter_space(o, 0, 0);
    lv_label_set_long_mode(o, LV_LABEL_LONG_CLIP);
    lv_label_set_text(o, rio_ui_i18n::caption(txt ? txt : ""));
    return o;
}

void text(lv_obj_t *o, const char *s) {
    if (o && std::strcmp(lv_label_get_text(o), s ? s : ""))
        lv_label_set_text(o, s ? s : "");
}

void click(lv_event_t *e) {
    if (lv_event_get_code(e) != LV_EVENT_CLICKED)
        return;
    auto *b = static_cast<Binding *>(lv_event_get_user_data(e));
    if (!b || !b->cb.dispatch)
        return;
    // Dispatch may synchronously replace and delete this view.
    const Binding copy = *b;
    copy.cb.dispatch(copy.action, copy.value, copy.cb.ctx);
}

void bind(AppView *a, lv_obj_t *o, RioAction act, uint32_t val ) {
    if (a->used >= sizeof(a->binding) / sizeof(a->binding[0]))
        return;
    auto &b = a->binding[a->used++];
    b = {a->cb, act, val};
    lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(o, click, LV_EVENT_CLICKED, &b);
}

Btn button(AppView *a, lv_obj_t *p, const char *name, int x, int y, int w, int h, RioAction act,
           uint32_t v , bool primary ) {
    auto *o = lv_button_create(p);
    plain(o, primary ? BLUE : CARD, LV_OPA_COVER, h / 2);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, rio_theme::color(primary ? 0x90ABE3 : 0x414249), LV_STATE_PRESSED);
    lv_obj_set_style_bg_color(o, rio_theme::color(0x23252B), LV_STATE_DISABLED);
    lv_obj_add_flag(o, LV_OBJ_FLAG_STATE_TRICKLE);
    auto *t = lv_label_create(o);
    lv_obj_set_style_text_font(t, font(24), 0);
    lv_obj_set_style_text_color(t, rio_theme::color(primary ? ON_BLUE : TEXT), 0);
    lv_obj_set_style_text_color(t, rio_theme::color(0x777D88), LV_STATE_DISABLED);
    lv_label_set_text(t, rio_ui_i18n::caption(name));
    lv_obj_center(t);
    lv_obj_remove_flag(t, LV_OBJ_FLAG_CLICKABLE);
    bind(a, o, act, v);
    return {o, t};
}

Btn app_btn(AppView *a, const char *name, int x, int y, int w, int h, unsigned op, bool primary ) {
    return button(a, a->main, name, x, y, w, h, RIO_ACT_APP_ACTION, enc(a->app, op), primary);
}

void hcenter(lv_obj_t *o) { lv_obj_set_style_text_align(o, LV_TEXT_ALIGN_CENTER, 0); }

void header(AppView *a, const RioModel *m, const char *name) {
    a->clock = label(a->main, m->time[0] ? m->time : "--:--", 153, 9, 160, 20, MUTED);
    if (m->demo)
        label(a->main, "DEMO", 188, 33, 90, 16, MUTED);
    a->title = label(a->main, name, 100, 62, 266, std::strlen(name) > 12 ? 24 : 28, TEXT);
    // A deliberate, comfortably inset navigation affordance. Native circular clipping respects its location.
    button(a, a->main, LV_SYMBOL_LEFT, 62, 65, 54, 54, RIO_ACT_BACK);
}

void numeral(lv_obj_t *o, const char *value) {
    if (!o)
        return;
    const lv_font_t *target = font(48);
    if (lv_obj_get_style_text_font(o, LV_PART_MAIN) != target)
        lv_obj_set_style_text_font(o, target, 0);
    text(o, value);
}

void digits(AppView *a, const char *value, int y , uint32_t col ) {
    a->primary = label(a->main, value, 70, y, 326, 48, col);
    numeral(a->primary, value);
}

const Item *item_for(RioApp id) {
    for (const auto &i : items)
        if (i.app == id)
            return &i;
    return nullptr;
}

void gallery_focus(AppView *a, uint8_t id) {
    if (a->focus == id)
        return;
    a->focus = id;
    for (int i = 0; i < a->gallery_n; i++) {
        const bool active = id == a->gallery_ids[i];
        lv_obj_set_style_border_width(a->gallery[i], active ? 2 : 0, 0);
        lv_obj_set_style_border_color(a->gallery[i], rio_theme::color(BLUE), 0);
    }
}

void gallery_swipe(lv_event_t *e) {
    auto *a = static_cast<AppView *>(lv_event_get_user_data(e));
    auto *indev = lv_indev_active();
    if (!a || !indev || !a->cb.dispatch)
        return;
    const auto &catalog = rio_launcher::catalog(a->profile, rio_local_view().count > 0);
    auto direction = lv_indev_get_gesture_dir(indev);
    int next = a->gallery_group;
    if (direction == LV_DIR_LEFT)
        ++next;
    else if (direction == LV_DIR_RIGHT)
        --next;
    else
        return;
    if (next >= 0 && next < catalog.groups) {
        lv_indev_wait_release(indev);
        a->cb.dispatch(RIO_ACT_GALLERY_FOCUS, catalog.order[catalog.starts[next]], a->cb.ctx);
    }
}

void gallery(AppView *a, const RioModel *m) {
    const auto &catalog = rio_launcher::catalog(m->device_profile, rio_local_view().count > 0);
    a->profile = m->device_profile;
    a->gallery_group = catalog.group(m->app_focus);
    a->clock = label(a->main, m->time[0] ? m->time : "--:--", 153, 10, 160, 20, MUTED);
    if (m->demo)
        label(a->main, "DEMO", 188, 34, 90, 16, MUTED);
    a->title = label(a->main, catalog.names[a->gallery_group], 125, 62, 266, 28, TEXT);
    button(a, a->main, LV_SYMBOL_HOME, 62, 65, 54, 54, RIO_ACT_HOME);
    lv_obj_add_flag(a->main, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(a->main, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(a->main, gallery_swipe, LV_EVENT_GESTURE, a);
    const int first = catalog.starts[a->gallery_group], end = catalog.starts[a->gallery_group + 1];
    for (int i = first; i < end; ++i) {
        const Item *item = item_for(catalog.order[i]);
        if (!item)
            continue;
        const int slot = a->gallery_n++, row = slot / 2, col = slot % 2;
        const bool lone = i == end - 1 && (end - first) % 2;
        int x = lone ? 151 : 64 + col * 176, y = 124 + row * 90;
        // A four-app page balances the two rows around the center.
        const bool spacious = end - first == 4;
        if (spacious)
            y = 137 + row * 113;
        auto *card = lv_button_create(a->main);
        plain(card, CARD, LV_OPA_COVER, 26);
        lv_obj_set_size(card, 162, spacious ? 104 : 82);
        lv_obj_set_pos(card, x, y);
        lv_obj_set_style_bg_color(card, rio_theme::color(0x42434A), LV_STATE_PRESSED);
        if (m->device_profile == RIO_PROFILE_WAVESHARE_146) {
            lv_obj_set_style_border_width(card, 1, 0);
            lv_obj_set_style_border_color(card, rio_theme::color(0x303238), 0);
            bool remote = item->app == RIO_APP_PHONE || item->app == RIO_APP_MUSIC ||
                          item->app == RIO_APP_CAMERA || item->app == RIO_APP_WEATHER ||
                          item->app == RIO_APP_CONNECTORS || item->app == RIO_APP_SKILLS ||
                          item->app == RIO_APP_AUTOMATIONS || item->app == RIO_APP_FILES ||
                          item->app == RIO_APP_NOTIFICATIONS;
            auto *dot = box(card, 139, 12, 7, 7, remote ? 0xADC6F9 : 0xA2D9D1, 4);
            lv_obj_remove_flag(dot, LV_OBJ_FLAG_CLICKABLE);
        }
        lv_obj_add_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
        auto *icon = box(card, 60, spacious ? 15 : 6, 42, 42, item->color, 21);
        lv_obj_add_event_cb(icon, rio_launcher::draw_icon, LV_EVENT_DRAW_MAIN, (void *)(uintptr_t)item->app);
        lv_obj_remove_flag(icon, LV_OBJ_FLAG_CLICKABLE);
        auto *title =
            label(card, item->name, 4, spacious ? 66 : 52, 154, std::strlen(item->name) > 11 ? 18 : 20, TEXT);
        lv_label_set_long_mode(title, LV_LABEL_LONG_DOT);
        lv_obj_remove_flag(title, LV_OBJ_FLAG_CLICKABLE);
        a->gallery[slot] = card;
        a->gallery_ids[slot] = item->app;
        bind(a, card, RIO_ACT_DETAIL, (uint32_t)item->app);
    }
    char page[24];
    std::snprintf(page, sizeof page, "%d / %d", a->gallery_group + 1, catalog.groups);
    label(a->main, page, 194, 413, 78, 18, MUTED);
    const int prev = a->gallery_group - 1, next = a->gallery_group + 1;
    auto p = button(a, a->main, LV_SYMBOL_LEFT, 137, 398, 54, 46, RIO_ACT_GALLERY_FOCUS,
                    prev >= 0 ? catalog.order[catalog.starts[prev]] : 0);
    auto n = button(a, a->main, LV_SYMBOL_RIGHT, 275, 398, 54, 46, RIO_ACT_GALLERY_FOCUS,
                    next < catalog.groups ? catalog.order[catalog.starts[next]] : 0);
    if (prev < 0)
        lv_obj_add_state(p.o, LV_STATE_DISABLED);
    if (next >= catalog.groups)
        lv_obj_add_state(n.o, LV_STATE_DISABLED);
}

bool valid_time(const RioModel *m, std::time_t &now, std::tm &local) {
    if (!m->civil_time_valid)
        return false;
    now = std::time_t(m->utc_seconds);
    const std::time_t stamp = std::time_t(m->utc_seconds + int64_t(m->utc_offset_minutes) * 60);
    auto *t = std::gmtime(&stamp);
    if (!t)
        return false;
    local = *t;
    return true;
}

const char *notice_time(const RioModel *m, const char *raw, char *out, size_t cap) {
    constexpr const char *missing = "Arrival time unavailable";
    if (!raw || !*raw)
        return missing;
    for (const char *p = raw; *p; ++p)
        if (*p < '0' || *p > '9')
            return raw;
    constexpr uint64_t max_utc = 4102444799ULL;
    uint64_t utc = 0;
    for (const char *p = raw; *p; ++p) {
        unsigned d = unsigned(*p - '0');
        if (utc > (max_utc - d) / 10)
            return missing;
        utc = utc * 10 + d;
    }
    if (utc < 1577836800ULL)
        return missing;
    const int64_t local = int64_t(utc) + (m->civil_time_valid ? int64_t(m->utc_offset_minutes) * 60 : 0);
    const std::time_t stamp = std::time_t(local);
    if (int64_t(stamp) != local)
        return missing;
    const auto *t = std::gmtime(&stamp);
    if (!t)
        return missing;
    std::snprintf(out, cap, "%02d-%02d %02d:%02d%s", t->tm_mon + 1, t->tm_mday, t->tm_hour, t->tm_min,
                  m->civil_time_valid ? "" : " UTC");
    return out;
}

void show_pair(AppView *a, const char *icon, const char *title, const char *explain, const char *footer) {
    auto *orb = box(a->main, 187, 132, 92, 92, CARD, 46);
    auto *symbol = lv_label_create(orb);
    lv_obj_set_style_text_font(symbol, font(40), 0);
    lv_obj_set_style_text_color(symbol, rio_theme::color(BLUE), 0);
    lv_label_set_text(symbol, icon);
    lv_obj_center(symbol);
    a->primary = label(a->main, title, 58, 247, 350, 28, TEXT);
    a->secondary = label(a->main, explain, 65, 289, 336, 20, MUTED);
    lv_label_set_long_mode(a->secondary, LV_LABEL_LONG_WRAP);
    a->detail = label(a->main, footer, 88, 368, 290, 16, MUTED);
    lv_label_set_long_mode(a->detail, LV_LABEL_LONG_WRAP);
}

void level_ring(AppView *a, uint32_t col, int value, int maximum) {
    a->arc = lv_arc_create(a->main);
    lv_obj_set_pos(a->arc, 7, 7);
    lv_obj_set_size(a->arc, 452, 452);
    lv_arc_set_rotation(a->arc, 270);
    lv_arc_set_bg_angles(a->arc, 18, 342);
    lv_arc_set_range(a->arc, 0, std::max(maximum, 1));
    lv_arc_set_value(a->arc, std::clamp(value, 0, std::max(maximum, 1)));
    lv_obj_set_style_arc_color(a->arc, rio_theme::color(0x27292E), LV_PART_MAIN);
    lv_obj_set_style_arc_width(a->arc, 7, LV_PART_MAIN);
    lv_obj_set_style_arc_color(a->arc, rio_theme::color(col), LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(a->arc, 7, LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(a->arc, LV_OPA_TRANSP, LV_PART_KNOB);
    lv_obj_set_style_pad_all(a->arc, 0, LV_PART_KNOB);
    lv_obj_remove_flag(a->arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_move_background(a->arc);
}

lv_obj_t *dial(lv_obj_t *p, int diameter, int width, uint32_t color, int start , int end ,
               bool progress ) {
    auto *o = lv_arc_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, diameter, diameter);
    lv_obj_align(o, LV_ALIGN_CENTER, 0, 0);
    lv_arc_set_rotation(o, 270);
    lv_arc_set_bg_angles(o, start, end);
    lv_arc_set_range(o, 0, 100);
    lv_arc_set_value(o, 0);
    lv_obj_set_style_arc_color(o, rio_theme::color(progress ? 0x202126 : color), LV_PART_MAIN);
    lv_obj_set_style_arc_width(o, width, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(o, true, LV_PART_MAIN);
    lv_obj_set_style_arc_color(o, rio_theme::color(color), LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(o, progress ? width : 0, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(o, true, LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, LV_PART_KNOB);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_move_background(o);
    return o;
}

lv_obj_t *stroke(lv_obj_t *p, const lv_point_precise_t *points, size_t n, uint32_t col, int width ) {
    auto *line = lv_line_create(p);
    lv_line_set_points(line, points, n);
    lv_obj_set_pos(line, 0, 0);
    lv_obj_set_style_line_color(line, rio_theme::color(col), 0);
    lv_obj_set_style_line_width(line, width, 0);
    lv_obj_set_style_line_rounded(line, true, 0);
    lv_obj_remove_flag(line, LV_OBJ_FLAG_CLICKABLE);
    return line;
}

void disk(lv_obj_t *p, int x, int y, int d) {
    box(p, x, y, d, d, 0x131419, d / 2);
    for (int i = 1; i < 7 && d - i * 12 > 8; i++) {
        const int size = d - i * 12;
        auto *o = box(p, x + i * 6, y + i * 6, size, size, 0x15161A, size / 2);
        lv_obj_set_style_border_width(o, 1, 0);
        lv_obj_set_style_border_color(o, rio_theme::color(0x23242A), 0);
    }
    auto *core = box(p, x + d / 2 - 22, y + d / 2 - 22, 44, 44, PINK, 22);
    lv_obj_set_style_bg_grad_color(core, rio_theme::color(PURPLE), 0);
    lv_obj_set_style_bg_grad_dir(core, LV_GRAD_DIR_VER, 0);
    box(p, x + d / 2 - 3, y + d / 2 - 3, 6, 6, BG, 3);
}

void sand_draw(lv_event_t *e) {
    auto *a = static_cast<AppView *>(lv_event_get_user_data(e));
    auto *layer = lv_event_get_layer(e);
    lv_area_t area{};
    lv_obj_get_coords(static_cast<lv_obj_t *>(lv_event_get_target(e)), &area);
    auto triangle = [&](int x1, int y1, int x2, int y2, int x3, int y3) {
        lv_draw_triangle_dsc_t d;
        lv_draw_triangle_dsc_init(&d);
        d.color = rio_theme::color(YELLOW);
        d.opa = LV_OPA_COVER;
        d.p[0] = {area.x1 + x1, area.y1 + y1};
        d.p[1] = {area.x1 + x2, area.y1 + y2};
        d.p[2] = {area.x1 + x3, area.y1 + y3};
        lv_draw_triangle(layer, &d);
    };
    const float f = std::sqrt(std::clamp(a->sand, 0.f, 1.f));
    const int w = int(34 * f), top = 52 - int(47 * f), lower = 58 + int(40 * f);
    if (w > 0)
        triangle(53 - w, top, 53 + w, top, 53, 52);
    if (lower < 98) {
        triangle(19, 98, 87, 98, 53 + w, lower);
        triangle(19, 98, 53 + w, lower, 53 - w, lower);
    }
}

void timer_glass(AppView *a) {
    static const lv_point_precise_t outline[] = {{193, 116}, {273, 116}, {236, 168}, {236, 174}, {273, 217},
                                                 {193, 217}, {230, 174}, {230, 168}, {193, 116}};
    stroke(a->main, outline, 9, 0x57565A);
    a->art[0] = box(a->main, 180, 111, 106, 108, BG);
    lv_obj_set_style_bg_opa(a->art[0], LV_OPA_TRANSP, 0);
    lv_obj_remove_flag(a->art[0], LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(a->art[0], sand_draw, LV_EVENT_DRAW_MAIN, a);
    static const lv_point_precise_t stream[] = {{233, 163}, {233, 204}};
    a->art[1] = stroke(a->main, stream, 2, YELLOW, 2);
}

const char *app_name(RioApp app) {
    for (auto &i : items)
        if (i.app == app)
            return i.name;
    return "Apps";
}

void data_scroll(AppView *a, int y, int h) {
    a->scroll = box(a->main, 40, y, 386, h, BG);
    // A rectangular scroll viewport is not a new opaque screen. Its cards
    // paint their own surfaces; transparent empty space preserves circular
    // watch rings and prevents rectangular edge gouges on the round panel.
    lv_obj_set_style_bg_opa(a->scroll, LV_OPA_TRANSP, 0);
    lv_obj_add_flag(a->scroll, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(a->scroll, LV_OBJ_FLAG_SCROLL_MOMENTUM);
    lv_obj_set_scroll_dir(a->scroll, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(a->scroll, LV_SCROLLBAR_MODE_ACTIVE);
}

void data_rows(AppView *a, bool music) {
    int h = music ? 65 : 179;
    for (unsigned i = 0; i < 8; ++i) {
        auto *row = lv_button_create(a->scroll);
        plain(row, CARD, LV_OPA_COVER, 22);
        lv_obj_set_size(row, 366, h);
        lv_obj_set_pos(row, 10, int(i) * (h + 8));
        a->service_rows[i] = row;
        a->service_titles[i] = label(row, "", 18, 8, 330, 20, TEXT, LV_TEXT_ALIGN_LEFT);
        // LV_LABEL_LONG_DOT only bounds text if the label has an explicit height.
        // Reserve two title/body lines in notification cards without moving the
        // Mark read target; compact music rows retain one line per field.
        lv_obj_set_style_text_line_space(a->service_titles[i], 0, 0);
        lv_obj_set_height(a->service_titles[i], music ? 22 : 44);
        lv_label_set_long_mode(a->service_titles[i], LV_LABEL_LONG_DOT);
        a->service_bodies[i] =
            label(row, "", 18, music ? 36 : 54, 330, music ? 16 : 18, MUTED, LV_TEXT_ALIGN_LEFT);
        lv_obj_set_style_text_line_space(a->service_bodies[i], 0, 0);
        lv_obj_set_height(a->service_bodies[i], music ? 18 : 42);
        lv_label_set_long_mode(a->service_bodies[i], LV_LABEL_LONG_DOT);
        if (!music) {
            lv_obj_remove_flag(row, LV_OBJ_FLAG_CLICKABLE);
            a->service_meta[i] = label(row, "", 18, 97, 330, 16, MUTED, LV_TEXT_ALIGN_LEFT);
            lv_obj_set_style_text_line_space(a->service_meta[i], 0, 0);
            lv_obj_set_height(a->service_meta[i], 36);
            lv_label_set_long_mode(a->service_meta[i], LV_LABEL_LONG_DOT);
            a->service_bindings[i] = a->used;
            auto read = button(a, row, "Mark read", 199, 134, 148, 38, RIO_ACT_NOTIFICATION_READ, 0, true);
            lv_obj_set_style_text_font(read.t, font(18), 0);
            a->notification_cta[i] = read.o;
        } else {
            a->service_bindings[i] = a->used;
            bind(a, row, RIO_ACT_TRACK_SELECT, 0);
        }
        lv_obj_add_flag(row, LV_OBJ_FLAG_HIDDEN);
    }
    a->service_end = box(a->scroll, 193, 1, 1, 1, BG);
    lv_obj_remove_flag(a->service_end, LV_OBJ_FLAG_CLICKABLE);
}

void show_row(AppView *a, unsigned i, bool visible, uint32_t id, bool clickable) {
    auto *r = a->service_rows[i];
    if (!r)
        return;
    if (!visible) {
        lv_obj_add_flag(r, LV_OBJ_FLAG_HIDDEN);
        a->binding[a->service_bindings[i]].value = 0;
        return;
    }
    lv_obj_remove_flag(r, LV_OBJ_FLAG_HIDDEN);
    auto *target = a->notification_cta[i] ? a->notification_cta[i] : r;
    if (clickable)
        lv_obj_remove_state(target, LV_STATE_DISABLED);
    else
        lv_obj_add_state(target, LV_STATE_DISABLED);
    a->binding[a->service_bindings[i]].value = id;
}

bool available(RioServiceNumber x) { return x.status == RIO_DATA_AVAILABLE; }

bool current_or_stale(RioServiceNumber x) {
    return x.status == RIO_DATA_AVAILABLE || x.status == RIO_DATA_STALE;
}

void control_enabled(lv_obj_t *o, bool enabled) {
    if (!o)
        return;
    if (enabled)
        lv_obj_remove_state(o, LV_STATE_DISABLED);
    else
        lv_obj_add_state(o, LV_STATE_DISABLED);
}

}

// Shared LVGL fallback primitives. No service state or network ownership.
#include "rio_app_view_contract.h"

namespace rio_app_detail {
void button_event(lv_event_t *e) {
    auto a = (RioAction)(uintptr_t)lv_event_get_user_data(e);
    rio_app_dispatch(a, 0, nullptr);
}
const lv_font_t *localized(const lv_font_t *f) { return rio_ui_fonts::legacy_size(f); }

lv_obj_t *label(lv_obj_t *parent, const char *str, int y, int w,
                const lv_font_t *f, lv_color_t c) {
    auto *l = lv_label_create(parent);
    lv_label_set_text(l, rio_ui_i18n::caption(str));
    lv_obj_set_width(l, w);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(l, c, 0);
    lv_obj_set_style_text_font(l, localized(f), 0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, y);
    return l;
}
lv_obj_t *shell(lv_obj_t *parent) {
    auto *v = lv_obj_create(parent);
    lv_obj_set_size(v, 466, 466);
    lv_obj_set_pos(v, 0, 0);
    lv_obj_remove_flag(v, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_border_width(v, 0, 0);
    lv_obj_set_style_pad_all(v, 0, 0);
    lv_obj_set_style_bg_color(v, lv_color_black(), 0);
    return v;
}
lv_obj_t *control(lv_obj_t *v, const char *text, int x, int y, int w, int h, uint32_t color) {
    auto *b = lv_button_create(v);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_radius(b, 25, 0);
    lv_obj_set_style_bg_color(b, rio_theme::color(color), 0);
    auto *l = lv_label_create(b);
    lv_label_set_text(l, rio_ui_i18n::caption(text));
    lv_obj_set_style_text_font(l, localized(&lv_font_montserrat_18), 0);
    lv_obj_center(l);
    return b;
}
}

#pragma once
// Internal LVGL view interface. All object creation, callbacks and destruction
// run on the UI owner; views never send network requests directly. The approval
// view alone updates the render-readability gate; the event owner authorizes.
#include "rio_app_internal.h"
namespace rio_app_detail {
void button_event(lv_event_t *e);
const lv_font_t *localized(const lv_font_t *f);
lv_obj_t *label(lv_obj_t *parent, const char *str, int y, int w = 375,
                const lv_font_t *f = &lv_font_montserrat_18, lv_color_t c = rio_theme::color(0xF3F4FA));
lv_obj_t *shell(lv_obj_t *parent);
lv_obj_t *control(lv_obj_t *v, const char *text, int x, int y, int w, int h, uint32_t color);
lv_obj_t *approval_view(lv_obj_t *parent);
lv_obj_t *attachment_view(lv_obj_t *parent);
void sync_alert();
void sync_notice_banner();
}

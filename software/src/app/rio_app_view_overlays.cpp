// Foreground alarm/timer/offline cue and generic notification overlays.
// UI owner controls layering and destruction; dismissal is an ordinary queued intent.
#include "rio_app_view_contract.h"

namespace rio_app_detail {
static void alarm_ack(lv_event_t *e) {
    auto raw = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));
    rio_app_dispatch(RIO_ACT_APP_ACTION, raw, nullptr);
}
void sync_alert() {
    int which = app_state.model.alarm_ringing     ? RIO_APP_ALARM
                : app_state.model.timer_ringing   ? RIO_APP_TIMER
                : app_state.model.offline_ringing ? RIO_APP_NOTIFICATIONS
                                                  : -1;
    if ((which == RIO_APP_ALARM || which == RIO_APP_TIMER) && app_state.model.page == RIO_HOME &&
        (app_state.model.island_mask & RIO_ISLAND_TIMERS) && !app_state.view.svg_view &&
        rio_home_smart_visible(app_state.view.view))
        which = -1;
    if (which != app_state.view.alert_kind) {
        if (app_state.view.alert_view) {
            lv_obj_delete(app_state.view.alert_view);
            app_state.view.alert_view = nullptr;
        }
        app_state.view.alert_kind = which;
        if (which >= 0) {
            app_state.view.alert_view = lv_obj_create(app_state.view.host);
            lv_obj_set_size(app_state.view.alert_view, RIO_W, RIO_H);
            lv_obj_set_pos(app_state.view.alert_view, 0, 0);
            lv_obj_remove_flag(app_state.view.alert_view, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_set_style_pad_all(app_state.view.alert_view, 0, 0);
            lv_obj_set_style_border_width(app_state.view.alert_view, 0, 0);
            lv_obj_set_style_radius(app_state.view.alert_view, 0, 0);
            lv_obj_set_style_bg_color(app_state.view.alert_view, rio_theme::color(0), 0);
            lv_obj_set_style_bg_opa(app_state.view.alert_view, LV_OPA_90, 0);
            label(app_state.view.alert_view,
                  which == RIO_APP_ALARM   ? "Alarm"
                  : which == RIO_APP_TIMER ? "Timer finished"
                                           : "Offline reminder",
                  125, 330, &lv_font_montserrat_28);
            label(app_state.view.alert_view,
                  which == RIO_APP_NOTIFICATIONS           ? "Saved cue - reconnect to verify"
                  : app_state.model.alert_output_available ? "Device reminder"
                                                           : "Screen reminder",
                  184, 320, &lv_font_montserrat_20, rio_theme::color(0xA6AAB4));
            auto *b = lv_button_create(app_state.view.alert_view);
            lv_obj_set_size(b, 214, 70);
            lv_obj_set_pos(b, 126, 281);
            lv_obj_set_style_radius(b, 35, 0);
            lv_obj_set_style_bg_color(b, rio_theme::color(0xADC6F9), 0);
            auto *l = lv_label_create(b);
            lv_label_set_text(l, "Dismiss");
            lv_obj_set_style_text_font(l, rio_ui_fonts::text(26, true), 0);
            lv_obj_set_style_text_color(l, rio_theme::color(0x112A4B), 0);
            lv_obj_center(l);
            lv_obj_add_event_cb(b, alarm_ack, LV_EVENT_CLICKED,
                                reinterpret_cast<void *>(uintptr_t((uint32_t(which) << 16) | 5)));
        }
    }
    if (app_state.view.alert_view)
        lv_obj_move_foreground(app_state.view.alert_view);
}
void sync_notice_banner() {
    const bool show = app_state.notices.notice_banner_ms && !app_state.model.dnd &&
                      !app_state.model.alarm_ringing && !app_state.model.timer_ringing &&
                      !app_state.model.offline_ringing && app_state.model.page == RIO_HOME &&
                      !app_state.model.conversation_active &&
                      (app_state.view.svg_view || !rio_home_smart_visible(app_state.view.view));
    if (!show) {
        if (app_state.view.notice_banner) {
            lv_obj_delete(app_state.view.notice_banner);
            app_state.view.notice_banner = nullptr;
        }
        return;
    }
    if (!app_state.view.notice_banner) {
        app_state.view.notice_banner = lv_obj_create(app_state.view.host);
        lv_obj_set_size(app_state.view.notice_banner, 244, 46);
        lv_obj_align(app_state.view.notice_banner, LV_ALIGN_TOP_MID, 0, 48);
        lv_obj_remove_flag(app_state.view.notice_banner, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_remove_flag(app_state.view.notice_banner, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_pad_all(app_state.view.notice_banner, 0, 0);
        lv_obj_set_style_radius(app_state.view.notice_banner, 23, 0);
        lv_obj_set_style_border_width(app_state.view.notice_banner, 0, 0);
        lv_obj_set_style_bg_color(app_state.view.notice_banner, rio_theme::color(0x303136), 0);
        auto *l = label(app_state.view.notice_banner, "New notification", 11, 220, &lv_font_montserrat_18);
        lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    }
    lv_obj_move_foreground(app_state.view.notice_banner);
}
}

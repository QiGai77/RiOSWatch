// Watch settings and hardware/service availability presentation. Render the model; do not perform power, network or storage operations.
// UI owner only; the model is read-only.
#include "rio_apps_refresh_domains.h"

namespace rio_apps_detail {
void refresh_system(AppView *a, const RioModel *m) {
    char buf[80];
    switch (a->app) {
    case RIO_APP_SETTINGS:
        std::snprintf(buf, sizeof buf, "%s %u%%", m->muted ? "Muted" : "Sound", unsigned(m->volume));
        text(a->secondary, buf);
        text(a->action_text, m->muted ? "Unmute" : "Mute");
        break;
    case RIO_APP_CALCULATOR:
        if (a->primary)
            lv_obj_set_style_text_font(a->primary, font(std::strlen(m->calc.display) > 8 ? 24 : 42), 0);
        text(a->primary, m->calc.display);
        break;
    case RIO_APP_FLASHLIGHT:
        lv_obj_set_style_bg_color(a->main, rio_theme::color(m->flashlight ? 0xFFFFFF : BG), 0);
        if (a->title)
            lv_obj_set_style_text_color(a->title, rio_theme::color(m->flashlight ? 0x111111 : TEXT), 0);
        if (a->clock)
            lv_obj_set_style_text_color(a->clock, rio_theme::color(m->flashlight ? 0x444444 : MUTED), 0);
        if (a->utility[0])
            lv_obj_set_style_bg_color(a->utility[0], rio_theme::color(m->flashlight ? 0xFFFFFF : CARD), 0);
        if (a->primary) {
            lv_obj_set_style_text_color(a->primary, rio_theme::color(m->flashlight ? 0x111111 : BLUE), 0);
            text(a->primary, m->flashlight ? "Light on" : "Screen light");
        }
        text(a->action_text, m->flashlight ? "Off" : "On");
        break;
    case RIO_APP_CONTROLS:
        if (m->display_control_available) {
            std::snprintf(buf, sizeof buf, "%u%%", unsigned(m->brightness));
            text(a->primary, buf);
        } else
            text(a->primary, "--%");
        control_enabled(a->utility[0], m->display_control_available);
        control_enabled(a->utility[1], m->display_control_available);
        text(a->utility[2], m->muted ? "Muted" : "Sound");
        text(a->utility[3], m->dnd ? "DND on" : "DND off");
        text(a->service_status,
             m->display_control_available ? "Board display control" : "Brightness driver unavailable");
        text(a->detail, m->prefs_storage_error       ? "Settings storage error"
                        : m->prefs_storage_available ? "Device settings storage"
                                                     : "Settings for this session");
        break;
    case RIO_APP_BATTERY:
        if (m->device_profile == RIO_PROFILE_WAVESHARE_146) {
            if (m->local_sensors.valid & RIO_SENSOR_VOLTAGE) {
                std::snprintf(buf, sizeof buf, "%.2f V", m->local_sensors.battery_mv / 1000.f);
                numeral(a->primary, buf);
                text(a->secondary, "Battery voltage");
                text(a->detail, "Charge level not measured");
            } else {
                numeral(a->primary, "-- V");
                text(a->secondary, "Battery voltage unavailable");
                text(a->detail, "No local reading");
            }
            if (a->arc)
                lv_arc_set_value(a->arc, 0);
            break;
        }
        if (m->local_sensors.valid & RIO_SENSOR_BATTERY) {
            const auto &s = m->local_sensors;
            unsigned pct = unsigned(std::round(s.battery_pct));
            std::snprintf(buf, sizeof buf, "%u%%", pct);
            numeral(a->primary, buf);
            text(a->secondary, "Local device battery");
            text(a->detail, s.valid & RIO_SENSOR_CHARGING ? (s.charging ? "Charging" : "Not charging")
                                                          : "Charging status unknown");
            if (a->arc)
                lv_arc_set_value(a->arc, pct);
            break;
        }
        if (current_or_stale(m->watch_services.battery_pct)) {
            const auto &s = m->watch_services;
            const unsigned pct = unsigned(std::round(s.battery_pct.value));
            std::snprintf(buf, sizeof buf, "%u%%", pct);
            numeral(a->primary, buf);
            text(a->secondary, s.battery_pct.status == RIO_DATA_STALE ? "Stale reading" : "Device battery");
            text(a->detail, available(s.charging) ? s.charging.value > 0.5 ? "Charging" : "Not charging"
                                                  : "Charging status unknown");
            if (a->arc)
                lv_arc_set_value(a->arc, pct);
            break;
        }
        if (m->demo && m->battery <= 100) {
            std::snprintf(buf, sizeof buf, "%u%%", std::min<unsigned>(m->battery, 100));
            numeral(a->primary, buf);
            text(a->secondary, "Preview value");
            text(a->detail, "Not measured on a watch");
        } else if (m->battery <= 100) {
            std::snprintf(buf, sizeof buf, "%u%%", unsigned(m->battery));
            numeral(a->primary, buf);
            text(a->secondary, "Battery");
            text(a->detail, "Reported by the device");
        } else {
            numeral(a->primary, "--%");
            text(a->secondary, "Battery not connected");
            text(a->detail, "Requires a real battery monitor");
        }
        if (a->arc)
            lv_arc_set_value(a->arc, m->battery <= 100 ? m->battery : 0);
        break;
    default:
        break;
    }
}
}

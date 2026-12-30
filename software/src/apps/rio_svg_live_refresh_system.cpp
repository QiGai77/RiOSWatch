// Battery and weather presentation. Read the authoritative service model; unavailable
// readings remain unavailable. No power control, sampling or network work here.
// UI owner only; the model is read-only.
#include "rio_svg_live_refresh_domains.h"

namespace rio_svg_live_apps {
void refresh_system(View *v, const RioModel &m) {
    char a[128];
    const auto &s = m.watch_services;
    switch (m.app) {
    case RIO_APP_WEATHER: {
        bool valid = s.weather.status == RIO_DATA_AVAILABLE || s.weather.status == RIO_DATA_STALE;
        if (valid) {
            snprintf(a, sizeof a, "%.0f°", s.weather.temperature_c);
            txt(v->primary, a);
            txt(v->detail, s.weather.description);
            snprintf(a, sizeof a, "%s%s", s.weather.location,
                     s.weather.status == RIO_DATA_STALE ? " · stale" : "");
            if (s.weather.sunset_at) {
                char time[12];
                time_format(time, sizeof time, s.weather.sunset_at,
                            s.weather.offset_valid ? s.weather.local_offset_minutes : m.utc_offset_minutes);
                snprintf(a, sizeof a, "%s · sunset %s", s.weather.location, time);
            }
            txt(v->caption, a);
        } else {
            txt(v->primary, "--°");
            txt(v->detail, "Weather unavailable");
            txt(v->caption, "Select location on gateway");
        }
        for (unsigned i = 0; i < 5; i++) {
            bool has = valid && i < s.weather.hourly_count;
            vis(v->forecast[i], has);
            vis(v->forecast_time[i], has);
            if (has) {
                auto &h = s.weather.hourly[i];
                snprintf(a, sizeof a, "%.0f°", h.temperature_c);
                txt(v->forecast[i], a);
                time_format(a, sizeof a, h.utc_seconds,
                            s.weather.offset_valid ? s.weather.local_offset_minutes : m.utc_offset_minutes);
                txt(v->forecast_time[i], a);
            }
        }
        if (m.civil_time_valid && s.weather.sunrise_at && s.weather.sunset_at) {
            int span = int(std::min<int64_t>(1440, (s.weather.sunset_at - s.weather.sunrise_at) / 60));
            lv_arc_set_range(v->ring, 0, std::max(1, span));
            lv_arc_set_value(v->ring,
                             int(std::clamp<int64_t>((m.utc_seconds - s.weather.sunrise_at) / 60, 0, span)));
        } else
            lv_arc_set_value(v->ring, 0);
        break;
    }
    case RIO_APP_BATTERY: {
        if (m.device_profile == RIO_PROFILE_WAVESHARE_146) {
            txt(v->detail, "Battery voltage");
            if (m.local_sensors.valid & RIO_SENSOR_VOLTAGE) {
                snprintf(a, sizeof a, "%.2f V", m.local_sensors.battery_mv / 1000.f);
                txt(v->primary, a);
                txt(v->caption, "Charge level not measured");
            } else {
                txt(v->primary, "-- V");
                txt(v->caption, "No local reading");
            }
            txt(v->extra, "ADC terminal voltage");
            lv_arc_set_value(v->ring, 0);
            for (auto *bar : v->route)
                if (bar)
                    vis(bar, false);
            break;
        }
        float bval = -1;
        bool ch = false;
        if (m.local_sensors.valid & RIO_SENSOR_BATTERY)
            bval = m.local_sensors.battery_pct;
        else if (number(s.battery_pct))
            bval = s.battery_pct.value;
        else if (m.battery <= 100 && !m.demo)
            bval = m.battery;
        ch = (m.local_sensors.valid & RIO_SENSOR_CHARGING) ? m.local_sensors.charging
                                                           : (number(s.charging) && s.charging.value > .5f);
        txt(v->detail, ch ? "Charging" : "Battery");
        if (bval >= 0) {
            snprintf(a, sizeof a, "%.0f%%", bval);
            txt(v->primary, a);
            lv_arc_set_value(v->ring, int(bval));
            txt(v->caption, "Measured battery level");
            if (!v->history_count || lv_tick_elaps(v->history_tick) >= 60000) {
                v->history_tick = lv_tick_get();
                if (v->history_count == 16) {
                    memmove(v->battery_history, v->battery_history + 1, 15);
                    --v->history_count;
                }
                v->battery_history[v->history_count++] = uint8_t(bval);
            }
        } else {
            txt(v->primary, "—%");
            txt(v->caption, "Sensor unavailable");
            lv_arc_set_value(v->ring, 0);
        }
        for (unsigned i = 0; i < 16; i++) {
            vis(v->route[i], i < v->history_count);
            if (i < v->history_count) {
                int h = std::max(2, int(v->battery_history[i]) * 70 / 100);
                move(v->route[i], 108 + 16 * i, 330 - h, 10, h);
            }
        }
        break;
    }
    default:
        break;
    }
}
}

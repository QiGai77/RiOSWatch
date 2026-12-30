// Sensor, workout and history presentation. Unknown or stale device data remains visibly unavailable; no sampling or persistence runs here.
// UI owner only; the model is read-only.
#include "rio_apps_refresh_domains.h"

namespace rio_apps_detail {
void refresh_health(AppView *a, const RioModel *m) {
    char buf[80];
    switch (a->app) {
    case RIO_APP_LEVEL: {
        const auto &s = m->watch_services;
        const auto &local = m->local_sensors;
        const bool local_valid = local.valid & RIO_SENSOR_ACCEL;
        const bool valid =
            local_valid || (m->device_profile != RIO_PROFILE_WAVESHARE_146 && available(s.accel_x_g) &&
                            available(s.accel_y_g) && available(s.accel_z_g));
        const double x = local_valid ? local.accel_x_g : s.accel_x_g.value,
                     y = local_valid ? local.accel_y_g : s.accel_y_g.value,
                     z = local_valid ? local.accel_z_g : s.accel_z_g.value,
                     n = std::sqrt(x * x + y * y + z * z);
        if (a->art[0] && a->art[1]) {
            if (valid && n >= 0.8 && n <= 1.2) {
                lv_obj_remove_flag(a->art[0], LV_OBJ_FLAG_HIDDEN);
                lv_obj_remove_flag(a->art[1], LV_OBJ_FLAG_HIDDEN);
                lv_obj_set_style_transform_rotation(
                    a->art[0],
                    int(std::clamp(std::atan2(x, std::abs(z)) * 1800 / 3.141592653589793, -250., 250.)), 0);
                lv_obj_set_x(a->art[1], 215 + int(std::clamp(x, -0.9, 0.9) * 95));
                lv_obj_set_y(a->art[1], 295 + int(std::clamp(y, -0.9, 0.9) * 45));
            } else {
                lv_obj_add_flag(a->art[0], LV_OBJ_FLAG_HIDDEN);
                lv_obj_add_flag(a->art[1], LV_OBJ_FLAG_HIDDEN);
            }
        }
        if (valid && n >= 0.8 && n <= 1.2) {
            const double deg = std::acos(std::clamp(z / n, -1.0, 1.0)) * 180.0 / 3.141592653589793;
            std::snprintf(buf, sizeof buf, "%.1f", deg);
            numeral(a->primary, buf);
            text(a->detail, local_valid ? "Local IMU" : "Remote reading");
            std::snprintf(buf, sizeof buf, "%.2f / %.2f / %.2f g", x, y, z);
            text(a->service_status, buf);
        } else {
            numeral(a->primary, "--");
            text(a->detail, valid ? "Hold still" : "Sensor unavailable");
            text(a->service_status, "");
        }
        break;
    }
    case RIO_APP_NOISE: {
        const auto &nr = m->watch_services.noise_dbfs;
        const bool nv = (m->local_sensors.valid & RIO_SENSOR_NOISE) || current_or_stale(nr);
        const float noise =
            (m->local_sensors.valid & RIO_SENSOR_NOISE) ? m->local_sensors.noise_dbfs : nr.value;
        for (int i = 0; i < 5; i++)
            if (a->art[i])
                lv_arc_set_value(a->art[i],
                                 nv ? std::clamp(int((noise + 100) / 20 * 100) - i * 100, 0, 100) : 0);
        if (m->local_sensors.valid & RIO_SENSOR_NOISE) {
            std::snprintf(buf, sizeof buf, "%.1f", double(m->local_sensors.noise_dbfs));
            numeral(a->primary, buf);
            text(a->detail, "Local mic digital level");
            break;
        }
        const auto &n = m->watch_services.noise_dbfs;
        if (current_or_stale(n)) {
            std::snprintf(buf, sizeof buf, "%.1f", double(n.value));
            numeral(a->primary, buf);
            text(a->detail, n.status == RIO_DATA_STALE ? "Stale reading" : "Reported reading");
        } else {
            numeral(a->primary, "--");
            text(a->detail, "Sensor unavailable");
        }
        break;
    }
    case RIO_APP_WORKOUT:
    case RIO_APP_HEALTH_HISTORY:
        rio_fitness_view_refresh(a->utility[5], m);
        break;
    case RIO_APP_HEALTH: {
        const auto &s = m->local_sensors;
        if (s.valid & RIO_SENSOR_HEART) {
            std::snprintf(buf, sizeof buf, "%0.f", double(s.heart_bpm));
            text(a->utility[0], buf);
        } else
            text(a->utility[0], "--");
        if (s.valid & RIO_SENSOR_SPO2) {
            std::snprintf(buf, sizeof buf, "%0.f", double(s.spo2_pct));
            text(a->utility[1], buf);
        } else
            text(a->utility[1], "--");
        if (s.valid & RIO_SENSOR_STEPS) {
            std::snprintf(buf, sizeof buf, "%lu", (unsigned long)s.steps_today);
            text(a->utility[2], buf);
        } else
            text(a->utility[2], "--");
        text(a->detail, (s.valid & (RIO_SENSOR_HEART | RIO_SENSOR_SPO2 | RIO_SENSOR_STEPS))
                            ? "Sensor report, not medical advice"
                            : "Requires actual sensors");
        break;
    }
    default:
        break;
    }
}
}

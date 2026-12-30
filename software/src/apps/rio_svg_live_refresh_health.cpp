// Sensor, workout and history presentation. Unknown or stale device data remains visibly unavailable; no sampling or persistence runs here.
// UI owner only; the model is read-only.
#include "rio_svg_live_refresh_domains.h"

namespace rio_svg_live_apps {
void refresh_health(View *v, const RioModel &m) {
    char a[128];
    const auto &s = m.watch_services;
    switch (m.app) {
    case RIO_APP_HEALTH: {
        bool ok = m.local_sensors.valid & RIO_SENSOR_HEART;
        float hr = m.local_sensors.heart_bpm;
        if (ok) {
            snprintf(a, sizeof a, "%.0f", hr);
            txt(v->primary, a);
            lv_arc_set_value(v->ring, int(std::clamp(hr, 0.f, 220.f)));
            txt(v->detail, "BPM · measured");
        } else {
            txt(v->primary, "—");
            txt(v->detail, "Heart sensor unavailable");
            lv_arc_set_value(v->ring, 0);
        }
        snprintf(a, sizeof a, "SpO₂ %s",
                 m.local_sensors.valid & RIO_SENSOR_SPO2 ? "measured" : "unavailable");
        if (m.local_sensors.valid & RIO_SENSOR_SPO2)
            snprintf(a, sizeof a, "SpO₂ %.0f%%", m.local_sensors.spo2_pct);
        txt(v->caption, a);
        break;
    }
    case RIO_APP_NOISE: {
        bool ok = (m.local_sensors.valid & RIO_SENSOR_NOISE) || number(s.noise_dbfs);
        float x =
            (m.local_sensors.valid & RIO_SENSOR_NOISE) ? m.local_sensors.noise_dbfs : s.noise_dbfs.value;
        if (ok) {
            snprintf(a, sizeof a, "%.1f", x);
            txt(v->primary, a);
            txt(v->detail, "dBFS · measured");
            for (int i = 0; i < 5; i++)
                lv_arc_set_value(v->rings[i], int(std::clamp(x + 160.f, 0.f, 160.f)));
        } else {
            txt(v->primary, "—");
            txt(v->detail, "Microphone unavailable");
            for (auto *o : v->rings)
                lv_arc_set_value(o, 0);
        }
        break;
    }
    case RIO_APP_LEVEL: {
        bool ok = m.local_sensors.valid & RIO_SENSOR_ACCEL;
        float x = m.local_sensors.accel_x_g, y = m.local_sensors.accel_y_g, z = m.local_sensors.accel_z_g;
        if (!ok && m.device_profile != RIO_PROFILE_WAVESHARE_146 && number(s.accel_x_g) &&
            number(s.accel_y_g) && number(s.accel_z_g)) {
            ok = true;
            x = s.accel_x_g.value;
            y = s.accel_y_g.value;
            z = s.accel_z_g.value;
        }
        const float norm = std::sqrt(x * x + y * y + z * z);
        if (ok && norm >= .8f && norm <= 1.2f) {
            float deg = std::acos(std::clamp(z / norm, -1.f, 1.f)) * 180.f / 3.14159265f;
            snprintf(a, sizeof a, "%.1f°", deg);
            txt(v->primary, a);
            txt(v->detail, (m.local_sensors.valid & RIO_SENSOR_ACCEL) ? "Local IMU" : "Remote reading");
            lv_obj_set_pos(v->bubble, 217 + int(std::clamp(x, -1.f, 1.f) * 88),
                           217 + int(std::clamp(y, -1.f, 1.f) * 88));
            lv_obj_set_y(v->visual, 233 + int(std::clamp(y, -1.f, 1.f) * 90));
            vis(v->visual, true);
            vis(v->bubble, true);
        } else {
            txt(v->primary, "—°");
            txt(v->detail, ok ? "Hold still" : "Accelerometer unavailable");
            vis(v->visual, false);
            vis(v->bubble, false);
        }
        break;
    }
    case RIO_APP_WORKOUT: {
        const auto &f = m.fitness;
        const auto &h = f.history_open ? f.history : f.current;
        if (h.distance_valid) {
            snprintf(a, sizeof a, "%.2f km", h.distance_cm / 100000.f);
            txt(v->primary, a);
        } else
            txt(v->primary, "— km");
        const char *mode = f.mode == RIO_WORKOUT_RUN ? "Run" : f.mode == RIO_WORKOUT_CYCLE ? "Cycle" : "Walk";
        snprintf(a, sizeof a, "%s · %s", mode, f.status[0] ? f.status : "Ready");
        txt(v->detail, a);
        if (f.pace_valid)
            snprintf(a, sizeof a, "%lu'%02lu\"", (unsigned long)f.pace_sec_km / 60,
                     (unsigned long)f.pace_sec_km % 60);
        else
            strcpy(a, "—");
        txt(v->metric[0], a);
        if (m.local_sensors.valid & RIO_SENSOR_HEART)
            snprintf(a, sizeof a, "%.0f", m.local_sensors.heart_bpm);
        else
            strcpy(a, "—");
        txt(v->metric[1], a);
        fmt_time(a, sizeof a, h.active_seconds);
        txt(v->metric[2], a);
        lv_arc_set_value(v->ring, 0); // no fixed fictitious goal
        RioRoutePoint pts[RIO_FITNESS_POINTS]{};
        size_t n = rio_app_fitness_copy_route(pts, RIO_FITNESS_POINTS);
        double lx = 0, hx = 0, ly = 0, hy = 0;
        if (n) {
            lx = hx = pts[0].lon_e6;
            ly = hy = pts[0].lat_e6;
            for (size_t i = 1; i < n; i++) {
                lx = std::min(lx, double(pts[i].lon_e6));
                hx = std::max(hx, double(pts[i].lon_e6));
                ly = std::min(ly, double(pts[i].lat_e6));
                hy = std::max(hy, double(pts[i].lat_e6));
            }
        }
        double span = std::max({hx - lx, hy - ly, 1.0});
        for (unsigned i = 0; i < RIO_FITNESS_POINTS; i++) {
            bool seg = i + 1 < n && !pts[i + 1].break_before;
            vis(v->route[i], seg);
            if (seg) {
                for (unsigned j = 0; j < 2; j++)
                    v->route_points[i][j] = {int(233 + (pts[i + j].lon_e6 - (lx + hx) / 2) * 156 / span),
                                             int(226 - (pts[i + j].lat_e6 - (ly + hy) / 2) * 156 / span)};
                lv_line_set_points(v->route[i], v->route_points[i], 2);
            }
        }
        bool active = f.state != RIO_WORKOUT_IDLE;
        vis(v->ctrl[2], !active);
        vis(v->ctrl[4], active);
        enable(v->ctrl[0], !active && !f.history_open);
        txt(v->ct[1], f.state == RIO_WORKOUT_RUNNING  ? "Pause"
                      : f.state == RIO_WORKOUT_PAUSED ? "Resume"
                                                      : "Start");
        txt(v->ct[3], f.history_open ? "Close history" : "History");
        enable(v->ctrl[3], !active);
        break;
    }
    default:
        break;
    }
}
}

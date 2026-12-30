// Native view implementation, separated by responsibility.
#include "rio_svg_live_apps_internal.h"

namespace rio_svg_live_apps {
void refresh(View *v, const RioModel &m) {
    if (!v)
        return;
    v->m = m;
    char a[128], b[128], p[48];
    const auto &s = m.watch_services;
    switch (m.app) {
    case RIO_APP_TIMER:
        fmt_time(a, sizeof a, m.timer_seconds);
        txt(v->primary, a);
        txt(v->detail, m.timer_ringing   ? "Time is up"
                       : m.timer_running ? "Counting down"
                       : m.timer_active  ? "Paused · tap + / − to adjust"
                                         : "Timer · tap + / − to adjust");
        v->fraction = m.timer_total_seconds ? float(m.timer_seconds) / m.timer_total_seconds : 1.f;
        lv_obj_invalidate(v->visual);
        txt(v->ct[1], m.timer_ringing ? "Dismiss" : m.timer_running ? "Pause" : "Start");
        enable(v->ctrl[0], !m.timer_running && !m.timer_ringing);
        enable(v->ctrl[2], !m.timer_running && !m.timer_ringing);
        if (m.device_profile == RIO_PROFILE_WAVESHARE_146)
            enable(v->ctrl[1], m.timer_seconds || m.timer_ringing);
        break;
    case RIO_APP_ALARM:
        snprintf(a, sizeof a, "%02u:%02u", m.alarm_minutes / 60, m.alarm_minutes % 60);
        txt(v->primary, a);
        txt(v->detail, m.alarm_ringing   ? "Alarm ringing"
                       : m.alarm_enabled ? "Daily alarm enabled"
                                         : "Daily alarm off");
        txt(v->ct[1], m.alarm_ringing ? "Dismiss" : m.alarm_enabled ? "Disable" : "Enable");
        break;
    case RIO_APP_STOPWATCH: {
        const bool limited = rio_daily::stopwatch_limit_reached(m.stopwatch_seconds, m.stopwatch_centi);
        if (m.stopwatch_seconds >= 3600)
            snprintf(a, sizeof a, "%lu:%02lu:%02lu.%02u", (unsigned long)m.stopwatch_seconds / 3600,
                     (unsigned long)m.stopwatch_seconds / 60 % 60, (unsigned long)m.stopwatch_seconds % 60,
                     unsigned(m.stopwatch_centi));
        else
            snprintf(a, sizeof a, "%02lu:%02lu.%02u", (unsigned long)m.stopwatch_seconds / 60,
                     (unsigned long)m.stopwatch_seconds % 60, unsigned(m.stopwatch_centi));
        txt(v->primary, a);
        snprintf(a, sizeof a, "%u recorded laps", unsigned(m.stopwatch_lap_count));
        txt(v->detail, limited ? "Limit reached · Reset" : a);
        for (unsigned i = 0; i < 5; i++) {
            const bool valid = i < m.stopwatch_lap_count || i == m.stopwatch_lap_count;
            vis(v->rings[i], valid);
            const auto dur = i < m.stopwatch_lap_count
                                 ? m.stopwatch_laps[i]
                                 : m.stopwatch_seconds * 100 + m.stopwatch_centi - m.stopwatch_lap_base;
            lv_arc_set_value(v->rings[i], int((dur / 10) % 3600));
        }
        txt(v->ct[1], m.stopwatch_running ? "Pause" : "Start");
        enable(v->ctrl[0], m.stopwatch_running);
        enable(v->ctrl[1], !limited);
        break;
    }
    case RIO_APP_CALENDAR: {
        int next = -1;
        for (unsigned i = 0; i < RIO_MAX_EVENTS; i++) {
            bool valid =
                s.calendar_status == RIO_DATA_AVAILABLE && i < s.calendar_count && m.civil_time_valid;
            vis(v->rim_event[i], valid);
            if (valid) {
                auto &e = s.calendar[i];
                if (next < 0 && e.ends_at > m.utc_seconds)
                    next = i;
                int start = local_min(e.starts_at, m.utc_offset_minutes),
                    end = local_min(e.ends_at, m.utc_offset_minutes);
                lv_arc_set_bg_angles(v->rim_event[i], 0, 360);
                lv_arc_set_angles(v->rim_event[i], start / 4, std::max(start + 1, end) / 4);
            }
        }
        if (next >= 0) {
            auto &e = s.calendar[next];
            txt(v->primary, e.title);
            char st[16], en[16];
            time_format(st, sizeof st, e.starts_at, m.utc_offset_minutes);
            time_format(en, sizeof en, e.ends_at, m.utc_offset_minutes);
            snprintf(a, sizeof a, "%s – %s", st, en);
            txt(v->caption, a);
            snprintf(a, sizeof a, "%u calendar events", s.calendar_count);
            txt(v->extra, a);
            txt(v->detail, e.starts_at <= m.utc_seconds ? "IN PROGRESS" : "NEXT");
        } else {
            txt(v->primary,
                s.calendar_status == RIO_DATA_AVAILABLE ? "No upcoming events" : "Calendar unavailable");
            txt(v->caption, "");
            txt(v->extra, "");
            txt(v->detail, "Calendar");
        }
        bool agenda = m.calendar_agenda && s.calendar_status == RIO_DATA_AVAILABLE && s.calendar_count;
        for (auto *o : {v->primary, v->detail, v->caption, v->extra})
            vis(o, !agenda);
        for (unsigned i = 0; i < RIO_MAX_EVENTS; i++) {
            bool show = agenda && i < s.calendar_count;
            vis(v->agenda[i], show);
            if (show) {
                auto &e = s.calendar[i];
                char st[16];
                time_format(st, sizeof st, e.starts_at, m.civil_time_valid ? m.utc_offset_minutes : 0);
                snprintf(a, sizeof a, "%s%s  %s", st, m.civil_time_valid ? "" : " UTC", e.title);
                txt(v->agenda[i], a);
            }
        }
        txt(v->ct[0], m.calendar_agenda ? "Overview" : "Agenda");
        break;
    }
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
    case RIO_APP_MUSIC:
    case RIO_APP_LOCAL_MUSIC: {
        bool playing = false, source_available = false, speaker_busy = false;
        uint32_t pos = 0, dur = 0;
        if (m.app == RIO_APP_LOCAL_MUSIC) {
            auto l = rio_local_view();
            playing = l.state == RioPlayState::Playing;
            speaker_busy = l.speaker_busy;
            if (l.track) {
                source_available = true;
                txt(v->primary, l.track->title);
                txt(v->detail, speaker_busy                     ? "Speaker busy"
                               : l.state == RioPlayState::Error ? "Audio read failed"
                                                                : l.track->artist);
                pos = l.position_ms;
                dur = l.duration_ms;
            } else {
                txt(v->primary, "No local track");
                txt(v->detail, "Add authorized local audio");
            }
        } else if (s.music_status == RIO_DATA_AVAILABLE && s.music_selected_valid) {
            source_available = m.online && !m.demo;
            playing = s.music_playing;
            txt(v->primary, s.music_selected.title);
            txt(v->detail, s.music_selected.artist);
            dur = s.music_selected.duration_ms;
            if (s.music_position_ms >= 0)
                pos = uint32_t(s.music_position_ms);
        } else {
            txt(v->primary, "No music source");
            txt(v->detail, "Connect music service");
        }
        lv_arc_set_value(v->ring, dur ? int(std::min<uint64_t>(100, uint64_t(pos) * 100 / dur)) : 0);
        txt(v->ct[1], playing ? "Pause" : "Play");
        if (m.device_profile == RIO_PROFILE_WAVESHARE_146)
            for (unsigned i = 0; i < 4; i++)
                enable(v->ctrl[i], rio_music_control_enabled(source_available, i == 1, speaker_busy));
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
    case RIO_APP_WORLD_CLOCK:
        if (m.civil_time_valid) {
            time_format(a, sizeof a, m.utc_seconds, m.utc_offset_minutes);
            txt(v->primary, a);
            char utc[16], bj[16], tokyo[16];
            time_format(utc, sizeof utc, m.utc_seconds, 0);
            time_format(bj, sizeof bj, m.utc_seconds, 480);
            time_format(tokyo, sizeof tokyo, m.utc_seconds, 540);
            snprintf(a, sizeof a, "UTC %s · Beijing %s", utc, bj);
            txt(v->caption, a);
            snprintf(a, sizeof a, "Tokyo %s", tokyo);
            txt(v->extra, a);
            lv_arc_set_value(v->ring, local_min(m.utc_seconds, m.utc_offset_minutes));
        } else {
            txt(v->primary, "--:--");
            txt(v->caption, "Clock unavailable");
            txt(v->extra, "");
        }
        break;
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
    case RIO_APP_PHONE: {
        const auto &f = s.phone;
        txt(v->primary, f.state == RIO_CALL_RINGING  ? "Incoming call"
                        : f.state == RIO_CALL_ACTIVE ? "Call active"
                        : f.connected                ? "Phone connected"
                                                     : "Phone unavailable");
        txt(v->detail, f.connected ? "Paired phone" : "Pair in companion");
        txt(v->caption, f.pending ? "Waiting for phone" : f.control ? "Controls available" : "");
        enable(v->ctrl[0], rio_phone_can_answer(&f));
        enable(v->ctrl[1], rio_phone_can_hangup(&f));
        break;
    }
    default:
        break;
    }
}

}

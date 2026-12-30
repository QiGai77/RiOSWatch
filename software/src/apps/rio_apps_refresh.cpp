// Native view implementation, separated by responsibility.
#include "rio_apps_internal.h"

namespace rio_apps_detail {
void update_primary_binding(AppView *a, bool ringing) {
    for (size_t i = 0; i < a->used; i++) {
        auto &b = a->binding[i];
        if (b.action == RIO_ACT_APP_ACTION && (b.value >> 16) == (uint32_t)a->app &&
            ((b.value & 0xFFFFu) == 1 || (b.value & 0xFFFFu) == 5))
            b.value = enc(a->app, ringing ? 5 : 1);
    }
}

void update(AppView *a, const RioModel *m) {
    text(a->clock, m->time[0] ? m->time : "--:--");
    if (a->page == RIO_APPS) {
        gallery_focus(a, m->app_focus);
        return;
    }
    char buf[80];
    switch (a->app) {
    case RIO_APP_CLOCK:
        numeral(a->primary, m->time[0] ? m->time : "--:--");
        text(a->secondary, m->date[0] ? m->date : "Date not synced");
        break;
    case RIO_APP_TIMER: {
        std::snprintf(buf, sizeof buf, "%02u:%02u", unsigned(m->timer_seconds) / 60,
                      unsigned(m->timer_seconds) % 60);
        numeral(a->primary, buf);
        const float sand =
            std::clamp(float(m->timer_seconds) / std::max<uint32_t>(1u, a->timer_max), 0.f, 1.f);
        if (a->sand != sand) {
            a->sand = sand;
            lv_obj_invalidate(a->art[0]);
        }
        if (a->art[1]) {
            if (m->timer_running)
                lv_obj_remove_flag(a->art[1], LV_OBJ_FLAG_HIDDEN);
            else
                lv_obj_add_flag(a->art[1], LV_OBJ_FLAG_HIDDEN);
        }
        if (!m->timer_running)
            a->timer_max = std::max<unsigned>(m->timer_seconds, 1);
        if (a->arc) {
            lv_arc_set_range(a->arc, 0, std::max<unsigned>(a->timer_max, 1));
            lv_arc_set_value(a->arc, std::min<unsigned>(m->timer_seconds, a->timer_max));
        }
        text(a->secondary, m->timer_ringing   ? "Time is up"
                           : m->timer_running ? "Counting down"
                                              : "Adjust countdown");
        text(a->action_text, m->timer_ringing ? "Dismiss" : m->timer_running ? "Pause" : "Start");
        update_primary_binding(a, m->timer_ringing);
        if (a->plus && a->minus) {
            if (m->timer_running || m->timer_ringing) {
                lv_obj_add_state(a->plus, LV_STATE_DISABLED);
                lv_obj_add_state(a->minus, LV_STATE_DISABLED);
            } else {
                lv_obj_remove_state(a->plus, LV_STATE_DISABLED);
                lv_obj_remove_state(a->minus, LV_STATE_DISABLED);
            }
        }
        break;
    }
    case RIO_APP_STOPWATCH:
        for (int i = 0; i < 4; i++)
            if (a->art[i])
                lv_arc_set_value(a->art[i], std::clamp(int(m->stopwatch_seconds) - i * 60, 0, 60) * 100 / 60);
        if (m->stopwatch_seconds >= 3600)
            std::snprintf(buf, sizeof buf, "%u:%02u:%02u", unsigned(m->stopwatch_seconds / 3600),
                          unsigned(m->stopwatch_seconds / 60 % 60), unsigned(m->stopwatch_seconds % 60));
        else
            std::snprintf(buf, sizeof buf, "%02u:%02u", unsigned(m->stopwatch_seconds / 60),
                          unsigned(m->stopwatch_seconds % 60));
        numeral(a->primary, buf);
        {
            const bool limited = rio_daily::stopwatch_limit_reached(m->stopwatch_seconds, m->stopwatch_centi);
            text(a->secondary, limited                ? "Limit reached · Reset"
                               : m->stopwatch_running ? "Running"
                                                      : "Elapsed time");
            text(a->action_text, m->stopwatch_running ? "Pause" : "Start");
            control_enabled(lv_obj_get_parent(a->action_text), !limited);
        }
        break;
    case RIO_APP_ALARM:
        std::snprintf(buf, sizeof buf, "%02u:%02u", unsigned(m->alarm_minutes % 1440 / 60),
                      unsigned(m->alarm_minutes % 60));
        numeral(a->primary, buf);
        text(a->secondary, m->alarm_ringing   ? "Alarm ringing"
                           : m->alarm_enabled ? "Every day • On"
                                              : "Every day • Off");
        text(a->action_text, m->alarm_ringing ? "Dismiss" : m->alarm_enabled ? "Disable" : "Enable");
        update_primary_binding(a, m->alarm_ringing);
        break;
    case RIO_APP_SETTINGS:
        std::snprintf(buf, sizeof buf, "%s %u%%", m->muted ? "Muted" : "Sound", unsigned(m->volume));
        text(a->secondary, buf);
        text(a->action_text, m->muted ? "Unmute" : "Mute");
        break;
    case RIO_APP_MUSIC: {
        if (!a->service_layout) {
            text(a->primary, m->track[0] ? m->track : "No track");
            text(a->secondary, m->artist[0] ? m->artist : "Pair your phone");
            text(a->action_text, m->playing ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
            break;
        }
        const auto &s = m->watch_services;
        const bool live = s.music_status == RIO_DATA_AVAILABLE;
        const bool selected = live && s.music_selected_valid;
        if (a->art[0])
            lv_arc_set_value(
                a->art[0],
                selected && s.music_selected.duration_ms && s.music_position_ms >= 0
                    ? std::clamp(int(100.0 * s.music_position_ms / s.music_selected.duration_ms), 0, 100)
                    : 0);
        text(a->primary, selected ? s.music_selected.title : "No track");
        text(a->secondary, selected ? s.music_selected.artist : live ? "Choose a track" : "Pair your phone");
        if (selected && s.music_selected.duration_ms) {
            const unsigned d = s.music_selected.duration_ms / 1000;
            if (s.music_position_ms < 0)
                std::snprintf(buf, sizeof buf, "--:-- / %u:%02u", d / 60, d % 60);
            else {
                unsigned t = unsigned(s.music_position_ms / 1000);
                std::snprintf(buf, sizeof buf, "%u:%02u / %u:%02u", t / 60, t % 60, d / 60, d % 60);
            }
            text(a->detail, buf);
        } else
            text(a->detail, "");
        text(a->action_text, live && s.music_playing ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
        if (live && s.music_volume <= 100) {
            std::snprintf(buf, sizeof buf, "%u%%", s.music_volume);
            text(a->service_status, buf);
        } else
            text(a->service_status, "--%");
        for (int i = 0; i < 5; ++i)
            control_enabled(a->service_controls[i], live && (i < 3 ? selected : s.music_volume <= 100));
        for (unsigned i = 0; i < 8; ++i) {
            bool v = live && i < s.playlist_count;
            show_row(a, i, v, v ? s.playlist[i].id : 0, v);
            if (v) {
                text(a->service_titles[i], s.playlist[i].title);
                text(a->service_bodies[i], s.playlist[i].artist);
            }
        }
        if (a->service_end)
            lv_obj_set_y(a->service_end, live && s.playlist_count ? int(s.playlist_count) * 73 + 38 : 0);
        break;
    }
    case RIO_APP_WEATHER: {
        const auto &w = m->watch_services.weather;
        control_enabled(a->utility[0], m->online && !m->demo);
        if (w.status == RIO_DATA_UNAVAILABLE || (w.status == RIO_DATA_STALE && !w.location[0])) {
            numeral(a->primary, "--");
            text(a->secondary, w.status == RIO_DATA_STALE ? "Weather stale" : "No weather data");
            text(a->detail, w.status == RIO_DATA_STALE ? "Needs refresh" : "Connect a provider");
            text(a->service_status, w.status == RIO_DATA_STALE ? "Open-Meteo" : "");
        } else {
            std::snprintf(buf, sizeof buf, "%.1f", double(w.temperature_c));
            numeral(a->primary, buf);
            text(a->secondary, w.location);
            text(a->detail, w.description[0] ? w.description : "Temperature in Celsius");
            text(a->service_status,
                 w.status == RIO_DATA_STALE ? "Open-Meteo • stale • °C" : "Open-Meteo • °C");
        }
        break;
    }
    case RIO_APP_NOTIFICATIONS: {
        const auto &s = m->watch_services;
        const bool live = s.notifications_status == RIO_DATA_AVAILABLE;
        if (live && s.notification_count) {
            std::snprintf(buf, sizeof buf, "%u unread", s.unread);
            text(a->service_status, buf);
        } else
            text(a->service_status, "");
        const bool empty = !live || s.notification_count == 0;
        for (auto *o : {a->utility[0], a->primary, a->secondary}) {
            if (empty)
                lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
            else
                lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
        }
        text(a->primary, live                                       ? "All caught up"
                         : !m->online                               ? "Gateway offline"
                         : s.notifications_status == RIO_DATA_STALE ? "Notifications stale"
                                                                    : "Not available");
        if (!m->online && m->offline_cue_count) {
            std::snprintf(buf, sizeof buf, "%u saved offline cues", unsigned(m->offline_cue_count));
            text(a->secondary, buf);
        } else
            text(a->secondary, live         ? "Task updates and reminders appear here."
                               : !m->online ? "Reconnect the RIO gateway."
                               : s.notifications_status == RIO_DATA_STALE ? "Waiting for a current snapshot."
                                                                          : "No notification service data.");
        for (unsigned i = 0; i < 8; ++i) {
            const bool v = live && i < s.notification_count;
            show_row(a, i, v, v ? s.notifications[i].id : 0, v && !s.notifications[i].read);
            if (v) {
                auto &n = s.notifications[i];
                text(a->service_titles[i], n.title);
                text(a->service_bodies[i], n.body);
                char arrived[32]{};
                std::snprintf(buf, sizeof buf, "%s\n%s", n.app[0] ? n.app : "Unknown source",
                              notice_time(m, n.received_at, arrived, sizeof arrived));
                text(a->service_meta[i], buf);
                if (a->notification_cta[i]) {
                    auto *c = lv_obj_get_child(a->notification_cta[i], 0);
                    text(c, n.read ? "Read" : "Mark read");
                }
            }
        }
        if (a->service_end)
            lv_obj_set_y(a->service_end,
                         live && s.notification_count ? int(s.notification_count) * 187 + 70 : 0);
        break;
    }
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
    case RIO_APP_LOCAL_MUSIC: {
        const auto v = rio_local_view();
        if (a->art[0])
            lv_arc_set_value(a->art[0], v.duration_ms
                                            ? std::clamp(int(100.0 * v.position_ms / v.duration_ms), 0, 100)
                                            : 0);
        if (v.track && v.track->cover) {
            lv_image_set_src(a->utility[0], v.track->cover);
            lv_obj_remove_flag(a->utility[0], LV_OBJ_FLAG_HIDDEN);
        } else
            lv_obj_add_flag(a->utility[0], LV_OBJ_FLAG_HIDDEN);
        text(a->primary, v.track ? v.track->title : "No local playlist");
        text(a->secondary, v.track ? v.track->artist : "Select files on your device");
        text(a->detail, v.speaker_busy                   ? "Speaker busy · voice or alert"
                        : v.state == RioPlayState::Error ? "Audio unavailable"
                                                         : v.lyric);
        unsigned t = v.position_ms / 1000, d = v.duration_ms / 1000;
        std::snprintf(buf, sizeof buf, "%u / %u    %u:%02u / %u:%02u", v.index + 1, v.count, t / 60, t % 60,
                      d / 60, d % 60);
        text(a->service_status, v.track ? buf : "");
        text(a->action_text, v.state == RioPlayState::Playing ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
        for (int i = 0; i < 4; i++)
            control_enabled(a->service_controls[i], rio_music_control_enabled(v.track != nullptr, i == 1, v.speaker_busy));
        break;
    }
    case RIO_APP_CAMERA: {
        const bool live = m->online && !m->demo;
        const bool linked = live && m->watch_services_seq && m->watch_services.phone.connected;
        text(a->primary, !live                    ? "Gateway offline"
                         : !m->watch_services_seq ? "Phone status unknown"
                         : linked                 ? "Phone connected"
                                                  : "Phone not connected");
        text(a->secondary, linked  ? "Remote shutter is not available on this watch."
                           : !live ? "Reconnect to check phone status."
                                   : "Connect the RiOS phone companion.");
        text(a->detail, "No camera access");
        break;
    }
    case RIO_APP_PHONE: {
        const auto &p = m->watch_services.phone;
        const char *states[] = {"Unavailable", "No ongoing call", "Incoming call",
                                "In call",     "On hold",         "Dialing"};
        const bool live = m->online && !m->demo && m->watch_services_seq;
        text(a->primary, !m->online || m->demo                        ? "Gateway offline"
                         : !m->watch_services_seq                     ? "Status unknown"
                         : p.connected && p.state <= RIO_CALL_DIALING ? states[p.state]
                                                                      : "Not linked");
        const char *reason = p.link_state == RIO_PHONE_LINK_LEASE_EXPIRED    ? "Lease expired. Pair again"
                             : p.link_state == RIO_PHONE_LINK_HEARTBEAT_LOST ? "Link lost. Pair again"
                             : p.link_state == RIO_PHONE_LINK_REVOKED        ? "Access revoked"
                                                                             : "Open RiOS companion";
        text(a->detail, !live          ? "Reconnect to check"
                        : !p.connected ? reason
                        : p.pending    ? "Confirm on phone"
                        : p.control    ? "Review the actual call"
                                       : "Status only");
        if (live && p.connected && p.link_state == RIO_PHONE_LINK_CONNECTED && !p.control && !p.pending) {
            if (p.lease_seconds < 60)
                text(a->service_status, "Lease under 1 min");
            else {
                std::snprintf(buf, sizeof buf, "Lease %u min left", unsigned((p.lease_seconds + 59) / 60));
                text(a->service_status, buf);
            }
        } else
            text(a->service_status, live && p.connected ? "Local phone approval required" : "");
        control_enabled(a->service_controls[0], live && rio_phone_can_answer(&p));
        control_enabled(a->service_controls[1], live && rio_phone_can_hangup(&p));
        a->binding[a->service_bindings[0]].value = m->watch_services_seq;
        a->binding[a->service_bindings[1]].value = m->watch_services_seq;
        break;
    }
    case RIO_APP_AUTOMATIONS: {
        const auto &x = m->watch_services.automations;
        const bool live = m->online && !m->demo && m->watch_services_seq && rio_automation_valid(&x);
        if (live) {
            std::snprintf(buf, sizeof buf, "%u", unsigned(x.schedules));
            text(a->primary, buf);
            std::snprintf(buf, sizeof buf, "%u", unsigned(x.hooks));
            text(a->utility[0], buf);
            if (x.next_in_s < 0)
                text(a->detail, "No upcoming schedule");
            else if (x.next_in_s < 60)
                text(a->detail, "Next: under 1 min");
            else if (x.next_in_s < 3600) {
                std::snprintf(buf, sizeof buf, "Next: %u min", unsigned(x.next_in_s / 60));
                text(a->detail, buf);
            } else if (x.next_in_s < 86400) {
                std::snprintf(buf, sizeof buf, "Next: %uh %um", unsigned(x.next_in_s / 3600),
                              unsigned(x.next_in_s / 60 % 60));
                text(a->detail, buf);
            } else {
                std::snprintf(buf, sizeof buf, "Next: %u days", unsigned(x.next_in_s / 86400));
                text(a->detail, buf);
            }
            std::snprintf(buf, sizeof buf, "%u pending jobs", unsigned(x.pending));
            text(a->service_status, buf);
        } else {
            text(a->primary, "--");
            text(a->utility[0], "--");
            text(a->detail, "Automations unavailable");
            text(a->service_status, "Reconnect gateway");
        }
        break;
    }
    case RIO_APP_SKILLS: {
        const bool live = m->online && !m->demo && m->watch_services_seq;
        const auto &s = m->watch_services.skills;
        if (!live)
            text(a->service_status, "Gateway offline");
        else if (s.state == RIO_SKILLS_NOT_CONFIGURED)
            text(a->service_status, "Configure skills on PC");
        else if (s.state != RIO_SKILLS_CONFIGURED)
            text(a->service_status, "Skills unavailable");
        else {
            std::snprintf(buf, sizeof buf, "%u%s selected skills", unsigned(s.count), s.truncated ? "+" : "");
            text(a->service_status, buf);
        }
        for (unsigned i = 0; i < RIO_MAX_SKILLS; ++i) {
            const bool show = live && s.state == RIO_SKILLS_CONFIGURED && i < s.count;
            if (show) {
                lv_obj_remove_flag(a->service_rows[i], LV_OBJ_FLAG_HIDDEN);
                text(a->service_titles[i], s.aliases[i]);
            } else
                lv_obj_add_flag(a->service_rows[i], LV_OBJ_FLAG_HIDDEN);
        }
        text(a->detail, live && s.state == RIO_SKILLS_CONFIGURED
                            ? (s.truncated ? "More on PC. Say: skill name" : "Say: skill name + task")
                            : "");
        control_enabled(a->service_controls[0], live && s.state == RIO_SKILLS_CONFIGURED && s.count > 0);
        break;
    }
    case RIO_APP_CONNECTORS: {
        const bool live = m->online && !m->demo && m->watch_services_seq;
        const char *states[] = {"Unknown",     "Unavailable", "Not configured",
                                "Not checked", "Connected",   "Reauthorize"};
        for (unsigned i = 0; i < RIO_CONNECTOR_COUNT; ++i) {
            unsigned c = unsigned(m->watch_services.connectors[i]);
            if (c > RIO_CONNECTOR_REAUTHORIZE)
                c = RIO_CONNECTOR_UNKNOWN;
            text(a->service_meta[i], !live ? "Offline" : states[c]);
            if (a->service_meta[i])
                lv_obj_set_style_text_color(a->service_meta[i],
                                            rio_theme::color(live && c == RIO_CONNECTOR_VERIFIED ? GREEN
                                                             : live && (c == RIO_CONNECTOR_UNVERIFIED ||
                                                                        c == RIO_CONNECTOR_REAUTHORIZE)
                                                                 ? YELLOW
                                                                 : MUTED),
                                            0);
        }
        text(a->service_status, live ? "Owner-approved. Setup on PC" : "Reconnect the gateway");
        control_enabled(a->service_controls[0], live);
        break;
    }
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
    case RIO_APP_WORLD_CLOCK: {
        std::time_t now{};
        std::tm t{};
        for (int i = 0; i < 3; i++) {
            if (valid_time(m, now, t)) {
                std::time_t shifted = now + (i == 0 ? 0 : i == 1 ? 8 : 9) * 3600;
                auto *utc = std::gmtime(&shifted);
                if (utc) {
                    std::snprintf(buf, sizeof buf, "%02d:%02d", utc->tm_hour, utc->tm_min);
                    text(a->zones[i], buf);
                } else
                    text(a->zones[i], "--:--");
            } else
                text(a->zones[i], "Sync time");
        }
        break;
    }
    case RIO_APP_CALENDAR: {
        if (a->agenda != m->calendar_agenda) {
            build(a, m);
            update(a, m);
            break;
        }
        if (a->art[0]) {
            std::time_t now{};
            std::tm tm{};
            const bool valid = valid_time(m, now, tm);
            lv_arc_set_value(a->art[0], valid ? (tm.tm_hour * 60 + tm.tm_min) * 100 / 1440 : 0);
            const int64_t day = int64_t(now) - tm.tm_hour * 3600 - tm.tm_min * 60 - tm.tm_sec;
            for (int i = 0; i < RIO_MAX_EVENTS && i < 8; ++i) {
                auto *ring = a->art[i + 1];
                if (!ring)
                    continue;
                const auto &svc = m->watch_services;
                const auto &ev = svc.calendar[i];
                if (!valid || svc.calendar_status != RIO_DATA_AVAILABLE || i >= svc.calendar_count ||
                    ev.ends_at <= day || ev.starts_at >= day + 86400) {
                    lv_obj_add_flag(ring, LV_OBJ_FLAG_HIDDEN);
                    continue;
                }
                const int start = int(std::clamp<int64_t>(ev.starts_at - day, 0, 86400) * 360 / 86400);
                const int end = int(std::clamp<int64_t>(ev.ends_at - day, 0, 86400) * 360 / 86400);
                lv_arc_set_bg_angles(ring, start, std::min(360, std::max(start + 1, end)));
                lv_obj_remove_flag(ring, LV_OBJ_FLAG_HIDDEN);
            }
        }
        if (a->agenda) {
            const auto &svc = m->watch_services;
            const bool live = svc.calendar_status == RIO_DATA_AVAILABLE;
            text(a->service_status, !live                 ? "No calendar import"
                                    : !svc.calendar_count ? "No upcoming events"
                                                          : "Upcoming events");
            for (unsigned i = 0; i < RIO_MAX_EVENTS; i++) {
                auto *row = a->service_rows[i];
                if (!row)
                    continue;
                if (!live || i >= svc.calendar_count) {
                    lv_obj_add_flag(row, LV_OBJ_FLAG_HIDDEN);
                    continue;
                }
                lv_obj_remove_flag(row, LV_OBJ_FLAG_HIDDEN);
                const auto &e = svc.calendar[i];
                text(a->service_titles[i], e.title);
                const int offset = m->civil_time_valid ? m->utc_offset_minutes : 0;
                std::time_t stamp = std::time_t(e.starts_at + int64_t(offset) * 60);
                auto *t = std::gmtime(&stamp);
                if (t)
                    std::snprintf(buf, sizeof buf, "%02d/%02d  %02d:%02d %s", t->tm_mon + 1, t->tm_mday,
                                  t->tm_hour, t->tm_min, m->civil_time_valid ? "local" : "UTC");
                else
                    std::snprintf(buf, sizeof buf, "Time unavailable");
                text(a->service_bodies[i], buf);
            }
            break;
        }
#if LV_USE_CALENDAR
        std::time_t now{};
        std::tm t{};
        const bool synced = valid_time(m, now, t);
        if (synced != bool(a->calendar)) {
            build(a, m);
            break;
        }
        if (synced && a->calendar) {
            const int day = (t.tm_year + 1900) * 10000 + (t.tm_mon + 1) * 100 + t.tm_mday;
            if (day != a->calendar_day) {
                a->calendar_day = day;
                lv_calendar_set_today_date(a->calendar, t.tm_year + 1900, t.tm_mon + 1, t.tm_mday);
            }
        } else
#endif
            if (!a->calendar)
            text(a->primary, m->date);
        break;
    }
    default:
        break;
    }
}

}

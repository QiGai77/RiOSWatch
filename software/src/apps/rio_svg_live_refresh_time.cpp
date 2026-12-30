// Clocks, schedule and timer display. The renderer reads authoritative time/expiry state; it never changes a timer or alarm.
// UI owner only; the model is read-only.
#include "rio_svg_live_refresh_domains.h"

namespace rio_svg_live_apps {
void refresh_time(View *v, const RioModel &m) {
    char a[128];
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
    default:
        break;
    }
}
}

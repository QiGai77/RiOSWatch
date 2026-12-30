// Clocks, schedule and timer display. The renderer reads authoritative time/expiry state; it never changes a timer or alarm.
// UI owner only; the model is read-only.
#include "rio_apps_refresh_domains.h"

namespace rio_apps_detail {
void refresh_time(AppView *a, const RioModel *m) {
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

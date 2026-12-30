// Local application intents and foreground alert acknowledgement. UI owner only.
// Timer, stopwatch, alarm and fitness commands keep fixed bounds. Active-page
// checks prevent controls from mutating another app; remote actions use the hook.
#include "rio_app_event_domains.h"

namespace rio_app_detail {
void app_action(RioModel &model, ViewState &view, DailyState &daily, NoticeState &notices, uint32_t value) {
    RioApp a = (RioApp)(value >> 16);
    unsigned op = value & 0xFFFF;
    // The foreground alert can be acknowledged without changing apps.
    if (op == 5 && (a == RIO_APP_TIMER || a == RIO_APP_ALARM || a == RIO_APP_NOTIFICATIONS)) {
        if (a == RIO_APP_TIMER)
            model.timer_ringing = false;
        else if (a == RIO_APP_ALARM) {
            model.alarm_ringing = false;
            daily.alarm_snooze_ms = 0;
        } else
            model.offline_ringing = false;
        view.dirty = true;
        return;
    }
    if (a != model.app ||
        (model.page != RIO_APP_DETAIL && model.page != RIO_MUSIC))
        return;
    switch (a) {
    case RIO_APP_LOCAL_MUSIC:
        rio_local_command(op);
        break;
    case RIO_APP_TIMER:
        if (op == 1 && model.timer_seconds) {
            if (!model.timer_active)
                model.timer_total_seconds = model.timer_seconds;
            model.timer_running = !model.timer_running;
            model.timer_active = true;
            model.timer_ringing = false;
        } else if (op == 2) {
            model.timer_running = false;
            model.timer_active = false;
            model.timer_total_seconds = 0;
            model.timer_ringing = false;
            model.timer_seconds = 300;
            daily.timer_ms = 0;
        } else if (op == 3 && !model.timer_running && !model.timer_ringing) {
            uint16_t old = model.timer_seconds;
            model.timer_seconds =
                (uint16_t)std::min<unsigned>(3599, model.timer_seconds + 60);
            if (model.timer_active)
                model.timer_total_seconds =
                    uint16_t(std::min<unsigned>(65535, unsigned(model.timer_total_seconds) +
                                                           model.timer_seconds - old));
            daily.timer_ms = 0;
        } else if (op == 4 && !model.timer_running && !model.timer_ringing) {
            uint16_t old = model.timer_seconds;
            model.timer_seconds =
                (uint16_t)(model.timer_seconds > 60 ? model.timer_seconds - 60 : 0);
            if (model.timer_active)
                model.timer_total_seconds = uint16_t(std::max<int>(
                    0, int(model.timer_total_seconds) - int(old - model.timer_seconds)));
            if (!model.timer_seconds) {
                model.timer_active = false;
                model.timer_total_seconds = 0;
            }
            daily.timer_ms = 0;
        } else if (op == 5)
            model.timer_ringing = false;
        break;
    case RIO_APP_STOPWATCH:
        if (op == 1) {
            if (!rio_daily::stopwatch_limit_reached(model.stopwatch_seconds, model.stopwatch_centi))
                model.stopwatch_running = !model.stopwatch_running;
            else
                local_status("Reset stopwatch to start again");
        } else if (op == 2) {
            model.stopwatch_running = false;
            model.stopwatch_seconds = 0;
            daily.stopwatch_ms = 0;
            model.stopwatch_centi = 0;
            model.stopwatch_lap_count = 0;
            model.stopwatch_lap_base = 0;
            std::memset(model.stopwatch_laps, 0, sizeof model.stopwatch_laps);
        } else if (op == 3 && model.stopwatch_running) {
            uint32_t now = model.stopwatch_seconds * 100u + model.stopwatch_centi;
            if (now > model.stopwatch_lap_base) {
                if (model.stopwatch_lap_count == 5) {
                    std::memmove(model.stopwatch_laps, model.stopwatch_laps + 1,
                                 4 * sizeof(uint32_t));
                    --model.stopwatch_lap_count;
                }
                model.stopwatch_laps[model.stopwatch_lap_count++] =
                    now - model.stopwatch_lap_base;
                model.stopwatch_lap_base = now;
            }
        }
        break;
    case RIO_APP_ALARM:
        if (op == 1) {
            model.alarm_enabled = !model.alarm_enabled;
            if (!model.alarm_enabled) {
                model.alarm_ringing = false;
                daily.alarm_snooze_ms = 0;
            }
        } else if (op == 2) {
            model.alarm_minutes = 420;
            model.alarm_enabled = false;
            model.alarm_ringing = false;
            daily.alarm_snooze_ms = 0;
            daily.last_alarm_day = INT64_MIN;
        } else if (op == 3 || op == 4) {
            // A new schedule may be due later today. The persisted replay guard belongs
            // to the old schedule, not every alarm the owner might set that day.
            model.alarm_minutes = (model.alarm_minutes + (op == 3 ? 5 : 1435)) % 1440;
            daily.last_alarm_day = INT64_MIN;
            model.alarm_ringing = false;
            daily.alarm_snooze_ms = 0;
        } else if (op == 5)
            model.alarm_ringing = false;
        break;
    case RIO_APP_SETTINGS:
        if (op == 1)
            model.muted = !model.muted;
        else if (op == 2 || op == 3)
            rio_theme::choice = uint8_t(2 * rio_theme::accent() + op - 2);
        else if (op >= 10 && op < 16)
            rio_theme::choice = uint8_t(2 * (op - 10) + rio_theme::light());
        view.dirty = true;
        break;
    case RIO_APP_CALENDAR:
        if (op == 1)
            model.calendar_agenda = !model.calendar_agenda;
        break;
    case RIO_APP_WEATHER:
        if (op == 1)
            request(RIO_ACT_APP_ACTION, value);
        break;
    case RIO_APP_CALCULATOR:
        rio_daily::calc_press(model.calc, op);
        break;
    case RIO_APP_WORKOUT:
        daily.fitness.workout_action(op);
        model.fitness = daily.fitness.view();
        break;
    case RIO_APP_HEALTH_HISTORY:
        if (!model.demo) {
            daily.fitness.health_action(op);
            model.fitness = daily.fitness.view();
        }
        break;
    case RIO_APP_FLASHLIGHT:
        if (op == 1)
            model.flashlight = !model.flashlight;
        break;
    case RIO_APP_CONTROLS:
        if (op == 1)
            model.muted = !model.muted;
        else if (op == 2) {
            model.dnd = !model.dnd;
            if (model.dnd) {
                notices.notice_banner_ms = 0;
                notices.notice_wake_pending = false;
                model.offline_ringing = false;
            }
        } else if (model.display_control_available && op == 3)
            model.brightness = uint8_t(std::min<int>(100, model.brightness + 10));
        else if (model.display_control_available && op == 4)
            model.brightness = uint8_t(std::max<int>(25, model.brightness - 10));
        break;
    default:
        request(RIO_ACT_APP_ACTION, value);
        break;
    }
    view.dirty = true;
}
}

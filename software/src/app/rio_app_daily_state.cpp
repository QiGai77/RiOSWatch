// Clock, timers, offline cues, fitness state and settings.
#include "rio_app_internal.h"

namespace rio_app_detail {
int64_t local_seconds() {
    return app_state.model.civil_time_valid
               ? app_state.model.utc_seconds + int64_t(app_state.model.utc_offset_minutes) * 60
               : app_state.daily.legacy_local_seconds;
}
void clock_text() {
    if (!app_state.daily.known_clock)
        return;
    const int64_t local = local_seconds();
    unsigned s = unsigned((local % 86400 + 86400) % 86400);
    char b[32];
    std::snprintf(b, sizeof b, "%02u:%02u", s / 3600, (s / 60) % 60);
    if (std::strcmp(app_state.model.time, b)) {
        strcopy(app_state.model.time, b);
        app_state.view.dirty = true;
    }
    if (app_state.model.civil_time_valid) {
        std::time_t stamp = std::time_t(local);
        auto *tm = std::gmtime(&stamp);
        if (tm) {
            static const char *weekdays[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
            static const char *months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                           "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
            std::snprintf(b, sizeof b, "%s, %s %d", weekdays[tm->tm_wday], months[tm->tm_mon], tm->tm_mday);
            if (std::strcmp(app_state.model.date, b)) {
                strcopy(app_state.model.date, b);
                app_state.view.dirty = true;
            }
        }
    }
}

void advance_daily_time(uint32_t elapsed_ms) {
    const uint64_t clock_total = uint64_t(app_state.daily.clock_ms) + elapsed_ms;
    const uint64_t clock_steps = clock_total / 1000;
    app_state.daily.clock_ms = uint32_t(clock_total % 1000);
    if (app_state.daily.known_clock && clock_steps) {
        const int64_t old = local_seconds();
        if (app_state.model.civil_time_valid)
            app_state.model.utc_seconds += int64_t(clock_steps);
        else
            app_state.daily.legacy_local_seconds += int64_t(clock_steps);
        const int64_t now = local_seconds(), day = now / 86400;
        if (app_state.model.alarm_enabled) {
            int64_t alarm_at = day * 86400 + int64_t(app_state.model.alarm_minutes) * 60;
            if (alarm_at > now)
                alarm_at -= 86400;
            const int64_t alarm_day = alarm_at / 86400;
            if (alarm_day >= 0 && alarm_day > app_state.daily.last_alarm_day &&
                (alarm_at > old || now - alarm_at < 60)) {
                app_state.model.alarm_ringing = true;
                app_state.daily.last_alarm_day = alarm_day;
                app_state.view.dirty = true;
            }
        }
        clock_text();
        app_state.daily.fitness.clock(app_state.model.civil_time_valid, app_state.model.utc_seconds,
                                      app_state.model.utc_offset_minutes);
        app_state.model.fitness = app_state.daily.fitness.view();
    }
    if (app_state.notices.offline_cues.tick(
            elapsed_ms, app_state.model.civil_time_valid, app_state.model.utc_seconds,
            !app_state.model.online && !app_state.model.demo, app_state.model.dnd)) {
        app_state.model.offline_ringing = true;
        app_state.view.dirty = true;
    }
    if (app_state.model.offline_cue_count != app_state.notices.offline_cues.count()) {
        app_state.model.offline_cue_count = app_state.notices.offline_cues.count();
        app_state.view.dirty = true;
    }
    if (app_state.daily.fitness.tick(elapsed_ms)) {
        app_state.model.fitness = app_state.daily.fitness.view();
        app_state.view.dirty = true;
    }
    if (app_state.model.timer_running && app_state.model.timer_seconds) {
        uint64_t sum = uint64_t(app_state.daily.timer_ms) + elapsed_ms, steps = sum / 1000;
        app_state.daily.timer_ms = uint32_t(sum % 1000);
        if (steps) {
            if (steps >= app_state.model.timer_seconds) {
                app_state.model.timer_seconds = 0;
                app_state.daily.timer_ms = 0;
                app_state.model.timer_running = false;
                app_state.model.timer_active = false;
                app_state.model.timer_total_seconds = 0;
                app_state.model.timer_ringing = true;
            } else
                app_state.model.timer_seconds -= uint16_t(steps);
            app_state.view.dirty = true;
        }
    }
    if (app_state.model.stopwatch_running) {
        constexpr uint64_t max_stopwatch_ms = rio_daily::stopwatch_limit_ms;
        const uint64_t total =
            uint64_t(app_state.model.stopwatch_seconds) * 1000 + app_state.daily.stopwatch_ms + elapsed_ms;
        const uint64_t clamped = std::min(total, max_stopwatch_ms);
        const auto seconds = uint32_t(clamped / 1000);
        app_state.daily.stopwatch_ms = uint32_t(clamped % 1000);
        const auto centi = uint8_t(app_state.daily.stopwatch_ms / 10);
        if (seconds != app_state.model.stopwatch_seconds ||
            (centi != app_state.model.stopwatch_centi && app_state.model.page == RIO_APP_DETAIL &&
             app_state.model.app == RIO_APP_STOPWATCH))
            app_state.view.dirty = true;
        app_state.model.stopwatch_seconds = seconds;
        app_state.model.stopwatch_centi = centi;
        if (total >= max_stopwatch_ms) {
            app_state.model.stopwatch_running = false;
            app_state.view.dirty = true;
        }
    }
}
} // namespace rio_app_detail

using namespace rio_app_detail;
extern "C" {
void rio_app_set_clock(const char *hhmm, const char *date) {
    clear_cues();
    if (hhmm && std::strlen(hhmm) == 5 && hhmm[2] == ':' && hhmm[0] >= '0' && hhmm[0] <= '9' &&
        hhmm[1] >= '0' && hhmm[1] <= '9' && hhmm[3] >= '0' && hhmm[3] <= '9' && hhmm[4] >= '0' &&
        hhmm[4] <= '9') {
        unsigned h = (hhmm[0] - '0') * 10 + hhmm[1] - '0', min = (hhmm[3] - '0') * 10 + hhmm[4] - '0';
        if (h < 24 && min < 60) {
            app_state.daily.known_clock = true;
            app_state.model.civil_time_valid = false;
            app_state.daily.fitness.clock(false, 0, 0);
            app_state.model.fitness = app_state.daily.fitness.view();
            app_state.daily.legacy_local_seconds = (h * 60 + min) * 60;
            app_state.daily.clock_ms = 0;
            app_state.daily.last_alarm_day = INT64_MIN;
            strcopy(app_state.model.time, hhmm);
            strcopy(app_state.model.date, date);
            app_state.view.dirty = true;
            return;
        }
    }
    app_state.daily.known_clock = false;
    app_state.model.civil_time_valid = false;
    app_state.daily.fitness.clock(false, 0, 0);
    app_state.model.fitness = app_state.daily.fitness.view();
    strcopy(app_state.model.time, "--:--");
    strcopy(app_state.model.date, "");
    app_state.view.dirty = true;
}
bool rio_app_set_utc_time(int64_t utc, int16_t offset) {
    if (utc < 1577836800LL || utc > 4102444799LL || offset < -840 || offset > 840) {
        clear_cues();
        return false;
    }
    if (app_state.model.civil_time_valid &&
        (utc < app_state.model.utc_seconds - 120 || utc > app_state.model.utc_seconds + 120))
        clear_cues();
    app_state.daily.known_clock = true;
    app_state.model.civil_time_valid = true;
    app_state.model.utc_seconds = utc;
    app_state.model.utc_offset_minutes = offset;
    app_state.daily.clock_ms = 0;
    clock_text();
    app_state.daily.fitness.clock(true, utc, offset);
    app_state.model.fitness = app_state.daily.fitness.view();
    app_state.view.dirty = true;
    return true;
}
RioLocalSettings rio_app_get_local_settings() {
    return {app_state.model.volume, uint8_t(app_state.model.muted), uint8_t(app_state.model.alarm_enabled),
            app_state.model.alarm_minutes};
}
bool rio_app_set_local_settings(RioLocalSettings s) {
    if (s.volume > 100 || s.muted > 1 || s.alarm_enabled > 1 || s.alarm_minutes >= 1440)
        return false;
    app_state.model.volume = s.volume;
    app_state.model.muted = s.muted;
    app_state.model.alarm_enabled = s.alarm_enabled;
    app_state.model.alarm_minutes = s.alarm_minutes;
    app_state.view.dirty = true;
    return true;
}
RioDailySettings rio_app_get_daily_settings() {
    return {app_state.model.volume,
            uint8_t(app_state.model.muted),
            uint8_t(app_state.model.alarm_enabled),
            app_state.model.brightness,
            uint8_t(app_state.model.dnd),
            app_state.model.alarm_minutes,
            app_state.daily.last_alarm_day == INT64_MIN ? -1 : int32_t(app_state.daily.last_alarm_day),
            rio_theme::choice,
            app_state.model.island_mask,
            uint8_t(app_state.model.onboarding_done),
            uint8_t(app_state.model.profile_configured),
            app_state.model.ui_language,
            app_state.model.ui_name,
            app_state.model.ui_persona,
            app_state.model.ui_tone,
            app_state.model.ui_voice};
}
bool rio_app_set_daily_settings(RioDailySettings s) {
    if (!rio_daily::prefs_valid(s))
        return false;
    app_state.model.volume = s.volume;
    app_state.model.muted = s.muted;
    app_state.model.alarm_enabled = s.alarm_enabled;
    app_state.model.alarm_minutes = s.alarm_minutes;
    app_state.model.brightness = s.brightness;
    app_state.model.dnd = s.dnd;
    rio_theme::choice = s.appearance;
    app_state.model.island_mask = app_state.model.device_profile == RIO_PROFILE_WAVESHARE_146
                                      ? (s.island_mask & ~RIO_ISLAND_WORKOUT)
                                      : s.island_mask;
    app_state.model.onboarding_done = s.onboarding_done != 0;
    app_state.model.profile_configured = s.profile_configured != 0;
    app_state.model.ui_language = s.language;
    app_state.model.ui_name = s.name_choice;
    app_state.model.ui_persona = s.persona;
    app_state.model.ui_tone = s.tone;
    app_state.model.ui_voice = s.voice;
    app_state.model.profile_pending_sync = app_state.model.profile_configured;
    app_state.connection.profile_sync_epoch = 0;
    app_state.daily.last_alarm_day = s.last_alarm_day < 0 ? INT64_MIN : s.last_alarm_day;
    app_state.view.dirty = true;
    return true;
}
void rio_app_set_daily_capabilities(bool display_control, bool alert_output, bool storage,
                                    bool storage_error) {
    if (app_state.model.display_control_available != display_control ||
        app_state.model.alert_output_available != alert_output ||
        app_state.model.prefs_storage_available != storage ||
        app_state.model.prefs_storage_error != storage_error) {
        app_state.model.display_control_available = display_control;
        app_state.model.alert_output_available = alert_output;
        app_state.model.prefs_storage_available = storage;
        app_state.model.prefs_storage_error = storage_error;
        app_state.view.dirty = true;
    }
}
void rio_app_set_local_sensors(const RioLocalSensors *sample) {
    app_state.model.local_sensors = sample ? rio_daily::sanitize(*sample) : RioLocalSensors{};
    app_state.daily.sensor_age_ms = 0;
    if (!app_state.model.demo) {
        app_state.daily.fitness.observe(&app_state.model.local_sensors);
        app_state.model.fitness = app_state.daily.fitness.view();
    }
    app_state.view.dirty = true;
}
void rio_app_set_gps_sources(uint8_t mask) {
    app_state.daily.fitness.set_sources(app_state.model.demo ? 0 : mask);
    app_state.model.fitness = app_state.daily.fitness.view();
    app_state.view.dirty = true;
}
RioGpsSource rio_app_fitness_requested_gps() {
    return app_state.model.demo ? RIO_GPS_NONE : app_state.daily.fitness.requested_gps();
}
uint32_t rio_app_fitness_requested_generation() {
    return app_state.model.demo ? 0 : app_state.daily.fitness.requested_generation();
}
bool rio_app_submit_gps_fix_scoped(RioGpsSource source, uint32_t generation, const RioGpsFix *fix) {
    return generation && generation == rio_app_fitness_requested_generation() &&
           rio_app_submit_gps_fix(source, fix);
}
bool rio_app_submit_gps_fix(RioGpsSource source, const RioGpsFix *fix) {
    if (app_state.model.demo)
        return false;
    bool ok = app_state.daily.fitness.submit_gps(source, fix);
    app_state.model.fitness = app_state.daily.fitness.view();
    app_state.view.dirty = true;
    return ok;
}
bool rio_app_fitness_submit_sleep(const RioSleepInterval *interval) {
    if (app_state.model.demo || !app_state.daily.fitness.submit_sleep(interval))
        return false;
    app_state.model.fitness = app_state.daily.fitness.view();
    app_state.view.dirty = true;
    return true;
}
size_t rio_app_fitness_copy_route(RioRoutePoint *out, size_t cap) {
    return app_state.daily.fitness.copy_route(out, cap);
}
uint32_t rio_app_fitness_revision() { return app_state.daily.fitness.revision(); }
bool rio_app_fitness_encode(uint8_t *record, size_t size, uint32_t *revision) {
    return !app_state.model.demo && app_state.daily.fitness.encode(record, size, revision);
}
bool rio_app_fitness_restore(const uint8_t *record, size_t size) {
    if (app_state.model.demo || !app_state.daily.fitness.restore(record, size))
        return false;
    app_state.model.fitness = app_state.daily.fitness.view();
    app_state.view.dirty = true;
    return true;
}
void rio_app_fitness_storage_status(bool available, bool error) {
    if (app_state.model.fitness.storage_available != available ||
        app_state.model.fitness.storage_error != error) {
        app_state.daily.fitness.storage_status(available, error);
        app_state.model.fitness = app_state.daily.fitness.view();
        app_state.view.dirty = true;
    }
}
void rio_app_set_battery(uint8_t value) {
    app_state.model.battery = value <= 100 ? value : 255;
    app_state.view.dirty = true;
}
void rio_app_set_music(const char *track, const char *artist, bool playing) {
    strcopy(app_state.model.track, track);
    strcopy(app_state.model.artist, artist);
    app_state.model.playing = playing;
    app_state.view.dirty = true;
}
}

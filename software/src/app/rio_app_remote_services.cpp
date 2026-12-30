// Watch-service snapshot validation and commit. UI owner only.
// Read-only validation precedes publication, notification dedup and offline lease updates.
// Service sequence is independent of task and attachment sequences.
#include "rio_app_remote_contract.h"

using namespace rio_app_detail;
extern "C" {
static bool svc_status(RioDataStatus v) { return unsigned(v) <= RIO_DATA_STALE; }
static bool svc_number(RioServiceNumber n, float lo, float hi) {
    return svc_status(n.status) &&
           (n.status == RIO_DATA_UNAVAILABLE || (std::isfinite(n.value) && n.value >= lo && n.value <= hi));
}
static bool svc_text(const char *s, size_t n) { return has_nul(s, n) && (!*s || visible_text(s, n)); }
static bool svc_track(const RioTrack &t) {
    return t.id && visible_text(t.title, sizeof t.title) && svc_text(t.artist, sizeof t.artist);
}
static bool valid_watch_services(const RioWatchServices &s) {
    if (!rio_phone_status_valid(&s.phone))
        return false;
    if ((s.agent.quiet_available && (s.agent.quiet_start >= 1440 || s.agent.quiet_end >= 1440 ||
                                     s.agent.quiet_offset < -840 || s.agent.quiet_offset > 840)) ||
        s.agent.memory_rows > RIO_AGENT_MEMORY_ROWS || s.agent.schedule_rows > RIO_AGENT_SCHEDULE_ROWS ||
        s.agent.token_reports > s.agent.provider_calls || s.agent.gateway_latency_ms > 600000)
        return false;
    for (unsigned i = 0; i < s.agent.memory_rows; i++)
        if (!visible_text(s.agent.memory[i].key, sizeof s.agent.memory[i].key) ||
            !svc_text(s.agent.memory[i].kind, sizeof s.agent.memory[i].kind))
            return false;
    for (unsigned i = 0; i < s.agent.schedule_rows; i++)
        if (!visible_text(s.agent.schedules[i].title, sizeof s.agent.schedules[i].title) ||
            !svc_text(s.agent.schedules[i].kind, sizeof s.agent.schedules[i].kind) ||
            s.agent.schedules[i].due < 0 || s.agent.schedules[i].due > 4102444800LL)
            return false;
    if (!svc_status(s.weather.status) || !svc_status(s.notifications_status) || !svc_status(s.music_status) ||
        !svc_status(s.calendar_status) || s.calendar_count > RIO_MAX_EVENTS ||
        s.weather.hourly_count > RIO_WEATHER_HOURS ||
        (s.weather.offset_valid &&
         (s.weather.local_offset_minutes < -840 || s.weather.local_offset_minutes > 840)) ||
        s.notification_count > RIO_MAX_NOTIFICATIONS || s.playlist_count > RIO_MAX_TRACKS ||
        !svc_number(s.battery_pct, 0, 100) || !svc_number(s.charging, 0, 1) ||
        !svc_number(s.accel_x_g, -16, 16) || !svc_number(s.accel_y_g, -16, 16) ||
        !svc_number(s.accel_z_g, -16, 16) || !svc_number(s.noise_dbfs, -160, 0) ||
        !(s.music_volume <= 100 || s.music_volume == 255) || s.music_position_ms < -1)
        return false;
    if ((s.weather.status == RIO_DATA_AVAILABLE ||
         (s.weather.status == RIO_DATA_STALE && s.weather.location[0])) &&
        (!std::isfinite(s.weather.temperature_c) || s.weather.temperature_c < -100 ||
         s.weather.temperature_c > 100 || !visible_text(s.weather.location, sizeof s.weather.location) ||
         !svc_text(s.weather.description, sizeof s.weather.description)))
        return false;
    for (unsigned i = 0; i < s.weather.hourly_count; ++i) {
        const auto &h = s.weather.hourly[i];
        if (!std::isfinite(h.temperature_c) || h.temperature_c < -100 || h.temperature_c > 100 ||
            h.utc_seconds < 1577836800LL || h.utc_seconds > 4102444800LL ||
            (i && h.utc_seconds <= s.weather.hourly[i - 1].utc_seconds))
            return false;
    }
    if ((s.weather.sunrise_at || s.weather.sunset_at) &&
        (s.weather.sunrise_at < 1577836800LL || s.weather.sunset_at <= s.weather.sunrise_at ||
         s.weather.sunset_at > 4102444800LL))
        return false;
    for (unsigned i = 0; i < s.calendar_count; ++i) {
        const auto &e = s.calendar[i];
        if (!visible_text(e.title, sizeof e.title) || e.starts_at < 1577836800LL ||
            e.ends_at <= e.starts_at || e.ends_at > 4102444799LL ||
            (i && e.starts_at < s.calendar[i - 1].starts_at))
            return false;
    }
    unsigned unread = 0;
    for (unsigned i = 0; i < s.notification_count; ++i) {
        const auto &n = s.notifications[i];
        if (!n.id || !visible_text(n.title, sizeof n.title) || !svc_text(n.app, sizeof n.app) ||
            !svc_text(n.body, sizeof n.body) || !svc_text(n.received_at, sizeof n.received_at) ||
            (!has_nul(n.offline_key, sizeof n.offline_key) ||
             (n.offline_key[0] && !rio_offline_key_valid(n.offline_key))))
            return false;
        for (unsigned j = 0; j < i; ++j)
            if (s.notifications[j].id == n.id)
                return false;
        if (!n.read)
            ++unread;
    }
    if (s.unread < unread)
        return false;
    for (unsigned i = 0; i < s.playlist_count; ++i) {
        if (!svc_track(s.playlist[i]))
            return false;
        for (unsigned j = 0; j < i; ++j)
            if (s.playlist[j].id == s.playlist[i].id)
                return false;
    }
    if (s.music_selected_valid && !svc_track(s.music_selected))
        return false;
    if (s.music_position_ms >= 0 && (!s.music_selected_valid || !s.music_selected.duration_ms ||
                                     uint64_t(s.music_position_ms) > s.music_selected.duration_ms))
        return false;
    return true;
}

bool rio_app_set_watch_services_scoped(uint32_t epoch, uint32_t seq, const RioWatchServices *p) {
    if (!remote_newer_sequence(epoch, seq, app_state.model.watch_services_seq) || !p || !valid_watch_services(*p))
        return false;
    const auto &s = *p;
    // Commit only after complete validation. Invalid/missing optional offline
    // cue leases deliberately revoke queued cues, not the entire snapshot.
    app_state.notices.offline_cues.replace(s.offline_cues, app_state.model.civil_time_valid,
                                           app_state.model.utc_seconds);
    app_state.model.offline_cue_count = app_state.notices.offline_cues.count();
    if (s.notifications_status == RIO_DATA_AVAILABLE) {
        const bool may_wake = !app_state.model.dnd && app_state.model.watch_services_seq &&
                              app_state.model.watch_services.notifications_status == RIO_DATA_AVAILABLE;
        bool fresh = false;
        for (unsigned i = 0; i < s.notification_count; ++i) {
            const auto &n = s.notifications[i];
            const bool seen = remember_notice(n);
            if (may_wake && !n.read && !seen && !app_state.notices.offline_cues.fired(n.offline_key))
                fresh = true;
        }
        if (fresh) {
            app_state.notices.notice_banner_ms = 4000;
            app_state.notices.notice_wake_pending = true;
        }
    }
    app_state.model.watch_services = s;
    app_state.model.watch_services_seq = seq;
    if (s.music_status == RIO_DATA_AVAILABLE && s.music_selected_valid) {
        strcopy(app_state.model.track, s.music_selected.title);
        strcopy(app_state.model.artist, s.music_selected.artist);
        app_state.model.playing = s.music_playing;
    } else {
        strcopy(app_state.model.track, "");
        strcopy(app_state.model.artist, "");
        app_state.model.playing = false;
    }
    app_state.view.dirty = true;
    return true;
}
}

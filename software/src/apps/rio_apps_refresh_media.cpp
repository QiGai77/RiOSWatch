// Media, calls and notification presentation. Enable controls only for currently available services and identities; commands are queued by the owning event module.
// UI owner only; the model is read-only.
#include "rio_apps_refresh_domains.h"

namespace rio_apps_detail {
void refresh_media(AppView *a, const RioModel *m) {
    char buf[80];
    switch (a->app) {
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
    default:
        break;
    }
}
}

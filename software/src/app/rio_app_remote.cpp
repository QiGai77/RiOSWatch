// Authenticated service epoch, snapshots, approvals and attachment receipts.
#include "rio_app_internal.h"

using namespace rio_app_detail;
extern "C" {
bool rio_app_set_island_transfer_scoped(uint32_t epoch, const RioIslandTransfer *p) {
    if (!scoped(epoch))
        return false;
    if (!p || !p->valid) {
        app_state.model.island_transfer = {};
        app_state.view.dirty = true;
        return true;
    }
    if (!p->id || !p->ttl_ms || p->ttl_ms > 300000 || p->progress < -1 || p->progress > 100 ||
        !visible_text(p->title, sizeof p->title) || !has_nul(p->subtitle, sizeof p->subtitle))
        return false;
    app_state.model.island_transfer = *p;
    app_state.view.dirty = true;
    return true;
}
bool rio_app_set_island_navigation_scoped(uint32_t epoch, const RioIslandNavigation *p) {
    if (!scoped(epoch))
        return false;
    if (!p || !p->valid) {
        app_state.model.island_navigation = {};
        app_state.view.dirty = true;
        return true;
    }
    if (!p->id || !p->ttl_ms || p->ttl_ms > 300000 || p->distance_m > 1000000 ||
        !visible_text(p->instruction, sizeof p->instruction) || !has_nul(p->street, sizeof p->street))
        return false;
    app_state.model.island_navigation = *p;
    app_state.view.dirty = true;
    return true;
}
bool rio_app_take_reconnect_request(void) {
    bool r = app_state.connection.reconnect_requested;
    app_state.connection.reconnect_requested = false;
    return r;
}
bool rio_app_take_notice_wake(void) {
    const bool wake = app_state.notices.notice_wake_pending && app_state.notices.notice_banner_ms &&
                      app_state.model.online && !app_state.model.dnd;
    app_state.notices.notice_wake_pending = false;
    return wake;
}
void rio_app_set_service(RioServiceHook, void *,
                         bool) { /* unscoped connection cannot authorize online actions */
    if (!app_state.model.demo) {
        app_state.connection.hook = nullptr;
        app_state.connection.hook_ctx = nullptr;
        app_state.model.online = false;
        app_state.model.service_epoch = 0;
        clear_service_data();
        clear_cues();
        app_state.model.state = RIO_OFFLINE;
        local_status("Connect RIO gateway");
    }
}
static bool service_session(RioServiceHook h, void *ctx, bool connected, uint32_t epoch, bool retain_cues) {
    if (app_state.model.demo || !epoch)
        return false;
    if (!connected) {
        if (!scoped(epoch))
            return false;
        app_state.connection.hook = nullptr;
        app_state.connection.hook_ctx = nullptr;
        app_state.model.online = false;
        app_state.model.service_epoch = 0;
        clear_service_data(retain_cues);
        if (!retain_cues)
            clear_cues();
        app_state.model.state = RIO_OFFLINE;
        local_status("Connect RIO gateway");
        return true;
    }
    if (scoped(epoch))
        return h == app_state.connection.hook && ctx == app_state.connection.hook_ctx;
    if (!h || epoch <= app_state.connection.last_epoch)
        return false;
    clear_service_data(retain_cues);
    if (!retain_cues)
        clear_cues();
    else
        app_state.model.offline_ringing = false;
    app_state.connection.last_epoch = epoch;
    app_state.model.service_epoch = epoch;
    app_state.connection.hook = h;
    app_state.connection.hook_ctx = ctx;
    app_state.model.online = true;
    if (app_state.model.profile_configured) {
        app_state.model.profile_pending_sync = true;
        app_state.connection.profile_sync_epoch = 0;
    }
    app_state.model.state = RIO_IDLE;
    local_status("Ready");
    return true;
}
bool rio_app_set_service_session(RioServiceHook h, void *ctx, bool connected, uint32_t epoch) {
    return service_session(h, ctx, connected, epoch, false);
}
bool rio_app_set_service_session_transport(RioServiceHook h, void *ctx, bool connected, uint32_t epoch) {
    return service_session(h, ctx, connected, epoch, true);
}
void rio_app_clear_offline_cues() {
    clear_cues();
    if (!app_state.model.online) {
        clear_schedule_retries();
        clear_notice_history();
    }
}
static bool svc_status(RioDataStatus v) { return unsigned(v) <= RIO_DATA_STALE; }
static bool svc_number(RioServiceNumber n, float lo, float hi) {
    return svc_status(n.status) &&
           (n.status == RIO_DATA_UNAVAILABLE || (std::isfinite(n.value) && n.value >= lo && n.value <= hi));
}
static bool svc_text(const char *s, size_t n) { return has_nul(s, n) && (!*s || visible_text(s, n)); }
static bool svc_track(const RioTrack &t) {
    return t.id && visible_text(t.title, sizeof t.title) && svc_text(t.artist, sizeof t.artist);
}
bool rio_app_set_watch_services_scoped(uint32_t epoch, uint32_t seq, const RioWatchServices *p) {
    if (!scoped(epoch) || !seq || seq <= app_state.model.watch_services_seq || !p)
        return false;
    const auto &s = *p;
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
static uint32_t identity(const RioTask &t) {
    uint32_t h = 2166136261U;
    h = (h ^ uint32_t(t.kind)) * 16777619U;
    for (const unsigned char *c = reinterpret_cast<const unsigned char *>(t.title); *c; ++c)
        h = (h ^ *c) * 16777619U;
    return h;
}
static SeenTask *previously_seen(uint32_t id) {
    for (unsigned i = 0; i < app_state.tasks.seen_count; ++i)
        if (app_state.tasks.seen[i].id == id)
            return &app_state.tasks.seen[i];
    return nullptr;
}
static bool unknown_outcome(const RioTask &t) {
    // Older authenticated gateway releases used these exact terminal subtitles
    // without the optional explicit flag. Be conservative until both sides upgrade.
    return t.outcome_unconfirmed || (t.state == RIO_TASK_FAILED &&
                                     (!strcmp(t.subtitle, "Gateway closed; outcome unconfirmed") ||
                                      !strcmp(t.subtitle, "Companion result unconfirmed; check locally") ||
                                      !strcmp(t.subtitle, "Connect result unconfirmed; check locally")));
}
static bool valid_tasks(const RioTask *p, uint8_t count, bool remote) {
    if (count > RIO_MAX_TASKS || (count && !p))
        return false;
    for (unsigned i = 0; i < count; i++) {
        const auto &t = p[i];
        if (!t.id || t.progress < -1 || t.progress > 100 || unsigned(t.kind) > RIO_KIND_MESSAGE ||
            unsigned(t.state) > RIO_TASK_CANCELLED || !has_nul(t.title, sizeof t.title) ||
            !has_nul(t.subtitle, sizeof t.subtitle))
            return false;
        if (unknown_outcome(t) && (t.state != RIO_TASK_FAILED || t.can_resume || t.can_stop))
            return false;
        if (remote) {
            auto *known = previously_seen(t.id);
            if (known && !task(t.id) && known->identity != identity(t))
                return false;
        }
        for (unsigned j = 0; j < i; j++)
            if (t.id == p[j].id)
                return false;
    }
    return true;
}
static bool replace_tasks_impl(const RioTask *p, uint8_t count, bool remote) {
    if (!valid_tasks(p, count, remote))
        return false;
    RioTask fresh[RIO_MAX_TASKS]{};
    if (count)
        std::memcpy(fresh, p, count * sizeof(RioTask));
    for (unsigned i = 0; i < count; ++i) {
        fresh[i].pending = 0;
        fresh[i].outcome_unconfirmed = unknown_outcome(fresh[i]);
        auto *old = task(fresh[i].id);
        if (remote) {
            auto *known = previously_seen(fresh[i].id);
            if (known) {
                const unsigned slot = unsigned(known - app_state.tasks.seen);
                for (unsigned j = slot; j + 1 < app_state.tasks.seen_count; ++j)
                    app_state.tasks.seen[j] = app_state.tasks.seen[j + 1];
                --app_state.tasks.seen_count;
            }
            if (app_state.tasks.seen_count == sizeof app_state.tasks.seen / sizeof app_state.tasks.seen[0]) {
                // Only drop an ID outside the new and previous visible snapshots. The
                // gateway assigns monotonically increasing IDs within one authenticated
                // epoch, and pending operations are cleared when their task disappears.
                unsigned evict = 0;
                for (; evict < app_state.tasks.seen_count; ++evict) {
                    bool still_visible = task(app_state.tasks.seen[evict].id) != nullptr;
                    for (unsigned k = 0; k < count; ++k)
                        still_visible |= p[k].id == app_state.tasks.seen[evict].id;
                    if (!still_visible)
                        break;
                }
                if (evict == app_state.tasks.seen_count)
                    return false;
                for (unsigned j = evict; j + 1 < app_state.tasks.seen_count; ++j)
                    app_state.tasks.seen[j] = app_state.tasks.seen[j + 1];
                --app_state.tasks.seen_count;
            }
            app_state.tasks.seen[app_state.tasks.seen_count++] = {fresh[i].id, identity(fresh[i])};
        }
        if (old &&
            (old->kind != fresh[i].kind ||
             std::strcmp(old->title, fresh[i].title))) { // relabeled scope requires fresh metadata/approval
            uint8_t keep = 0;
            for (unsigned j = 0; j < app_state.tasks.file_count; ++j)
                if (app_state.tasks.files[j].task_id != old->id)
                    app_state.tasks.files[keep++] = app_state.tasks.files[j];
            if (keep < app_state.tasks.file_count)
                std::memset(app_state.tasks.files + keep, 0,
                            (app_state.tasks.file_count - keep) * sizeof(RioAttachment));
            app_state.tasks.file_count = keep;
            if (app_state.tasks.preview_task_id == old->id)
                clear_preview();
            if (app_state.model.approval.task_id == old->id)
                clear_approval();
            clear_pending(old->id);
        }
        if (auto *op = find_pending(fresh[i].id)) {
            const auto st = fresh[i].state;
            const bool reached =
                (op->op == 1 && st == RIO_TASK_RUNNING) ||
                (op->op == 2 && (st == RIO_TASK_CANCELLED || st == RIO_TASK_DONE || st == RIO_TASK_FAILED));
            if (reached) {
                if (op->unconfirmed)
                    local_status("Task state confirmed");
                *op = {};
            } else
                fresh[i].pending = op->op;
        }
    }
    std::memcpy(app_state.model.tasks, fresh, sizeof fresh);
    app_state.model.task_count = count;
    for (auto &op : app_state.tasks.pending)
        if (op.op && !task(op.task_id))
            op = {};
    uint8_t keep = 0;
    for (unsigned j = 0; j < app_state.tasks.file_count; ++j)
        if (task(app_state.tasks.files[j].task_id))
            app_state.tasks.files[keep++] = app_state.tasks.files[j];
    if (keep < app_state.tasks.file_count)
        std::memset(app_state.tasks.files + keep, 0,
                    (app_state.tasks.file_count - keep) * sizeof(RioAttachment));
    app_state.tasks.file_count = keep;
    if (app_state.tasks.preview_task_id && !task(app_state.tasks.preview_task_id))
        clear_preview();
    if (app_state.model.approval_valid && app_state.model.approval.task_id &&
        !task(app_state.model.approval.task_id))
        clear_approval();
    if (app_state.model.selected_task && !task(app_state.model.selected_task)) {
        app_state.model.selected_task = 0;
        app_state.model.task_detail_open = false;
        clear_preview();
        if (app_state.model.page == RIO_ATTACHMENTS)
            go(RIO_TASKS);
    }
    if (remote && !app_state.model.approval_valid && !app_state.model.chat_busy &&
        !app_state.model.conversation_active && !app_state.model.speech_active &&
        app_state.model.state != RIO_SPEAKING && app_state.model.state != RIO_LISTENING) {
        if (app_state.model.state == RIO_THINKING)
            app_state.model.state = RIO_IDLE;
        update_background_state();
    }
    app_state.view.dirty = true;
    return true;
}
bool rio_app_replace_tasks(const RioTask *p, uint8_t count) {
    return app_state.model.demo && replace_tasks_impl(p, count, false);
}
bool rio_app_replace_tasks_scoped(uint32_t epoch, uint32_t seq, const RioTask *p, uint8_t count) {
    if (!scoped(epoch) || !seq || seq <= app_state.tasks.task_seq || !replace_tasks_impl(p, count, true))
        return false;
    app_state.tasks.task_seq = seq;
    return true;
}
static bool set_attachments_impl(const RioAttachment *p, uint8_t count) {
    if (count > 20 || (count && !p))
        return false;
    for (unsigned i = 0; i < count; i++) {
        if (!p[i].id || !task(p[i].task_id) || !visible_text(p[i].name, sizeof p[i].name) ||
            !has_nul(p[i].mime, sizeof p[i].mime))
            return false;
        for (unsigned j = 0; j < i; j++)
            if (p[i].id == p[j].id && p[i].task_id == p[j].task_id)
                return false;
    }
    if (app_state.tasks.preview_id) {
        auto *old = attachment(app_state.tasks.preview_task_id, app_state.tasks.preview_id);
        bool same = false;
        for (unsigned i = 0; i < count && old; i++)
            if (p[i].task_id == old->task_id && p[i].id == old->id && p[i].is_image &&
                p[i].size_bytes == old->size_bytes && !std::strcmp(p[i].name, old->name) &&
                !std::strcmp(p[i].mime, old->mime))
                same = true;
        if (!same)
            clear_preview();
    }
    if (app_state.model.page == RIO_DOCUMENTS) {
        auto d = rio_documents_status();
        if (d.active && !d.resource && d.task) {
            bool known = false;
            for (unsigned i = 0; i < count; i++)
                if (p[i].task_id == d.task && p[i].id == d.attachment)
                    known = true;
            if (!known)
                go(RIO_TASKS);
        }
    }
    std::memset(app_state.tasks.files, 0, sizeof app_state.tasks.files);
    app_state.tasks.file_count = count;
    if (count)
        std::memcpy(app_state.tasks.files, p, count * sizeof(RioAttachment));
    app_state.view.dirty = true;
    return true;
}
bool rio_app_set_attachments(const RioAttachment *p, uint8_t count) {
    return app_state.model.demo && set_attachments_impl(p, count);
}
bool rio_app_set_attachments_scoped(uint32_t epoch, uint32_t seq, const RioAttachment *p, uint8_t count) {
    if (!scoped(epoch) || !seq || seq <= app_state.tasks.attachment_seq || !set_attachments_impl(p, count))
        return false;
    app_state.tasks.attachment_seq = seq;
    return true;
}
bool rio_app_set_approval_scoped(uint32_t epoch, const RioApproval *p) {
    if (!scoped(epoch) || !p || !p->id || p->id <= app_state.tasks.last_approval_id ||
        app_state.model.approval_valid || !p->expires_in_ms || p->expires_in_ms > 300000 ||
        p->agent_step > 2 || (p->task_id && !task(p->task_id)) ||
        !visible_text(p->action, sizeof p->action) || !visible_text(p->scope, sizeof p->scope))
        return false;
    reset_approval_review();
    app_state.tasks.approval_decision_unconfirmed = false;
    app_state.tasks.approval_initial_ms = p->expires_in_ms;
    app_state.model.approval = *p;
    app_state.model.approval_valid = true;
    app_state.model.approval_decision_pending = false;
    app_state.tasks.last_approval_id = p->id;
    app_state.model.state = RIO_APPROVAL;
    local_status("Review exact action");
    if (app_state.model.page == RIO_TASKS)
        go(RIO_APPROVAL_DETAIL);
    return true;
}
bool rio_app_approval_result(uint32_t epoch, uint32_t id, bool accepted) {
    if (!scoped(epoch) || !app_state.model.approval_valid || !app_state.model.approval_decision_pending ||
        id != app_state.model.approval.id)
        return false;
    if (accepted) {
        clear_approval();
        local_status("Decision received");
    } else {
        // A failed or lost receipt is not proof that this exact proposal closed.
        // Keep the original expiry and require a fresh explicit review. Never
        // auto-resend; the gateway still verifies pending ID, digest and scope.
        app_state.model.approval_decision_pending = false;
        app_state.tasks.approval_decision_unconfirmed = true;
        reset_approval_review();
        local_status("Decision unconfirmed; review again");
    }
    return true;
}
bool rio_app_revoke_approval_scoped(uint32_t epoch, uint32_t id) {
    if (!scoped(epoch) || !app_state.model.approval_valid || id != app_state.model.approval.id)
        return false;
    // Current authenticated state is authoritative even if our decision request
    // was in flight. Retire the old card, but do not infer that our decision
    // succeeded: another client may have resolved it, or it may have expired.
    const bool unconfirmed =
        app_state.model.approval_decision_pending || app_state.tasks.approval_decision_unconfirmed;
    clear_approval();
    local_status(unconfirmed ? "Proposal closed; decision unconfirmed" : "Proposal no longer pending");
    return true;
}
uint32_t rio_app_pending_request_id(uint32_t id) {
    auto *p = find_pending(id);
    return p ? p->request_id : 0;
}
bool rio_app_task_action_result(uint32_t epoch, uint32_t id, uint32_t request_id, bool accepted) {
    if (!scoped(epoch) || !request_id)
        return false;
    auto *p = find_pending(id);
    if (!p || p->request_id != request_id || p->ack)
        return false;
    if (!accepted) {
        clear_pending(id);
        local_status("Task request rejected");
    } else {
        p->ack = true;
        local_status("Request accepted; waiting for task state");
    }
    return true;
}
bool rio_app_task_action_unconfirmed(uint32_t epoch, uint32_t id, uint32_t request_id) {
    if (!scoped(epoch) || !request_id)
        return false;
    auto *p = find_pending(id);
    if (!p || p->request_id != request_id || p->ack)
        return false;
    p->ack = p->unconfirmed = true;
    local_status("Task outcome unconfirmed; check state");
    return true;
}
uint32_t rio_app_preview_request_id() {
    return app_state.tasks.preview_wait_ms ? app_state.tasks.preview_nonce : 0;
}
uint8_t rio_app_preview_status() {
    return !app_state.tasks.preview_id      ? 0
           : app_state.tasks.preview_ready  ? 2
           : app_state.tasks.preview_failed ? 3
                                            : 1;
}
static bool preview_matches(uint32_t epoch, uint32_t tid, uint32_t aid, uint32_t nonce) {
    return scoped(epoch) && app_state.model.page == RIO_ATTACHMENTS && app_state.tasks.show_images && tid &&
           tid == app_state.model.selected_task && tid == app_state.tasks.preview_task_id && aid &&
           aid == app_state.tasks.preview_id && nonce && nonce == app_state.tasks.preview_nonce &&
           app_state.tasks.preview_wait_ms;
}
bool rio_app_preview_failed(uint32_t epoch, uint32_t tid, uint32_t aid, uint32_t nonce) {
    if (!preview_matches(epoch, tid, aid, nonce))
        return false;
    app_state.tasks.preview_wait_ms = 0;
    app_state.tasks.preview_failed = true;
    app_state.view.dirty = true;
    return true;
}
bool rio_app_set_preview_rgb565(uint32_t epoch, uint32_t tid, uint32_t aid, uint32_t nonce, uint16_t w,
                                uint16_t h, const uint8_t *bytes, uint32_t size) {
    if (!preview_matches(epoch, tid, aid, nonce) || !w || w > 160 || !h || h > 160 || !bytes ||
        size != uint32_t(w) * h * 2)
        return false;
    auto *f = attachment(tid, aid);
    if (!f || !f->is_image)
        return false;
    std::memset(app_state.tasks.preview_pixels, 0, sizeof app_state.tasks.preview_pixels);
    std::memcpy(app_state.tasks.preview_pixels, bytes, size);
    app_state.tasks.preview_dsc = {};
    app_state.tasks.preview_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    app_state.tasks.preview_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    app_state.tasks.preview_dsc.header.w = w;
    app_state.tasks.preview_dsc.header.h = h;
    app_state.tasks.preview_dsc.header.stride = w * 2;
    app_state.tasks.preview_dsc.data_size = size;
    app_state.tasks.preview_dsc.data = app_state.tasks.preview_pixels;
    app_state.tasks.preview_ready = true;
    app_state.tasks.preview_wait_ms = 0;
    app_state.tasks.preview_failed = false;
    app_state.view.dirty = true;
    return true;
}
unsigned rio_app_copy_task_attachments(uint32_t task_id, RioAttachment *out, unsigned capacity) {
    if (!out || !capacity || !task(task_id) || (!app_state.model.online && !app_state.model.demo))
        return 0;
    unsigned n = 0;
    for (unsigned i = 0; i < app_state.tasks.file_count && n < capacity; i++)
        if (app_state.tasks.files[i].task_id == task_id)
            out[n++] = app_state.tasks.files[i];
    return n;
}
}

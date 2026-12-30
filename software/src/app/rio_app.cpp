// App lifetime, UI-owner input ordering and shared state.
#include "rio_app_internal.h"

namespace rio_app_detail {
AppState app_state;
AppState::AppState() {}
void clear_notice_history() {
    std::memset(app_state.notices.notice_seen, 0, sizeof app_state.notices.notice_seen);
    app_state.notices.notice_seen_count = 0;
}
bool remember_notice(const RioNotification &n) {
    const uint64_t key = n.wake_identity ? n.wake_identity : n.id;
    unsigned i = 0;
    while (i < app_state.notices.notice_seen_count && app_state.notices.notice_seen[i] != key)
        ++i;
    const bool seen = i < app_state.notices.notice_seen_count;
    if (seen) {
        for (; i + 1 < app_state.notices.notice_seen_count; ++i)
            app_state.notices.notice_seen[i] = app_state.notices.notice_seen[i + 1];
        --app_state.notices.notice_seen_count;
    }
    if (app_state.notices.notice_seen_count ==
        sizeof app_state.notices.notice_seen / sizeof app_state.notices.notice_seen[0]) {
        for (i = 0; i + 1 < app_state.notices.notice_seen_count; ++i)
            app_state.notices.notice_seen[i] = app_state.notices.notice_seen[i + 1];
        --app_state.notices.notice_seen_count;
    }
    app_state.notices.notice_seen[app_state.notices.notice_seen_count++] = key;
    return seen;
}

// Retain bounded reminder request identities only across a verified transport reconnect.
ScheduleRetry *schedule_retry(uint32_t id) {
    for (auto &row : app_state.connection.schedule_retries)
        if (id && row.id == id)
            return &row;
    return nullptr;
}
uint8_t schedule_kind(const char *wire) {
    return !std::strncmp(wire, "action\ndaily_reminder\n", 22)    ? 1
           : !std::strncmp(wire, "action\nweekly_reminder\n", 23) ? 2
                                                                  : 0;
}
uint64_t schedule_fingerprint(const char *wire) {
    uint64_t hash = 14695981039346656037ULL;
    for (auto p = reinterpret_cast<const unsigned char *>(wire); *p; ++p)
        hash = (hash ^ *p) * 1099511628211ULL;
    return hash;
}
void clear_schedule_retries(bool retain) {
    app_state.model.profile_action_request_id = app_state.model.profile_action_origin_epoch = 0;
    if (retain) {
        for (auto &row : app_state.connection.schedule_retries)
            std::memset(row.wire, 0, sizeof row.wire);
    } else {
        app_state.connection.next_schedule_id = 0;
        std::memset(app_state.connection.schedule_retries, 0, sizeof app_state.connection.schedule_retries);
    }
}
bool has_nul(const char *s, size_t n) { return std::memchr(s, 0, n) != nullptr; }
RioTask *task(uint32_t id) {
    if (!id)
        return nullptr;
    for (uint8_t i = 0; i < app_state.model.task_count; i++)
        if (app_state.model.tasks[i].id == id)
            return &app_state.model.tasks[i];
    return nullptr;
}
void local_status(const char *s) {
    strcopy(app_state.model.status, s);
    app_state.view.dirty = true;
}
void clear_preview() {
    app_state.tasks.preview_id = app_state.tasks.preview_task_id = app_state.tasks.preview_nonce =
        app_state.tasks.preview_wait_ms = 0;
    app_state.tasks.preview_ready = app_state.tasks.preview_failed = false;
    std::memset(app_state.tasks.preview_pixels, 0, sizeof app_state.tasks.preview_pixels);
    app_state.tasks.preview_dsc = {};
}
// A tap/click changes another device's UI. Require a distinct second intent;
// ordinary read-only hashes retain one explicit approval.
bool approval_needs_confirmation() {
    const char *a = app_state.model.approval.action;
    return !std::strcmp(a, "windows.client_click") || !std::strcmp(a, "android.app_tap");
}
void reset_approval_review() { app_state.tasks.approval_review.reset(); }
void go(RioPage page) {
    if (page != RIO_APPROVAL_DETAIL || app_state.model.page != RIO_APPROVAL_DETAIL)
        reset_approval_review();
    if (app_state.model.app == RIO_APP_HEALTH_HISTORY && page != RIO_APP_DETAIL) {
        app_state.daily.fitness.health_action(4);
        app_state.model.fitness = app_state.daily.fitness.view();
    }
    if (app_state.model.page == RIO_MINI_APPS && page != RIO_MINI_APPS)
        rio_miniapps_leave();
    if (app_state.model.page == RIO_DOCUMENTS && page != RIO_DOCUMENTS)
        rio_documents_close();
    if (app_state.model.page == RIO_ATTACHMENTS && page != RIO_ATTACHMENTS)
        clear_preview();
    if (page != RIO_APP_DETAIL || app_state.model.app != RIO_APP_FLASHLIGHT)
        app_state.model.flashlight = false;
    if (page != RIO_APP_DETAIL || app_state.model.app != RIO_APP_CALENDAR)
        app_state.model.calendar_agenda = false;
    app_state.model.page = page;
    app_state.view.dirty = true;
}
bool scoped(uint32_t epoch) {
    return app_state.model.online && !app_state.model.demo && app_state.connection.hook && epoch &&
           epoch == app_state.model.service_epoch;
}
Pending *find_pending(uint32_t id) {
    for (auto &p : app_state.tasks.pending)
        if (p.task_id == id && p.op)
            return &p;
    return nullptr;
}
void clear_pending(uint32_t id) {
    for (auto &p : app_state.tasks.pending)
        if (p.task_id == id) {
            p = {};
            if (auto *t = task(id))
                t->pending = 0;
        }
}
void clear_approval() {
    reset_approval_review();
    app_state.tasks.approval_decision_unconfirmed = false;
    app_state.model.approval = {};
    app_state.model.approval_valid = app_state.model.approval_decision_pending = false;
    if (app_state.model.page == RIO_APPROVAL_DETAIL)
        go(RIO_TASKS);
    if (app_state.model.state == RIO_APPROVAL)
        app_state.model.state = app_state.model.online ? RIO_IDLE : RIO_OFFLINE;
}
void clear_cues() {
    app_state.notices.offline_cues.clear();
    app_state.model.offline_cue_count = 0;
    app_state.model.offline_ringing = false;
    app_state.view.dirty = true;
}
void clear_service_data(bool retain_schedule) {
    app_state.notices.notice_banner_ms = 0;
    app_state.notices.notice_wake_pending = false;
    app_state.model.island_transfer = {};
    app_state.model.island_navigation = {};
    app_state.input.qread = app_state.input.qwrite = 0;
    app_state.model.watch_services = {};
    app_state.model.watch_services.music_volume = 255;
    app_state.model.watch_services.music_position_ms = -1;
    app_state.model.watch_services_seq = 0;
    strcopy(app_state.model.track, "");
    strcopy(app_state.model.artist, "");
    app_state.model.playing = false;
    std::memset(app_state.model.tasks, 0, sizeof app_state.model.tasks);
    app_state.model.task_count = 0;
    app_state.model.selected_task = 0;
    app_state.model.task_detail_open = false;
    std::memset(app_state.tasks.files, 0, sizeof app_state.tasks.files);
    app_state.tasks.file_count = app_state.tasks.attachment_page = 0;
    clear_preview();
    app_state.tasks.next_preview_nonce = 0;
    for (auto &p : app_state.tasks.pending)
        p = {};
    clear_approval();
    strcopy(app_state.model.transcript, "");
    app_state.model.speech_active = false;
    app_state.model.conversation_active = false;
    app_state.chat.conversation_id = app_state.chat.next_conversation_id = 0;
    // Never carry transcript or unsent input across authenticated service epochs.
    std::memset(app_state.model.chat, 0, sizeof app_state.model.chat);
    app_state.model.chat_count = 0;
    app_state.model.chat_busy = false;
    app_state.model.profile_busy = false;
    app_state.model.chat_model[0] = app_state.model.chat_base[0] = app_state.model.chat_style[0] = 0;
    app_state.model.chat_turn = 0;
    std::memset(app_state.model.chat_draft, 0, sizeof app_state.model.chat_draft);
    std::memset(app_state.model.chat_outgoing, 0, sizeof app_state.model.chat_outgoing);
    std::memset(app_state.model.chat_status, 0, sizeof app_state.model.chat_status);
    app_state.chat.chat_draft_invalid = false;
    app_state.chat.next_chat_turn = 0;
    clear_schedule_retries(retain_schedule);
    if (!retain_schedule)
        clear_notice_history();
    ++app_state.model.chat_session_revision;
    if (app_state.model.page == RIO_ATTACHMENTS)
        go(RIO_TASKS);
    if (app_state.model.page == RIO_DOCUMENTS)
        go(RIO_APPS);
    app_state.tasks.task_seq = app_state.tasks.attachment_seq = app_state.tasks.last_approval_id =
        app_state.tasks.next_request_id = 0;
    app_state.tasks.seen_count = 0;
    std::memset(app_state.tasks.seen, 0, sizeof app_state.tasks.seen);
}
const RioAttachment *attachment(uint32_t tid, uint32_t id) {
    for (unsigned i = 0; i < app_state.tasks.file_count; ++i)
        if (app_state.tasks.files[i].task_id == tid && app_state.tasks.files[i].id == id)
            return &app_state.tasks.files[i];
    return nullptr;
}
void request(RioAction a, uint32_t id) {
    if (app_state.connection.hook && app_state.model.online && !app_state.model.demo) {
        app_state.connection.hook(a, id, app_state.connection.hook_ctx);
        return;
    }
    if (!app_state.model.demo)
        local_status("Connect RIO gateway");
}
void doc_dispatch(uint32_t nonce, void *) { request(RIO_ACT_DOCUMENT_REQUEST, nonce); }
void doc_back(void *) { rio_app_dispatch(RIO_ACT_BACK, 0, nullptr); }
void request_task(RioAction a, RioTask &t) {
    if (!app_state.model.online || !app_state.connection.hook) {
        local_status("Connect RIO gateway");
        return;
    }
    if (find_pending(t.id))
        return;
    if (app_state.tasks.next_request_id == UINT32_MAX) {
        local_status("Reconnect to renew request IDs");
        return;
    }
    for (auto &p : app_state.tasks.pending)
        if (!p.op) {
            p = {t.id, ++app_state.tasks.next_request_id, 15000, uint8_t(a == RIO_ACT_CONTINUE ? 1 : 2),
                 false};
            t.pending = p.op;
            app_state.view.dirty = true;
            request(a, t.id);
            return;
        }
    local_status("Task requests busy");
}
void demo_tasks() {
    const RioTask list[] = {
        {101, RIO_KIND_PCB, RIO_TASK_RUNNING, 68, "PCB review", "Checking schematic and DRC", 2, 1, false,
         true},
        {102, RIO_KIND_CODE, RIO_TASK_RUNNING, -1, "Build firmware", "Compiling native UI", 0, 0, false,
         true},
        {103, RIO_KIND_PDF, RIO_TASK_DONE, 100, "Course report", "Ready for review", 0, 1, false, false}};
    rio_app_replace_tasks(list, 3);
    app_state.model.selected_task = 101;
}
void update_background_state() {
    if (app_state.model.chat_busy || app_state.model.conversation_active || app_state.model.speech_active ||
        app_state.model.state == RIO_LISTENING || app_state.model.state == RIO_THINKING ||
        app_state.model.state == RIO_SPEAKING || app_state.model.state == RIO_APPROVAL)
        return;
    if (app_state.model.playing) {
        app_state.model.state = RIO_PLAYING;
        return;
    }
    for (uint8_t i = 0; i < app_state.model.task_count; i++)
        if (app_state.model.tasks[i].state == RIO_TASK_RUNNING) {
            switch (app_state.model.tasks[i].kind) {
            case RIO_KIND_CODE:
                app_state.model.state = RIO_CODE;
                return;
            case RIO_KIND_PDF:
            case RIO_KIND_WORD:
            case RIO_KIND_FILE:
            case RIO_KIND_SHEET:
                app_state.model.state = RIO_DOCUMENT;
                return;
            case RIO_KIND_COMPUTER:
                app_state.model.state = RIO_COMPUTER;
                return;
            case RIO_KIND_PHONE:
                app_state.model.state = RIO_PHONE;
                return;
            case RIO_KIND_SEARCH:
            case RIO_KIND_WEB:
                app_state.model.state = RIO_SEARCH;
                return;
            default:
                app_state.model.state = RIO_THINKING;
                return;
            }
        }
    app_state.model.state = app_state.model.online || app_state.model.demo ? RIO_IDLE : RIO_OFFLINE;
}
} // namespace rio_app_detail

using namespace rio_app_detail;
extern "C" {
void rio_app_init(bool demo) { rio_app_init_profile(demo, RIO_PROFILE_REFERENCE); }
void rio_app_init_profile(bool demo, RioDeviceProfile profile) {
    app_state.connection.reconnect_requested = false;
    app_state.connection.last_reconnect_request = 0;
    app_state.daily.alarm_snooze_ms = 0;
    rio_theme::choice = 0;
    rio_documents_close();
    rio_miniapps_leave();
    if (app_state.view.host)
        lv_obj_delete(app_state.view.host);
    app_state.view.host = nullptr;
    app_state.view.view = nullptr;
    app_state.view.svg_view = nullptr;
    app_state.view.alert_view = nullptr;
    app_state.view.notice_banner = nullptr;
    app_state.notices.notice_banner_ms = 0;
    app_state.view.alert_kind = -1;
    app_state.view.rendered = (RioPage)255;
    app_state.view.rendered_app = (RioApp)255;
    app_state.model = RioModel{};
    app_state.input.qread = app_state.input.qwrite = 0;
    app_state.connection.last_epoch = 0;
    clear_service_data();
    clear_cues();
    app_state.tasks.file_count = 0;
    app_state.view.refresh_acc = app_state.daily.clock_ms = app_state.daily.timer_ms =
        app_state.daily.stopwatch_ms = app_state.connection.profile_sync_epoch = 0;
    app_state.daily.legacy_local_seconds = 0;
    app_state.daily.known_clock = false;
    app_state.daily.last_alarm_day = INT64_MIN;
    app_state.connection.hook = nullptr;
    app_state.connection.hook_ctx = nullptr;
    app_state.daily.fitness.init();
    app_state.model.fitness = app_state.daily.fitness.view();
    app_state.model.demo = demo;
    app_state.model.device_profile = profile;
    app_state.model.online = false;
    app_state.model.state = demo ? RIO_IDLE : RIO_OFFLINE;
    app_state.model.page = RIO_HOME;
    app_state.model.battery = 255;
    app_state.model.volume = 50;
    app_state.model.timer_seconds = 300;
    app_state.model.alarm_minutes = 420;
    app_state.model.island_mask = profile == RIO_PROFILE_WAVESHARE_146
                                      ? (RIO_ISLAND_DEFAULT & ~RIO_ISLAND_WORKOUT)
                                      : RIO_ISLAND_DEFAULT;
    app_state.model.app_focus = 255;
    app_state.model.brightness = 70;
    rio_daily::calc_reset(app_state.model.calc);
    app_state.daily.sensor_age_ms = 0;
    strcopy(app_state.model.time, "--:--");
    strcopy(app_state.model.date, "");
    strcopy(app_state.model.status, demo ? "Ready" : "Connect RIO gateway");
    if (demo) {
        app_state.model.battery = 82;
        rio_app_set_utc_time(1798280640LL, 0);
        strcopy(app_state.model.track, "No music source");
        demo_tasks();
    }
    auto *screen = lv_screen_active();
    lv_obj_set_style_bg_color(screen, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    app_state.view.host = lv_obj_create(screen);
    lv_obj_set_size(app_state.view.host, 466, 466);
    lv_obj_set_pos(app_state.view.host, 0, 0);
    lv_obj_set_style_pad_all(app_state.view.host, 0, 0);
    lv_obj_set_style_border_width(app_state.view.host, 0, 0);
    lv_obj_set_style_radius(app_state.view.host, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_clip_corner(app_state.view.host, true, 0);
    lv_obj_set_style_bg_color(app_state.view.host, lv_color_black(), 0);
    lv_obj_remove_flag(app_state.view.host, LV_OBJ_FLAG_SCROLLABLE);
    app_state.view.dirty = true;
    render();
}
const RioModel *rio_app_model(void) { return &app_state.model; }
void rio_app_dispatch(RioAction a, uint32_t value, void *) {
    unsigned next = (app_state.input.qwrite + 1) % 24;
    if (next == app_state.input.qread) { /* safety: abort voice on a lost stop/release */
        if (a == RIO_ACT_STOP || a == RIO_ACT_TALK_END) {
            app_state.input.qread = app_state.input.qwrite = 0;
        } else
            return;
        next = 1;
    }
    app_state.input.queue[app_state.input.qwrite] = {a, value, app_state.model.service_epoch};
    app_state.input.qwrite = next;
}
void rio_app_tick(uint32_t elapsed_ms) {
    static uint32_t local_refresh = 0;
    static RioPlayState local_state = RioPlayState::Missing;
    static unsigned local_index = 0;
    static bool local_busy = false;
    const auto local = rio_local_view();
    const bool music_view =
        app_state.model.app == RIO_APP_LOCAL_MUSIC && app_state.model.page == RIO_APP_DETAIL;
    // Worker changes such as preemption/unblock/track end must refresh the
    // home island even if a paused playback clock is not advancing.
    if ((music_view || app_state.model.page == RIO_HOME) &&
        (local_state != local.state || local_index != local.index || local_busy != local.speaker_busy))
        app_state.view.dirty = true;
    local_state = local.state;
    local_index = local.index;
    local_busy = local.speaker_busy;
    if ((music_view || (app_state.model.page == RIO_HOME && local.state == RioPlayState::Playing)) &&
        (local_refresh += elapsed_ms) >= 200) {
        local_refresh = 0;
        app_state.view.dirty = true;
    }
    if (app_state.tasks.preview_wait_ms) {
        if (elapsed_ms >= app_state.tasks.preview_wait_ms) {
            app_state.tasks.preview_wait_ms = 0;
            app_state.tasks.preview_failed = true;
            app_state.view.dirty = true;
        } else
            app_state.tasks.preview_wait_ms -= elapsed_ms;
    }
    if (app_state.notices.notice_banner_ms) {
        if (elapsed_ms >= app_state.notices.notice_banner_ms) {
            app_state.notices.notice_banner_ms = 0;
            app_state.view.dirty = true;
        } else
            app_state.notices.notice_banner_ms -= elapsed_ms;
    }
    if (app_state.model.local_sensors.valid) {
        app_state.daily.sensor_age_ms =
            uint32_t(std::min<uint64_t>(UINT32_MAX, uint64_t(app_state.daily.sensor_age_ms) + elapsed_ms));
        if (app_state.daily.sensor_age_ms >= RIO_LOCAL_SENSOR_MAX_AGE_MS) {
            app_state.model.local_sensors = {};
            app_state.view.dirty = true;
        }
    }
    rio_documents_tick(elapsed_ms);
    /* Expiry applies before queued actions, including after sleep or reconnect. */
    if (app_state.model.approval_valid) {
        uint32_t old = app_state.model.approval.expires_in_ms;
        app_state.model.approval.expires_in_ms = elapsed_ms >= old ? 0 : old - elapsed_ms;
        if (!app_state.model.approval.expires_in_ms) {
            clear_approval();
            local_status("Approval expired");
        } else if (old / 1000 != app_state.model.approval.expires_in_ms / 1000)
            app_state.view.dirty = true;
    }
    for (auto &p : app_state.tasks.pending)
        if (p.op) {
            if (elapsed_ms >= p.remaining) {
                uint32_t id = p.task_id;
                const bool unknown = p.unconfirmed;
                clear_pending(id);
                local_status(unknown ? "Task outcome unconfirmed; check Tasks" : "Task request timed out");
            } else
                p.remaining -= elapsed_ms;
        }
    if (app_state.daily.alarm_snooze_ms) {
        if (elapsed_ms >= app_state.daily.alarm_snooze_ms) {
            app_state.daily.alarm_snooze_ms = 0;
            app_state.model.alarm_ringing = true;
            app_state.view.dirty = true;
        } else
            app_state.daily.alarm_snooze_ms -= elapsed_ms;
    }
    if (app_state.model.island_transfer.valid) {
        if (elapsed_ms >= app_state.model.island_transfer.ttl_ms) {
            app_state.model.island_transfer = {};
            app_state.view.dirty = true;
        } else
            app_state.model.island_transfer.ttl_ms -= elapsed_ms;
    }
    if (app_state.model.island_navigation.valid) {
        if (elapsed_ms >= app_state.model.island_navigation.ttl_ms) {
            app_state.model.island_navigation = {};
            app_state.view.dirty = true;
        } else
            app_state.model.island_navigation.ttl_ms -= elapsed_ms;
    }
    advance_daily_time(elapsed_ms);
    // The queued input is sampled at this tick. Charge the elapsed interval
    // to the state that existed *before* it, including stopwatch laps/pause,
    // timer start/resume and snooze. Expiry still precedes approval decisions.
    while (app_state.input.qread != app_state.input.qwrite) {
        auto e = app_state.input.queue[app_state.input.qread];
        app_state.input.qread = (app_state.input.qread + 1) % 24;
        process(e);
    }
    if (app_state.model.profile_configured && app_state.model.profile_pending_sync &&
        app_state.model.online && !app_state.model.demo && app_state.connection.hook &&
        !app_state.model.chat_busy && !app_state.model.speech_active &&
        !app_state.model.conversation_active &&
        app_state.connection.profile_sync_epoch != app_state.model.service_epoch) {
        char wire[180];
        profile_preferences_wire(wire);
        if (rio_app_profile(wire))
            app_state.connection.profile_sync_epoch = app_state.model.service_epoch;
    }
    app_state.view.refresh_acc =
        uint32_t(std::min<uint64_t>(250, uint64_t(app_state.view.refresh_acc) + elapsed_ms));
    if (app_state.view.dirty || app_state.view.refresh_acc >= 250) {
        app_state.view.refresh_acc = 0;
        render();
    }
    if (app_state.model.page == RIO_DOCUMENTS && app_state.view.rendered == RIO_DOCUMENTS &&
        app_state.view.view)
        rio_documents_refresh(app_state.view.view);
    if (app_state.model.page == RIO_MINI_APPS && app_state.view.rendered == RIO_MINI_APPS &&
        app_state.view.view)
        rio_miniapps_refresh(app_state.view.view);
}
}

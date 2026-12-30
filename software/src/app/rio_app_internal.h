#pragma once
// Private implementation boundary. Only the UI-owner thread accesses this
// state. Other workers continue to call the public scoped mailbox APIs.
#include "rio_ui_i18n.h"
#include "rio_svg_bridge.h"
#include "rio_ui_fonts.h"
#include "rio_launcher.h"
#include "rio_theme.h"
#include "rio_app.h"
#include "rio_smart_island.h"
#include "rio_agent_settings_visual.h"
#include "rio_onboarding_visual.h"
#include "rio_chat_text.h"
#include "rio_approval_review.h"
#include "rio_local_music.h"
#include "rio_documents.h"
#include "rio_miniapps.h"
#include "rio_font_cjk.h"
#include <cstring>
#include <cstdio>
#include <algorithm>
#include <ctime>
#include <cstdint>
#include <cmath>

namespace rio_app_detail {
struct Event {
    RioAction action;
    uint32_t value, epoch;
};
struct SeenTask {
    uint32_t id, identity;
};
struct ScheduleRetry {
    uint32_t id, origin;
    uint64_t fingerprint;
    uint16_t length;
    uint8_t kind;
    char wire[180];
};
struct Pending {
    uint32_t task_id = 0, request_id = 0, remaining = 0;
    uint8_t op = 0;
    bool ack = false, unconfirmed = false;
};
struct InputState {
    Event queue[24]{};
    unsigned qread = 0, qwrite = 0;
};
struct ViewState {
    lv_obj_t *host = nullptr, *view = nullptr, *alert_view = nullptr, *notice_banner = nullptr;
    int alert_kind = -1;
    RioPage rendered = (RioPage)255, agent_return_page = RIO_HOME;
    RioApp rendered_app = (RioApp)255;
    rio_svg_bridge::Bridge *svg_view = nullptr;
    bool dirty = true, document_from_attachment = false;
    uint32_t refresh_acc = 0;
};
struct ConnectionState {
    bool reconnect_requested = false;
    uint32_t last_reconnect_request = 0;
    RioServiceHook hook = nullptr;
    void *hook_ctx = nullptr;
    uint32_t last_epoch = 0, profile_sync_epoch = 0;
    ScheduleRetry schedule_retries[4]{};
    uint32_t next_schedule_id = 0;
};
struct NoticeState {
    uint32_t notice_banner_ms = 0;
    bool notice_wake_pending = false;
    uint64_t notice_seen[128]{};
    unsigned notice_seen_count = 0;
    rio_offline::Cache offline_cues;
};
struct TaskState {
    RioAttachment files[20]{};
    uint8_t file_count = 0;
    bool show_images = false;
    uint8_t attachment_page = 0;
    uint32_t preview_id = 0, preview_task_id = 0, preview_nonce = 0, next_preview_nonce = 0,
             preview_wait_ms = 0;
    alignas(4) uint8_t preview_pixels[160 * 160 * 2]{};
    lv_image_dsc_t preview_dsc{};
    bool preview_ready = false, preview_failed = false;
    uint32_t task_seq = 0, attachment_seq = 0, last_approval_id = 0, next_request_id = 0;
    SeenTask seen[128]{};
    unsigned seen_count = 0;
    rio_review::Gate approval_review;
    uint32_t approval_initial_ms = 0;
    bool approval_decision_unconfirmed = false;
    Pending pending[RIO_MAX_TASKS]{};
};
struct ChatState {
    bool chat_draft_invalid = false, voice_reply_recorded = false;
    uint32_t conversation_id = 0, next_conversation_id = 0, next_chat_turn = 0;
};
struct DailyState {
    uint32_t alarm_snooze_ms = 0;
    rio_fitness::Fitness fitness;
    uint32_t clock_ms = 0, timer_ms = 0, stopwatch_ms = 0, sensor_age_ms = 0;
    int64_t legacy_local_seconds = 0, last_alarm_day = INT64_MIN;
    bool known_clock = false;
};
struct AppState {
    // Out-of-line construction retains a single state owner while leaving the
    // large zero-filled model/preview storage in BSS rather than image data.
    AppState();
    AppState(const AppState&) = delete;
    AppState& operator=(const AppState&) = delete;
    RioModel model{};
    InputState input;
    ViewState view;
    ConnectionState connection;
    NoticeState notices;
    TaskState tasks;
    ChatState chat;
    DailyState daily;
};
extern AppState app_state;

template <size_t N> void strcopy(char (&dest)[N], const char *src) {
    if (!src)
        src = "";
    std::snprintf(dest, N, "%s", src);
}
bool has_nul(const char *s, size_t n);
void clear_notice_history();
bool remember_notice(const RioNotification &n);
ScheduleRetry *schedule_retry(uint32_t id);
uint8_t schedule_kind(const char *wire);
uint64_t schedule_fingerprint(const char *wire);
void clear_schedule_retries(bool retain = false);
RioTask *task(uint32_t id);
void local_status(const char *s);
void clear_preview();
bool approval_needs_confirmation();
void reset_approval_review();
void go(RioPage page);
bool scoped(uint32_t epoch);
Pending *find_pending(uint32_t id);
void clear_pending(uint32_t id);
void clear_approval();
void clear_cues();
void clear_service_data(bool retain_schedule = false);
const RioAttachment *attachment(uint32_t tid, uint32_t id);
bool visible_text(const char *p, size_t n, bool lines = false);
bool clean_chat_copy(char *dst, size_t cap, const char *src);
void append_chat(RioChatRole role, const char *text);
void request(RioAction a, uint32_t id);
void update_background_state();
void profile_preferences_wire(char (&wire)[180]);
bool finish_chat(bool ok, const char *text, const char *status);
bool chat_send_impl();
void doc_dispatch(uint32_t nonce, void *);
void doc_back(void *);
bool begin_conversation();
void end_conversation();
void request_task(RioAction a, RioTask &t);
void demo_tasks();
void choose_adjacent(int delta);
int64_t local_seconds();
void clock_text();
void advance_daily_time(uint32_t elapsed_ms);
void process(Event e);
void render();
} // namespace rio_app_detail

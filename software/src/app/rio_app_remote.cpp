// Session and scoped ingress lifecycle. UI owner only.
// Transport loss may retain generic offline cues, but explicit/protocol loss revokes them.
// Epoch strictly increases; a legacy unscoped hook cannot authorize remote actions.
#include "rio_app_remote_contract.h"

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
}

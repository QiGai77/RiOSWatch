// Task snapshot identity, pending operation and receipt reconciliation. UI owner only.
// Reject stale generations, duplicate IDs and unsafe retry identities. An accepted receipt
// is not a completed task; only a newer authoritative state resolves pending operations.
#include "rio_app_remote_contract.h"

using namespace rio_app_detail;
extern "C" {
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
    if (!remote_newer_sequence(epoch, seq, app_state.tasks.task_seq) || !replace_tasks_impl(p, count, true))
        return false;
    app_state.tasks.task_seq = seq;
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
}

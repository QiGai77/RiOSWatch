// Task selection, resume/stop, retry draft and attachment intents. UI owner only.
// Selection and current task permissions gate controls. Stop prioritizes an active
// conversation before task cancellation; uncertain outcomes cannot auto-retry.
#include "rio_app_event_domains.h"

namespace rio_app_detail {
void event_tasks(RioModel &model, ViewState &view, TaskState &tasks, Event e) {
    const uint32_t id = e.value ? e.value : model.selected_task;
    RioTask *t = task(id);
    switch (e.action) {
    case RIO_ACT_SELECT_TASK:
        if (!e.value) {
            model.selected_task = 0;
            model.task_detail_open = false;
        } else if (t) {
            model.selected_task = t->id;
            model.task_detail_open = true;
        }
        view.dirty = true;
        break;
    case RIO_ACT_SHOTS:
    case RIO_ACT_FILES:
        if (e.value && t && t->id == model.selected_task &&
            (e.action == RIO_ACT_SHOTS ? t->shots : t->files) &&
            (model.demo || model.online)) {
            clear_preview();
            tasks.attachment_page = 0;
            model.task_detail_open = true;
            tasks.show_images = e.action == RIO_ACT_SHOTS;
            go(RIO_ATTACHMENTS);
            request(e.action, t->id);
        }
        break;
    case RIO_ACT_CONTINUE:
        if (e.value && t && t->id == model.selected_task && t->can_resume &&
            t->state == RIO_TASK_PAUSED && !t->pending) {
            if (model.demo) {
                t->state = RIO_TASK_RUNNING;
                t->can_resume = false;
                t->can_stop = true;
                local_status("Demo task resumed");
            } else
                request_task(e.action, *t);
        }
        break;
    case RIO_ACT_STOP:
        if (!e.value && model.chat_busy) {
            request(e.action, 0);
            model.profile_action_request_id = model.profile_action_origin_epoch = 0;
            model.chat_busy = model.profile_busy = false;
            model.chat_turn = 0;
            std::memset(model.chat_outgoing, 0, sizeof model.chat_outgoing);
            append_chat(RIO_CHAT_NOTICE, "Stopped by user");
            strcopy(model.chat_status, "Stopped locally");
            model.state = model.online || model.demo ? RIO_IDLE : RIO_OFFLINE;
        } else if (!e.value && (model.conversation_active || model.speech_active ||
                                model.state == RIO_SPEAKING)) {
            end_conversation();
            request(e.action, 0);
            local_status(model.demo ? "Demo speech stopped" : "Stopping conversation");
        } else if (e.value && !model.conversation_active && t &&
                   t->id == model.selected_task && t->can_stop && !t->pending &&
                   (t->state == RIO_TASK_RUNNING || t->state == RIO_TASK_PAUSED)) {
            if (model.demo) {
                t->state = RIO_TASK_CANCELLED;
                t->can_stop = t->can_resume = false;
                local_status("Demo task stopped");
            } else
                request_task(e.action, *t);
        }
        break;
    case RIO_ACT_TASK_RETRY_DRAFT:
        if (t && e.value && t->state == RIO_TASK_FAILED && !t->outcome_unconfirmed &&
            !model.chat_busy) {
            char draft[200];
            std::snprintf(draft, sizeof draft,
                          "Review failed task: %s. Propose a safe retry; do not execute until I confirm.",
                          t->title);
            rio_app_set_chat_draft(draft);
            go(RIO_TYPE);
        }
        break;
    case RIO_ACT_OPEN_ATTACHMENT:
        if (model.page == RIO_ATTACHMENTS && model.online && e.value) {
            auto *f = attachment(model.selected_task, e.value);
            if (f && f->is_image && tasks.show_images && tasks.preview_ready &&
                tasks.preview_id == f->id && tasks.preview_task_id == f->task_id) {
                view.document_from_attachment = true;
                go(RIO_DOCUMENTS);
                rio_documents_enter_attachment(model.service_epoch, f->task_id, f->id, doc_dispatch,
                                               doc_back, nullptr);
            } else if (f && f->is_image && tasks.show_images) {
                clear_preview();
                tasks.preview_task_id = f->task_id;
                tasks.preview_id = f->id;
                view.dirty = true;
                if (tasks.next_preview_nonce == UINT32_MAX) {
                    tasks.preview_failed = true;
                    break;
                }
                tasks.preview_nonce = ++tasks.next_preview_nonce;
                tasks.preview_wait_ms = 40000;
                request(e.action, f->id);
            } else if (f && !f->is_image && !tasks.show_images) {
                view.document_from_attachment = true;
                go(RIO_DOCUMENTS);
                rio_documents_enter_attachment(model.service_epoch, f->task_id, f->id, doc_dispatch,
                                               doc_back, nullptr);
            }
        }
        break;
    default:
        break;
    }
}
}

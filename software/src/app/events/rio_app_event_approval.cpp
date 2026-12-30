// Exact proposal review and decision intents. UI owner only.
// Scope visibility, expiry, current proposal and explicit confirmation gate approval.
// The UI only queues the decision; the gateway verifies the exact digest.
#include "rio_app_event_domains.h"

namespace rio_app_detail {
static void process_review_action(RioModel &model, ViewState &view, TaskState &tasks, Event e) {
    if (model.page != RIO_APPROVAL_DETAIL || !model.approval_valid ||
        model.approval_decision_pending || !model.approval.expires_in_ms ||
        e.value != model.approval.id || !scoped(model.service_epoch))
        return;
    if (e.action == RIO_ACT_APPROVAL_SCOPE) {
        if (tasks.approval_review.open_scope())
            view.dirty = true;
        return;
    }
    if (model.approval.task_id && !task(model.approval.task_id))
        return;
    const auto result = tasks.approval_review.decide(e.action, approval_needs_confirmation());
    if (result == rio_review::Decision::Ignore)
        return;
    view.dirty = true;
    if (result == rio_review::Decision::RenderConfirmation)
        return;
    model.approval_decision_pending = true;
    request(e.action == RIO_ACT_APPROVE_CONFIRM ? RIO_ACT_APPROVE : e.action, e.value);
}
void event_approval(RioModel &model, ViewState &view, TaskState &tasks, Event e) {
    switch (e.action) {
    case RIO_ACT_ISLAND_REJECT:
        if ((model.page == RIO_HOME || model.page == RIO_TASKS) &&
            model.approval_valid && !model.approval_decision_pending &&
            model.approval.expires_in_ms && e.value == model.approval.id &&
            scoped(model.service_epoch) &&
            (!model.approval.task_id || task(model.approval.task_id))) {
            model.approval_decision_pending = true;
            request(RIO_ACT_REJECT, e.value);
        }
        break;
    case RIO_ACT_APPROVAL_VIEW:
        if (model.approval_valid && scoped(model.service_epoch) &&
            (!e.value || e.value == model.approval.id))
            go(RIO_APPROVAL_DETAIL);
        break;
    case RIO_ACT_APPROVAL_SCOPE:
    case RIO_ACT_APPROVE:
    case RIO_ACT_APPROVE_CONFIRM:
    case RIO_ACT_REJECT:
        process_review_action(model, view, tasks, e);
        break;
    default:
        break;
    }
}
}

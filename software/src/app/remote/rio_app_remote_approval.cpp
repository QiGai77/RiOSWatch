// Exact approval lifecycle and receipt handling. UI owner only.
// Gateway epoch, proposal ID, TTL and task identity fence every update. A missing
// receipt is unconfirmed, never auto-resend or infer successful approval.
#include "rio_app_remote_contract.h"

using namespace rio_app_detail;
extern "C" {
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
}

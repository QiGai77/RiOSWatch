"""Multi-step Pi durable agent orchestration bound to per-step owner approvals."""
from __future__ import annotations

import copy
from collections import OrderedDict
import threading

from pathlib import Path
import sys

_SOFTWARE_DIR = str(Path(__file__).resolve().parents[1])
if _SOFTWARE_DIR not in sys.path:
    sys.path.insert(0, _SOFTWARE_DIR)
from gateway.http_utils import register_gateway_module

register_gateway_module(__name__, "pi_orchestrator")

from gateway.http_utils import APIError, REQUEST
from gateway.tool_executor import verify_explicit_user_inputs


class PiRunOrchestrator:
    """Tracks multi-step Pi runs, verifies step outcomes, and gates follow-up proposals."""

    def __init__(self, planner):
        self.planner = planner
        self.runs: OrderedDict[str, dict] = OrderedDict()

    def register_locked(self, rid: str, cid: str, message: str, pid: int, max_runs: int):
        if len(self.runs) >= max_runs:
            for old in list(self.runs):
                if self.runs[old]["state"] not in ("awaiting_approval", "running"):
                    del self.runs[old]
                    break
        self.runs[rid] = {
            "message": message,
            "conversation_id": cid,
            "state": "awaiting_approval",
            "proposal_ids": [pid],
            "task_ids": [],
            "outcomes": [],
            "text": "",
        }

    def status(self, rid: str) -> dict:
        if not isinstance(rid, str) or not REQUEST.fullmatch(rid):
            raise APIError(400, "bad_request_id")
        with self.planner.lock:
            run = self.runs.get(rid)
            if not run:
                raise APIError(404, "pi_run_not_found")
            return {
                "ok": True,
                "run": {
                    k: copy.deepcopy(v)
                    for k, v in run.items()
                    if k not in ("message", "conversation_id")
                },
            }

    def has_active_for_conversation_locked(self, cid: str) -> bool:
        return any(
            run.get("conversation_id") == cid and run["state"] in ("awaiting_approval", "running")
            for run in self.runs.values()
        )

    def cancel_active_locked(self, rid: str) -> tuple[bool, bool]:
        """Cancel an active Pi run and its pending proposals. Returns (was_active, state_changed)."""
        run = self.runs.get(rid)
        if not run or run["state"] not in ("awaiting_approval", "running"):
            return False, False
        run["state"] = "cancelled"
        self.planner.requests.cancel(rid)
        changed = False
        for pid in run["proposal_ids"]:
            if pid in self.planner.proposals and self.planner._current(pid)["state"] == "pending":
                self.planner.states[pid] = "cancelled"
                changed = True
        return True, changed

    def mark_expired_locked(self, source_rid: str | None):
        run = self.runs.get(source_rid)
        if run and run["state"] == "awaiting_approval":
            run["state"] = "expired"

    def _spawn_auto_step2(self, pid: int, rid: str, digest: str, action: str):
        p = self.planner

        def auto_step2():
            try:
                p.decide(
                    pid,
                    {
                        "request_id": f"auto-{rid}-s2-{pid}",
                        "session_epoch": p.gateway.epoch,
                        "digest": digest,
                        "decision": "approve",
                    },
                )
                p._push_auto_approve_notice(pid, action)
            except Exception:
                pass

        threading.Thread(target=auto_step2, daemon=True, name=f"rio-auto-s2-{pid}").start()

    def next_step(self, rid: str, gate: dict, max_proposals: int):
        p = self.planner
        with p.lock:
            run = self.runs.get(rid)
            if not run or p.requests.cancelled(rid) or run["state"] != "running":
                raise APIError(409, "plan_cancelled")
            # Never use model text or previous conversations to expand scope.
            messages = [{"role": "user", "content": run["message"]}]
            target, action, scope, params = p._validate_pi_call(
                gate["action"], gate["target"], messages
            )
            verify_explicit_user_inputs(action, params, run["message"], messages, is_scoped=True)
            ttl = min(p.ttl, max(0, int((gate["expires"] - p.wall() * 1000) / 1000)))
            if ttl <= 0:
                raise APIError(409, "pi_approval_expired")
            proposal, visible = p._fsm.create(
                session_epoch=p.gateway.epoch,
                target=target,
                action=action,
                scope=scope,
                params=params,
                ttl=ttl,
                rid=rid,
                cid=run["conversation_id"],
                max_proposals=max_proposals,
                pi_runs=self.runs,
                on_expire=p._on_proposal_expired,
            )
            run["proposal_ids"].append(proposal.id)
            run["state"] = "awaiting_approval"
            auto = visible and p._trust_policy.allows_auto_approve(action)
        p._notify()
        if auto:
            self._spawn_auto_step2(proposal.id, rid, proposal.digest, action)

    def outcome(self, tid: int | None):
        if tid is None:
            return {"state": "unconfirmed", "artifact_verified": False}
        gw = self.planner.gateway
        with gw.cv:
            def ready():
                row = gw.tasks.get(tid)
                return row is None or row["state"] not in ("queued", "running", "paused")

            gw.cv.wait_for(ready, timeout=0.18)
        record = gw.task_record(tid)
        if record is None or record.get("outcome_unconfirmed"):
            return {"state": "unconfirmed", "artifact_verified": False}
        state = record["state"]
        if state in ("queued", "running", "paused"):
            return None
        if state == "completed":
            try:
                # Re-read and validate the artifact via scoped attachment API.
                gw.attachment(tid, tid)
                return {"state": "completed", "artifact_verified": True}
            except (APIError, OSError):
                return {"state": "unconfirmed", "artifact_verified": False}
        return {
            "state": state if state in ("failed", "cancelled") else "unconfirmed",
            "artifact_verified": False,
        }

    def observed(self, rid: str, pid: int, tid: int | None, result: dict):
        with self.planner.lock:
            run = self.runs.get(rid)
            if run and run["state"] != "cancelled":
                run["outcomes"].append(
                    {"proposal_id": pid, "task_id": tid, **copy.deepcopy(result)}
                )
        self.planner._notify()

    def ended(self, rid: str, state: str, text: str):
        with self.planner.lock:
            run = self.runs.get(rid)
            if not run or run["state"] == "cancelled":
                return
            run["state"] = state
            run["text"] = text
            self.planner.active_providers.pop(rid, None)
        self.planner._notify()

    def settle_after_decision(self, source_rid: str | None, proposal_id: int, decision: str, accepted: bool):
        if not source_rid:
            return
        p = self.planner
        source_provider = p.active_providers.get(source_rid, p.provider)
        settled = getattr(source_provider, "settle_verified", None)
        finish_provider = getattr(source_provider, "finish_request", None)
        if callable(settled):
            with p.lock:
                run = self.runs.get(source_rid)
                tid = p.tasks.get(proposal_id)
                live = bool(run and run["state"] != "cancelled")
                if live:
                    run["state"] = "running"
                    if tid is not None:
                        run["task_ids"].append(tid)
            if live:
                declined_state = (
                    "rejected"
                    if decision == "reject"
                    else "cancelled"
                    if decision == "cancel"
                    else "failed"
                )
                settled(
                    source_rid,
                    allow=accepted,
                    declined_state=declined_state,
                    outcome=lambda: p._pi_outcome(tid),
                    next_review=lambda gate: p._pi_next(source_rid, gate),
                    observed=lambda result: p._pi_observed(source_rid, proposal_id, tid, result),
                    ended=lambda state, text: p._pi_ended(source_rid, state, text),
                )
            return
        if callable(finish_provider):
            finish_provider(source_rid, allow=accepted)
        with p.lock:
            p.active_providers.pop(source_rid, None)

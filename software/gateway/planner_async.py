"""Asynchronous plan dispatch, bounded status cache, and watch notice lifecycle."""
from __future__ import annotations

import copy
from collections import OrderedDict
import hashlib
import threading

from pathlib import Path
import sys

_SOFTWARE_DIR = str(Path(__file__).resolve().parents[1])
if _SOFTWARE_DIR not in sys.path:
    sys.path.insert(0, _SOFTWARE_DIR)
from gateway.http_utils import register_gateway_module

register_gateway_module(__name__, "planner_async")

from gateway.lifecycle import RequestLedger
from gateway.http_utils import APIError, REQUEST


def plan_notice_id(rid: str) -> str:
    """Stable bounded watch notification ID for a plan request."""
    if len(rid) <= 24:
        return "plan-" + rid
    return "plan-long-" + hashlib.sha256(rid.encode()).hexdigest()[:24]


def cancelled_async_reply(rid: str) -> dict:
    return {
        "ok": True,
        "request_id": rid,
        "status": "cancelled",
        "result": None,
        "error": "plan_cancelled",
    }


class AsyncPlanCoordinator:
    """Manages bounded async plan status entries, replay ledger, and watch notices."""

    def __init__(self, planner, max_plans: int):
        self.planner = planner
        self.plans: OrderedDict[str, dict] = OrderedDict()
        self.requests = RequestLedger(planner.gateway.run, "async-replay", max_plans, APIError)

    def retire_notice(self, rid: str | None):
        """Mark an existing plan review notice as read without deleting history."""
        if rid is not None:
            try:
                self.planner.gateway.watch.notifications.acknowledge(plan_notice_id(rid))
            except Exception:
                pass

    def push_notice(self, rid: str, title: str):
        try:
            self.planner.gateway.watch.notifications.push(
                {"id": plan_notice_id(rid), "app": "RiOS Agent", "title": title[:79], "body": ""}
            )
        except Exception:
            pass

    def push_auto_approve_notice(self, pid: int, action: str):
        try:
            self.planner.gateway.watch.notifications.push(
                {
                    "id": f"auto-{pid}",
                    "app": "RiOS Agent",
                    "title": f"Auto-approved: {action}",
                    "body": "",
                }
            )
        except Exception:
            pass

    def mark_cancelled_locked(self, rid: str):
        entry = self.plans.get(rid)
        if entry:
            entry.update(status="cancelled", error="plan_cancelled", result=None)
        self.retire_notice(rid)

    def is_notice_live_locked(self, rid: str, result: dict) -> bool:
        pids = {pid for pid, source in self.planner.plan_ids.items() if source == rid}
        if result.get("proposal"):
            pids.add(result["proposal"]["id"])
        if not pids:
            return not result.get("approval_queued")
        return any(self.planner._current(pid)["state"] == "pending" for pid in pids)

    def format_reply_locked(self, entry: dict) -> dict:
        rid = entry["request_id"]
        if self.planner.requests.cancelled(rid):
            return cancelled_async_reply(rid)
        result = copy.deepcopy(entry["result"])
        if isinstance(result, dict) and result.get("proposal"):
            result["proposal"] = self.planner._current(result["proposal"]["id"])
        return {
            "ok": True,
            "request_id": rid,
            "status": entry["status"],
            "result": result,
            "error": entry["error"],
        }

    def reserve_locked(self, rid: str, signature: str, max_plans: int) -> tuple[dict, bool]:
        existing = self.plans.get(rid)
        if existing is not None:
            if existing["signature"] != signature:
                raise APIError(409, "request_conflict")
            return existing, False
        if len(self.plans) >= max_plans:
            self._evict_one_locked()
            if len(self.plans) >= max_plans:
                raise APIError(429, "async_plan_limit")
        entry = {
            "signature": signature,
            "request_id": rid,
            "status": "accepted",
            "result": None,
            "error": None,
        }
        self.requests[rid] = (signature, True)
        self.plans[rid] = entry
        return entry, True

    def _evict_one_locked(self):
        for old in list(self.plans):
            entry = self.plans[old]
            if entry["status"] == "accepted":
                continue
            if entry["status"] == "completed":
                run = self.planner.pi_runs.get(old)
                if run and run["state"] in ("awaiting_approval", "running"):
                    continue
                if any(
                    source == old
                    and self.planner._current(pid)["state"] in ("pending", "submitting")
                    for pid, source in self.planner.plan_ids.items()
                ):
                    continue
            del self.plans[old]
            return

    def lookup_or_reserve_locked(
        self, rid: str, cid: str, message: str, signature: str, fast: bool, max_plans: int
    ) -> tuple[dict | None, dict | None]:
        existing = self.plans.get(rid)
        if existing is not None:
            if existing["signature"] != signature:
                raise APIError(409, "request_conflict")
            return self.format_reply_locked(existing), None
        try:
            prior = self.requests.lookup(rid, signature)
        except APIError as err:
            if err.code == "replay_expired" and self.planner.requests.cancelled(rid):
                return cancelled_async_reply(rid), None
            raise
        if self.planner.requests.cancelled(rid):
            return cancelled_async_reply(rid), None
        if prior is not None:
            raise APIError(409, "replay_expired")
        if not fast and self.planner.requires_provider(message):
            profile = self.planner.profiles.get(cid, {}).copy()
            if not profile.get("provider", self.planner.provider).endpoint:
                raise APIError(503, "provider_offline")
        entry, _ = self.reserve_locked(rid, signature, max_plans)
        return None, entry

    def _complete(self, entry: dict, rid: str, data: dict, notice: bool):
        p = self.planner
        try:
            result = p.plan(data)
            with p.lock:
                if p.requests.cancelled(rid) or entry["status"] == "cancelled":
                    entry["status"] = "cancelled"
                    entry["error"] = "plan_cancelled"
                    return
                entry["status"] = "completed"
                entry["result"] = copy.deepcopy(result)
                if notice and self.is_notice_live_locked(rid, result):
                    self.push_notice(rid, result.get("text") or "Agent reply ready")
        except Exception as exc:
            code = exc.code if isinstance(exc, APIError) else "plan_failed"
            with p.lock:
                cancelled = (
                    p.requests.cancelled(rid)
                    or entry["status"] == "cancelled"
                    or code == "plan_cancelled"
                )
                entry["status"] = "cancelled" if cancelled else "failed"
                entry["error"] = "plan_cancelled" if cancelled else code
                if notice and not cancelled:
                    self.push_notice(rid, f"Agent failed: {code}")
            if not notice and not cancelled:
                raise
        finally:
            p._notify()

    def submit(
        self, rid: str, cid: str, message: str, data: dict, signature: str, fast: bool, max_plans: int
    ) -> dict:
        p = self.planner
        with p.lock:
            immediate, entry = self.lookup_or_reserve_locked(
                rid, cid, message, signature, fast, max_plans
            )
            if immediate is not None:
                return immediate

        if fast:
            self._complete(entry, rid, data, notice=False)
            with p.lock:
                return self.format_reply_locked(entry)

        threading.Thread(
            target=self._complete,
            args=(entry, rid, data, True),
            daemon=True,
            name=f"rio-plan-{rid[:16]}",
        ).start()
        with p.lock:
            reply = self.format_reply_locked(entry)
        if reply["status"] == "accepted":
            reply["text"] = "Dispatched; result will arrive shortly."
        return reply

    def status(self, rid: str) -> dict:
        if not isinstance(rid, str) or not REQUEST.fullmatch(rid):
            raise APIError(400, "bad_request_id")
        with self.planner.lock:
            entry = self.plans.get(rid)
            if not entry:
                if self.planner.requests.cancelled(rid):
                    return cancelled_async_reply(rid)
                raise APIError(404, "async_plan_not_found")
            return self.format_reply_locked(entry)

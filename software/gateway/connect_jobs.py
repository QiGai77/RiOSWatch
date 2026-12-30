"""One paired Connect job's worker lifecycle and verified artifact publication.

Scheduling and execution claims use the Gateway condition; network calls never
hold it. The Gateway remains the sole durable task/worker state owner.
"""
from __future__ import annotations

import hashlib
import time

from companion.connect.gateway_client import CompanionClientError
from gateway.connect_artifacts import _build_connect_attachment, _running_subtitle, _terminal_subtitle
from gateway.http_utils import (
    APIError, MAX_FILE, STATES, discard_owned_artifact,
    publish_verified_artifact, register_gateway_module,
)

register_gateway_module(__name__, "connect_jobs")

COMPANION_JOB_TIMEOUT_SECONDS = 260
COMPANION_POLL_INTERVAL_SECONDS = 0.25

class _ConnectJobRunner:
    """Poll, execute, and finalize a single paired Connect job for a task."""

    def __init__(self, gateway, task_id, ref, client, taskdir, *, timeout=COMPANION_JOB_TIMEOUT_SECONDS,
                 poll_interval=COMPANION_POLL_INTERVAL_SECONDS):
        self.gateway = gateway
        self.task_id = task_id
        self.ref = ref
        self.client = client
        self.taskdir = taskdir
        self.execution_sent = False
        self.execution_observed = False
        self.verified_terminal = None
        self.stop_sent = False
        self.deadline = time.monotonic() + timeout
        self.poll_interval = poll_interval

    def _publish(self, state, subtitle, progress=-1, *, outcome_unconfirmed=False):
        return self.gateway._publish_companion_task(
            self.task_id, state, subtitle, progress, outcome_unconfirmed=outcome_unconfirmed
        )

    def _report_interrupted(self, timeout=False):
        # A verified failure/cancellation remains authoritative even if its
        # optional full output cannot be fetched. A success without a verified
        # artifact cannot be presented as completed.
        if self.verified_terminal == "failed":
            self._publish("failed", "Connect reported failure; output unavailable")
        elif self.verified_terminal == "cancelled":
            self._publish("cancelled", "Connect cancelled; output unavailable")
        elif self.execution_sent or self.execution_observed or self.verified_terminal == "succeeded":
            reason = "status timeout" if timeout else "check locally"
            self._publish("failed", f"Connect result unconfirmed; {reason}", outcome_unconfirmed=True)
        else:
            reason = "status timeout" if timeout else "unavailable"
            self._publish("failed", f"Connect {reason} before execution; check locally")

    def _is_terminal_with_output(self, payload, state):
        if state == "succeeded":
            return True
        return payload["kind"] == "terminal.run" and (
            state == "failed" or (state == "cancelled" and self.execution_sent)
        )

    def _claim_and_execute(self):
        # Linearize the local execution claim against a watch stop.
        # Keep the companion network call outside the state lock.
        with self.gateway.cv:
            if self.gateway.closing:
                return "abort", None
            if self.gateway.companion_jobs[self.task_id]["stop"]:
                return "retry", None
            self.execution_sent = True
            if not self._publish("running", "Local owner approved; executing"):
                return "abort", None
        payload = self.client.execute(self.ref)
        state = payload["status"]
        self.execution_observed = self.execution_observed or state in ("running", "succeeded")
        return "executed", payload

    def _attach_and_complete(self, payload):
        raw, name, mime, is_image, extra = _build_connect_attachment(self.client, self.ref, payload)
        if len(raw) > MAX_FILE:
            raise APIError(413, "attachment_limit")
        with self.gateway.cv:
            if self.gateway.tasks[self.task_id]["state"] not in STATES:
                return
            info = publish_verified_artifact(self.taskdir / name, raw)
            attachment = {
                "id": self.task_id,
                "task_id": self.task_id,
                "is_image": is_image,
                "name": name,
                "size": len(raw),
                "sha256": hashlib.sha256(raw).hexdigest(),
                "mime": mime,
                **extra,
            }
            success = payload["status"] == "succeeded"
            terminal_state = "completed" if success else ("cancelled" if payload["status"] == "cancelled" else "failed")
            subtitle = _terminal_subtitle(payload) if payload["kind"] == "terminal.run" else "Verified Connect result"
            published = self.gateway._publish_companion_task(
                self.task_id, terminal_state, subtitle, 100 if success else -1, attachment
            )
            if not published:
                discard_owned_artifact(self.taskdir / name, info)

    def _finalize_terminal(self, payload, state):
        with self.gateway.cv:
            if self.gateway.tasks[self.task_id]["state"] not in STATES:
                return
        self.verified_terminal = state
        # A compact polling response never becomes a result artifact. Fetch the
        # complete, independently authorized terminal snapshot once at completion.
        if payload["kind"] == "terminal.run" and "stdout" not in payload:
            payload = self.client.status(self.ref)
            if payload["status"] != state:
                # Contradictory authenticated terminal snapshots cannot establish either outcome.
                self.verified_terminal = None
                self.execution_observed = True
                raise ValueError("terminal state changed")
        self._attach_and_complete(payload)

    def _poll_once(self):
        with self.gateway.cv:
            active = self.gateway.tasks[self.task_id]["state"] in STATES
            if not active or (self.gateway.closing and not self.execution_sent):
                return True
            wants_stop = self.gateway.companion_jobs[self.task_id]["stop"]

        if wants_stop and not self.stop_sent:
            self.stop_sent = True
            payload = self.client.stop(self.ref)
        else:
            payload = self.client.status(self.ref, summary=True)

        state = payload["status"]
        self.execution_observed = self.execution_observed or state in ("running", "succeeded")

        if state == "approved" and not self.execution_sent and not wants_stop:
            outcome, executed = self._claim_and_execute()
            if outcome == "abort":
                return True
            if outcome == "retry":
                return False
            payload = executed
            state = payload["status"]

        if self._is_terminal_with_output(payload, state):
            self._finalize_terminal(payload, state)
            return True
        if state in ("cancelled", "rejected", "expired"):
            self._publish("cancelled", "Connect " + state)
            return True
        if state == "failed":
            self._publish("failed", "Connect reported failure")
            return True
        if state == "running":
            subtitle = _running_subtitle(payload) if payload["kind"] == "terminal.run" else "Connect executing"
            self._publish("running", subtitle)
        elif state == "proposed":
            self._publish("queued", "Awaiting local operator approval")

        with self.gateway.cv:
            self.gateway.cv.wait(timeout=self.poll_interval)
        return False

    def run(self):
        try:
            while time.monotonic() < self.deadline:
                if self._poll_once():
                    return
            self._report_interrupted(timeout=True)
        except (CompanionClientError, APIError, OSError, ValueError, KeyError, TypeError, ImportError):
            self._report_interrupted()

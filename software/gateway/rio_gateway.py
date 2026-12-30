#!/usr/bin/env python3
"""Bounded, owner-authenticated RiOS gateway. No shell or remote device commands."""
import argparse
from collections import OrderedDict
import copy
import hashlib
import hmac
import importlib
import json
import os
import secrets
import sqlite3
import stat
import sys
import threading
import time
from pathlib import Path

_SOFTWARE_DIR = str(Path(__file__).resolve().parents[1])
if _SOFTWARE_DIR not in sys.path:
    sys.path.insert(0, _SOFTWARE_DIR)

from services import WatchServices
from companion.client import CompanionClient, CompanionClientError
from gateway.http_utils import (
    APIError,
    BLOCK,
    MAX_ACTIVE,
    MAX_ASR,
    MAX_BODY,
    MAX_FILE,
    MAX_REQUESTS,
    MAX_TASKS,
    MAX_TTS,
    MAX_VOICE_TEXT_BYTES,
    NAME,
    NoRedirect,
    REQUEST,
    STATES,
    VOICE_CACHE_MAX,
    _same_artifact,
    bounded_context,
    bounded_history,
    checked_id,
    checked_name,
    context_size,
    decode_request_json,
    discard_owned_artifact,
    preview_rgb565,
    provider_response_length,
    publish_json_archive,
    publish_verified_artifact,
    read_request_payload,
    read_json_archive,
    register_gateway_module,
    replace_verified_json_settings,
    safe_open,
    strict_provider_json,
    valid_voice_transcript,
    validate_png,
    wav_duration,
    wav_from_pcm,
)
from gateway.providers import DS_BASE, DeepSeekProvider, Provider, provider_from_environment
from gateway.http_server import Handler, RiOSServer, RiOSTLSServer, serve, serve_tls

register_gateway_module(__name__, "rio_gateway")


def _import_sibling(module_name, attr_name):
    """Import a sibling gateway module matching the active package context."""
    target = f"gateway.{module_name}"
    return getattr(importlib.import_module(target), attr_name)


RequestLedger = _import_sibling("lifecycle", "RequestLedger")


class Gateway:
    def __init__(self, workspace, token, provider=None, step_delay=0.12, planner_provider=None, companion=None):
        if len(token) < 24 or len(token) > 256 or not token.isascii() or any(c.isspace() for c in token):
            raise ValueError("RIO_GATEWAY_TOKEN must be 24-256 ASCII nonspace characters")
        tokens_from_environment = _import_sibling("agent_notices", "tokens_from_environment")
        self.agent_notice_tokens = tokens_from_environment(token)
        root = Path(workspace).expanduser().resolve()
        root.mkdir(mode=0o700, parents=True, exist_ok=True)
        self.inbox = root / "inbox"
        self.run = root / ("run-" + secrets.token_hex(8))
        media = root / "media"
        self.profile_dir = root / "personal"
        for directory in (self.inbox, self.run, media, self.profile_dir):
            directory.mkdir(mode=0o700, exist_ok=True)
            if directory.is_symlink() or not directory.is_dir():
                raise ValueError("workspace must use real directories")
        self.token = token
        self.watch = WatchServices(media)
        self.provider = provider or DeepSeekProvider()
        voice_from_environment = _import_sibling("local_voice", "voice_from_environment")
        try:
            self.voice_provider = voice_from_environment()
        except BaseException:
            self.watch.close()
            raise
        self.delay = step_delay
        self.cv = threading.Condition()
        self.epoch = secrets.randbelow(0xFFFFFFFF) + 1
        self.seq = 1
        self._snapshot_approval_key = None
        self._snapshot_seq = 0
        self.tasks = {}
        self.task_alerted = set()
        self.companion_jobs = {}
        self.companion_revoked = False
        self.attachments = {}
        self.requests = RequestLedger(self.run, "gateway-replay", MAX_REQUESTS, APIError)
        self.conversations = OrderedDict()
        self.live_workers = set()
        self.local_workflows = set()
        self.closing = False
        self.archive_protected = set()
        self.archive_hooks = []
        self.chat_busy = set()
        self.voice_cache = {}
        self.voice_cache_bytes = 0
        self.voice_active = False
        self.next_id = 1
        planner_cls = _import_sibling("agent_planner", "Planner")
        self.planner = planner_cls(
            self,
            provider=planner_provider,
            companion=companion if companion is not None else CompanionClient.from_env(),
        )
        try:
            from gateway.task_recovery import TaskRecovery
            self.task_recovery = TaskRecovery(root, self.run)
            personal_cls = _import_sibling("personal_context", "PersonalContext")
            self.personal = personal_cls(self, root)
            self.watch.notifications.personal = self.personal.reminders
            self.task_recovery.recover(self.personal.reminders, force=True)
        except BaseException:
            if hasattr(self, "task_recovery"):
                self.task_recovery.close()
            self.voice_provider.close()
            self.watch.close()
            raise

    def auth(self, header):
        return isinstance(header, str) and hmac.compare_digest(header.encode(), ("Bearer " + self.token).encode())

    def _record_terminal_alerts(self):
        # Called only while cv is held. A short SQLite timeout prevents
        # notification storage contention from blocking task execution.
        personal = getattr(self, "personal", None)
        if personal is None:
            return
        for tid, task in self.tasks.items():
            if tid not in self.task_alerted and task["state"] not in STATES:
                try:
                    event = {**task, "state": "unconfirmed"} if task.get("outcome_unconfirmed") else task
                    self.task_recovery.finish(tid, event["state"])
                    recorded = personal.reminders.record_task(self.run.name, event) and personal.automations.record_terminal(
                        self.run.name, event
                    )
                    if recorded:
                        self.task_recovery.marked_noticed(self.run.name, tid)
                        self.task_alerted.add(tid)
                    else:
                        break
                except (OSError, sqlite3.Error):
                    # The next state change or watch poll retries, without replaying the task.
                    break

    def bump(self):
        self._record_terminal_alerts()
        self.seq += 1
        self.cv.notify_all()

    def begin_shutdown(self):
        """Fence new work, wake local workers and drain verified results briefly.

        A local file/static workflow can be stopped by this process. An
        external operation already claimed may finish independently, so allow
        its verified result during a bounded grace period and report anything
        still unresolved as unconfirmed, never as a confirmed remote stop.
        """
        with self.cv:
            if self.closing:
                return
            self.closing = True
            # Stop claiming new scheduled work before draining workers. Durable
            # terminal receipts can still be inserted; the next run delivers
            # any pending notice without replaying the completed task.
            manager = getattr(getattr(self, "personal", None), "automations", None)
            if manager is not None:
                manager.stop.set()
                manager.wake.set()
            changed = False
            for tid, task in self.tasks.items():
                if task["state"] in STATES and (
                    task["kind"] == "files" or tid in self.local_workflows or task.get("mcp_call_started") is False
                ):
                    task.update(state="cancelled", subtitle="Gateway closed; local task stopped")
                    changed = True
            if changed:
                self.bump()
            else:
                self.cv.notify_all()
            self.cv.wait_for(lambda: not self.live_workers, timeout=1.0)
            changed = False
            for task in self.tasks.values():
                if task["state"] in STATES:
                    task.update(state="failed", subtitle="Gateway closed; outcome unconfirmed", outcome_unconfirmed=True)
                    changed = True
            if changed:
                self.bump()
            else:
                self.cv.notify_all()
            # Retry terminal receipts before relinquishing the live-run lease.
            self._record_terminal_alerts()
            self.task_recovery.close()

    def task_history(self):
        self.task_recovery.recover(self.personal.reminders)
        try:
            return {"ok": True, **self.task_recovery.history()}
        except (OSError, sqlite3.Error):
            raise APIError(503, "task_history_unavailable") from None

    def snapshot(self):
        self.task_recovery.recover(self.personal.reminders)
        with self.cv:
            tasks = []
            for task in self.tasks.values():
                view = {k: task[k] for k in ("id", "kind", "state", "progress", "title", "subtitle", "shots", "files")}
                view["can_resume"] = task["state"] == "paused"
                view["can_stop"] = task["state"] in STATES
                # Keep the existing native task enum; older clients ignore
                # this optional evidence flag, newer clients can distinguish
                # an unresolved remote result from confirmed task failure.
                if task.get("outcome_unconfirmed") is True:
                    view["outcome_unconfirmed"] = True
                tasks.append(view)
            # Active-first, then most-recent terminal, bounded snapshot.
            tasks.sort(key=lambda t: (t["state"] not in STATES, t["id"] if t["state"] in STATES else -t["id"]))
            pending = self.planner.snapshot()
            approval = pending[0] if pending else None
            key = (approval["id"], approval["digest"]) if approval else None
            # Proposal expiry is lazy and may be observed by any planner call.
            # A changed approval head must never be returned with the same
            # sequence: the native ESP32/host clients ignore equal sequences.
            if self._snapshot_seq == self.seq and key != self._snapshot_approval_key:
                self.bump()
            self._snapshot_approval_key = key
            self._snapshot_seq = self.seq
            visible_ids = {t["id"] for t in tasks[:6]}
            return {
                "session_epoch": self.epoch,
                "seq": self.seq,
                "service": "online",
                "status": "Local gateway",
                "proposal": approval,
                "tasks": tasks[:6],
                "active": sum(t["state"] in STATES for t in tasks),
                "attachments": [dict(a) for a in self.attachments.values() if a["task_id"] in visible_ids],
            }

    def _make_task_room(self, require_active_slot=True):
        """Archive only exited terminal tasks, never active/cancel-cleanup workers.
        Immutable artifact metadata and files remain accessible by scoped IDs."""
        if self.closing:
            raise APIError(503, "gateway_closing")
        active_count = sum(t["state"] in STATES or tid in self.live_workers for tid, t in self.tasks.items())
        if require_active_slot and active_count >= MAX_ACTIVE:
            raise APIError(429, "task_limit")
        if len(self.tasks) >= MAX_TASKS:
            # Retry pending durable terminal receipts before eviction, even
            # without a watch notification poll. Archiving an unrecorded
            # terminal event used to drop its notification and hook forever.
            self._record_terminal_alerts()
        while len(self.tasks) >= MAX_TASKS:
            eligible = [
                tid
                for tid, task in self.tasks.items()
                if task["state"] not in STATES and tid not in self.live_workers and tid not in self.archive_protected
            ]
            candidate = next((tid for tid in eligible if tid in self.task_alerted), None)
            if candidate is None:
                raise APIError(429, "task_alert_backlog" if eligible else "task_limit")
            task = self.tasks[candidate]
            path = self.run / str(candidate) / ".task-archive.json"
            data = {"task": task, "attachment": self.attachments.get(candidate)}
            try:
                for hook in self.archive_hooks:
                    hook(candidate)
                publish_json_archive(path, data)
            except OSError:
                raise APIError(503, "task_archive_failed") from None
            self.tasks.pop(candidate)
            self.task_alerted.discard(candidate)
            self.attachments.pop(candidate, None)
            self.companion_jobs.pop(candidate, None)
            self.local_workflows.discard(candidate)

    @staticmethod
    def _valid_attachment(attach, tid):
        """Validate persisted identity and filename before resolving a task artifact."""
        if type(attach) is not dict:
            return False
        name, digest = attach.get("name"), attach.get("sha256")
        # Hash tasks append .sha256 to an otherwise valid 40-byte source name.
        name_ok = isinstance(name, str) and (
            NAME.fullmatch(name) or
            (name.endswith(".sha256") and NAME.fullmatch(name[:-7]))
        )
        return bool(name_ok and
                    all(type(attach.get(key)) is int and attach[key] == tid for key in ("id", "task_id")) and
                    type(attach.get("is_image")) is bool and
                    type(attach.get("size")) is int and 0 <= attach["size"] <= MAX_FILE and
                    isinstance(digest, str) and len(digest) == 64 and
                    all(c in "0123456789abcdef" for c in digest))

    def _archived(self, tid):
        checked_id(tid)
        try:
            old = read_json_archive(self.run / str(tid) / ".task-archive.json", 128 * 1024)
            if type(old) is not dict or set(old) != {"task", "attachment"}:
                raise ValueError("invalid task archive")
            task, attach = old["task"], old["attachment"]
            if (type(task) is not dict or type(task.get("id")) is not int or task["id"] != tid or
                    task.get("state") not in ("completed", "failed", "cancelled") or
                    not all(isinstance(task.get(k), str) for k in ("kind", "title", "subtitle")) or
                    not all(type(task.get(k)) is int for k in ("progress", "shots", "files")) or
                    (attach is not None and not self._valid_attachment(attach, tid))):
                raise ValueError("invalid task archive metadata")
            return old
        except FileNotFoundError:
            return None
        except (OSError, ValueError):
            raise APIError(503, "task_archive_failed") from None

    def task_record(self, tid):
        with self.cv:
            task = self.tasks.get(tid)
            if task is None:
                old = self._archived(tid)
                task = old["task"] if old else None
            return copy.deepcopy(task)

    def attachment_record(self, tid):
        with self.cv:
            attach = self.attachments.get(tid)
            if attach is None and tid not in self.tasks:
                old = self._archived(tid)
                attach = old["attachment"] if old else None
            return copy.deepcopy(attach)

    def _start_worker(self, tid, worker, *args):
        # Caller must hold the condition until thread registration is complete.
        # Fail closed before the worker is started if its crash receipt cannot
        # be persisted. A known local rejection cannot dispatch remotely.
        try:
            self.task_recovery.begin(self.tasks[tid])
        except (OSError, sqlite3.Error):
            self.tasks[tid].update(state="failed", subtitle="Task recovery storage unavailable")
            self.bump()
            return
        self.live_workers.add(tid)

        def run():
            try:
                worker(*args)
            finally:
                with self.cv:
                    self.live_workers.discard(tid)
                    self.cv.notify_all()

        try:
            threading.Thread(target=run, daemon=True, name=f"rio-task-{tid}").start()
        except RuntimeError:
            self.live_workers.discard(tid)
            self.tasks[tid].update(state="failed", subtitle="Worker unavailable")
            self.bump()

    def _idempotent(self, operation, data, work):
        rid = data.get("request_id")
        if not isinstance(rid, str) or not REQUEST.fullmatch(rid):
            raise APIError(400, "bad_request_id")
        signature = json.dumps([operation, data], sort_keys=True, separators=(",", ":"))
        with self.cv:
            prior = self.requests.lookup(rid, signature)
            if prior:
                if prior[0] != signature:
                    raise APIError(409, "request_conflict")
                if prior[1] is None:
                    raise APIError(409, "request_in_progress")
                return copy.deepcopy(prior[1])
            self.requests[rid] = (signature, None)
            try:
                result = work()
            except APIError:
                self.requests.pop(rid, None)  # Validation/retryable failure before worker start.
                raise
            self.requests.finish_reserved(rid, signature, copy.deepcopy(result))
            return result

    def submit(self, data):
        if set(data) - {"request_id", "kind", "name", "steps"}:
            raise APIError(400, "bad_fields")
        kind = data.get("kind")
        name = checked_name(data.get("name"))
        steps = data.get("steps", 10)
        if kind not in ("generate", "hash", "image") or type(steps) is not int or not 1 <= steps <= 20:
            raise APIError(400, "bad_task")
        if kind == "image" and not name.lower().endswith(".png"):
            raise APIError(400, "png_required")

        def start():
            self._make_task_room()
            if kind in ("hash", "image"):
                try:
                    fp, _ = safe_open(self.inbox, name)
                    fp.close()
                except OSError:
                    raise APIError(404, "file_not_found") from None
            task_id = checked_id(self.next_id)
            self.next_id += 1
            taskdir = self.run / str(task_id)
            try:
                taskdir.mkdir(mode=0o700)
            except OSError:
                # No task or worker has been published. Report a retryable
                # admission failure instead of stranding the request ledger.
                raise APIError(503, "task_workspace_unavailable") from None
            title_prefix = {"generate": "Generate ", "hash": "Hash ", "image": "Import image "}[kind]
            self.tasks[task_id] = {
                "id": task_id,
                "kind": "files",
                "state": "queued",
                "progress": 0,
                "title": title_prefix + name,
                "subtitle": "Queued",
                "shots": 0,
                "files": 0,
            }
            self.bump()
            self._start_worker(task_id, self._worker, task_id, kind, name, steps, taskdir)
            return {"ok": True, "task_id": task_id}

        return self._idempotent("submit", data, start)

    def register_companion(self, ref, summary, client):
        """Called only by planner after an explicit watch decision and genuine companion proposal.
        The paired local operator must still approve independently before execution."""
        with self.cv:
            if self.companion_revoked:
                raise APIError(503, "companion_offline")
            self._make_task_room()
            if not isinstance(summary, str) or len(summary.encode("utf-8")) > 55:
                raise APIError(400, "invalid_companion_summary")
            task_id = checked_id(self.next_id)
            self.next_id += 1
            taskdir = self.run / str(task_id)
            taskdir.mkdir(mode=0o700)
            self.tasks[task_id] = {
                "id": task_id,
                "kind": "phone" if summary.startswith("android.") else "computer",
                "state": "queued",
                "progress": -1,
                "title": summary,
                "subtitle": "Awaiting local operator approval",
                "shots": 0,
                "files": 0,
            }
            self.companion_jobs[task_id] = {"stop": False}
            self.bump()
            self._start_worker(task_id, self._companion_worker, task_id, ref, client, taskdir)
        return task_id

    def _publish_companion_task(self, task_id, state, subtitle, progress=-1, attachment=None, *, outcome_unconfirmed=False):
        """One publication point for both companion transports.
        The worker authenticates and validates the result first. Terminal states
        cannot be reopened by stale status or error responses; attachment metadata
        becomes visible atomically with the terminal task state.
        """
        with self.cv:
            task = self.tasks.get(task_id)
            if task is None or task_id not in self.companion_jobs or task["state"] not in STATES:
                return False
            if state not in ("queued", "running", "completed", "failed", "cancelled"):
                return False
            if outcome_unconfirmed and (state != "failed" or attachment is not None):
                return False
            if state == "queued" and task["state"] != "queued":
                return False
            if state in STATES and self.companion_jobs[task_id]["stop"]:
                # Stale poll responses must not erase the owner's stop receipt.
                subtitle = "Stop requested; awaiting companion"
            if attachment is not None:
                if state in STATES or attachment.get("task_id") != task_id or task_id in self.attachments:
                    return False
                self.attachments[task_id] = attachment
                task.update(shots=int(attachment["is_image"]), files=int(not attachment["is_image"]))
            if outcome_unconfirmed:
                task["outcome_unconfirmed"] = True
            changed = (task["state"], task["subtitle"], task["progress"]) != (state, subtitle, progress)
            if attachment is not None or outcome_unconfirmed or changed:
                task.update(state=state, subtitle=subtitle, progress=progress)
                self.bump()
            return True

    def _collect_companion_artifact(self, task_id, ref, client, taskdir, proposal):
        with self.cv:
            if self.tasks[task_id]["state"] not in STATES:
                return
        if proposal["action"]["kind"] == "pc.capture_rios_frame":
            raw, _meta = client.artifact(ref)
            validate_png(raw)
            name, is_image = "companion-frame.png", True
        else:
            raw = json.dumps(proposal.get("result", {}), ensure_ascii=False, indent=2).encode("utf-8")
            name, is_image = "companion-result.json", False
            if len(raw) > MAX_FILE:
                raise APIError(413, "attachment_limit")
        with self.cv:
            if self.tasks[task_id]["state"] not in STATES:
                return
            info = publish_verified_artifact(taskdir / name, raw)
            attachment = {
                "id": task_id,
                "task_id": task_id,
                "is_image": is_image,
                "name": name,
                "size": len(raw),
                "sha256": hashlib.sha256(raw).hexdigest(),
                "mime": "image/png" if is_image else "application/json",
            }
            if not self._publish_companion_task(task_id, "completed", "Verified companion result", 100, attachment):
                discard_owned_artifact(taskdir / name, info)

    def _companion_worker(self, task_id, ref, client, taskdir):
        # No arbitrary shell or automatic remote approval. Execute once only after
        # the independently authenticated local operator approved the exact digest.
        execution_sent = False
        execution_observed = False
        stop_sent = False
        deadline = time.monotonic() + 180

        def publish(state, subtitle, progress=-1, *, outcome_unconfirmed=False):
            return self._publish_companion_task(
                task_id, state, subtitle, progress, outcome_unconfirmed=outcome_unconfirmed
            )

        def interrupted(timeout=False):
            # Claiming execution is the uncertainty boundary: the client may
            # have sent the operation even when its response never arrives.
            if execution_sent or execution_observed:
                suffix = "status timeout" if timeout else "check locally"
                publish("failed", "Companion result unconfirmed; " + suffix, outcome_unconfirmed=True)
            else:
                reason = "status timeout" if timeout else "unavailable"
                publish("failed", f"Companion {reason} before execution; check locally")

        try:
            while time.monotonic() < deadline:
                with self.cv:
                    if self.tasks[task_id]["state"] not in STATES or (self.closing and not execution_sent):
                        return
                    wants_stop = self.companion_jobs[task_id]["stop"]
                if wants_stop and not stop_sent:
                    stop_sent = True
                    proposal = client.stop(ref)
                else:
                    proposal = client.status(ref)
                state = proposal["status"]
                execution_observed = execution_observed or state in ("running", "succeeded")
                if state == "approved" and not execution_sent and not wants_stop:
                    # Status was obtained outside the lock. Claim execution only
                    # if cancellation has not won while that poll was in flight.
                    with self.cv:
                        if self.closing:
                            return
                        if self.companion_jobs[task_id]["stop"]:
                            continue
                        execution_sent = True
                        if not publish("running", "Operator approved; executing"):
                            return
                    proposal = client.execute(ref)
                    state = proposal["status"]
                    execution_observed = execution_observed or state in ("running", "succeeded")
                if state == "succeeded":
                    self._collect_companion_artifact(task_id, ref, client, taskdir, proposal)
                    return
                if state in ("cancelled", "rejected", "expired"):
                    publish("cancelled", "Companion " + state)
                    return
                if state == "failed":
                    publish("failed", "Companion reported failure")
                    return
                if state == "running":
                    publish("running", "Companion executing")
                elif state == "proposed":
                    publish("queued", "Awaiting local operator approval")
                with self.cv:
                    self.cv.wait(timeout=0.4)
            interrupted(timeout=True)
        except (CompanionClientError, APIError, OSError, ValueError, KeyError, TypeError):
            interrupted()

    def action(self, data):
        if set(data) != {"request_id", "action", "task_id", "session_epoch"}:
            raise APIError(400, "bad_fields")
        if type(data["session_epoch"]) is not int or data["session_epoch"] != self.epoch:
            raise APIError(409, "session_mismatch")
        task_id, action = checked_id(data["task_id"]), data["action"]
        if not isinstance(action, str) or action not in ("pause", "resume", "cancel"):
            raise APIError(400, "bad_action")

        def update():
            if self.closing:
                raise APIError(503, "gateway_closing")
            task = self.tasks.get(task_id)
            if not task:
                raise APIError(404, "task_not_found")
            state = task["state"]
            if task_id in self.companion_jobs:
                if action != "cancel" or state not in STATES:
                    raise APIError(409, "invalid_transition")
                self.companion_jobs[task_id]["stop"] = True
                task["subtitle"] = "Stop requested; awaiting companion"
                self.bump()
                return {"ok": True, "task_id": task_id, "state": state}
            if action == "pause" and state in ("queued", "running"):
                new_state = "paused"
            elif action == "resume" and state == "paused":
                new_state = "running"
            elif action == "cancel" and state in STATES:
                if task.get("mcp_call_started") is True:
                    # Stop the local wait/subprocess, not an operation the
                    # external tool may already have performed.
                    task.update(
                        state="failed",
                        subtitle="MCP stop requested; result unconfirmed",
                        outcome_unconfirmed=True,
                    )
                    self.bump()
                    return {"ok": True, "task_id": task_id, "state": "failed", "outcome_unconfirmed": True}
                new_state = "cancelled"
            else:
                raise APIError(409, "invalid_transition")
            task["state"] = new_state
            task["subtitle"] = new_state.capitalize()
            self.bump()
            return {"ok": True, "task_id": task_id, "state": new_state}

        return self._idempotent("action", data, update)

    def _ready(self, task_id):
        with self.cv:
            task = self.tasks[task_id]
            while task["state"] == "paused":
                self.cv.wait()
            if task["state"] not in STATES:
                return False
            if task["state"] == "queued":
                task["state"] = "running"
                self.bump()
            return True

    def _advance(self, task_id, n, total):
        with self.cv:
            task = self.tasks[task_id]
            if task["state"] == "running":
                task["progress"] = min(99, 100 * n // max(1, total))
                task["subtitle"] = f"{n}/{total} blocks processed"
                self.bump()

    def _run_generate_task(self, task_id, steps, part, write, on_open):
        with part.open("xb") as out:
            on_open(os.fstat(out.fileno()))
            for step in range(steps):
                if not self._ready(task_id):
                    return False
                chunk = (f"RiOS task {task_id:08d} block {step:02d}\n".encode() * 2048)[:BLOCK]
                write(out, chunk)
                self._advance(task_id, step + 1, steps)
                time.sleep(self.delay)
        return True

    def _run_image_task(self, task_id, name, part, write, on_open):
        fp, length = safe_open(self.inbox, name)
        processed = 0
        with fp, part.open("xb") as out:
            on_open(os.fstat(out.fileno()))
            while True:
                if not self._ready(task_id):
                    return False
                chunk = fp.read(BLOCK)
                if not chunk:
                    break
                processed += len(chunk)
                if processed > MAX_FILE:
                    raise APIError(400, "invalid_file")
                write(out, chunk)
                self._advance(task_id, processed, length)
                time.sleep(self.delay)
        return True

    def _run_hash_task(self, task_id, name, part, write, on_open):
        digest = hashlib.sha256()
        fp, length = safe_open(self.inbox, name)
        processed = 0
        with fp:
            while True:
                if not self._ready(task_id):
                    return False
                chunk = fp.read(BLOCK)
                if not chunk:
                    break
                processed += len(chunk)
                if processed > MAX_FILE:
                    raise APIError(400, "invalid_file")
                digest.update(chunk)
                self._advance(task_id, processed, length)
                time.sleep(self.delay)
        with part.open("xb") as out:
            on_open(os.fstat(out.fileno()))
            write(out, f"{digest.hexdigest()}  {name}\n".encode())
        return True

    def _verify_and_publish_worker_artifact(self, task_id, kind, filename, taskdir, part, info, expected, expected_size):
        # Compare the actual on-disk bytes to the intended output, not
        # just a checksum newly computed from possibly damaged bytes.
        with part.open("rb") as f:
            if not _same_artifact(info, os.fstat(f.fileno())):
                raise OSError("local artifact changed")
            raw = f.read(MAX_FILE + 1)
        intended_sha = expected.hexdigest()
        if len(raw) != expected_size or len(raw) > MAX_FILE or hashlib.sha256(raw).hexdigest() != intended_sha:
            raise OSError("local artifact write verification failed")
        if kind == "image":
            validate_png(raw)
        with self.cv:
            task = self.tasks[task_id]
            while task["state"] == "paused":
                self.cv.wait()
            if task["state"] not in STATES:
                return
            if not _same_artifact(info, part.lstat()):
                raise OSError("local artifact changed")
            final = taskdir / filename
            os.link(part, final)
            try:
                part.unlink()
            except BaseException:
                discard_owned_artifact(final, info)
                raise
            aid = task_id  # one attachment per task, stable and unique in the process
            self.attachments[aid] = {
                "id": aid,
                "task_id": task_id,
                "is_image": kind == "image",
                "name": filename,
                "size": expected_size,
                "sha256": intended_sha,
            }
            task.update(
                state="completed",
                progress=100,
                subtitle="Verified file ready",
                shots=int(kind == "image"),
                files=int(kind != "image"),
            )
            self.bump()

    def _worker(self, task_id, kind, name, steps, taskdir):
        part = taskdir / ".partial"
        # hash report extension may exceed the user name limit only internally.
        filename = name if kind in ("generate", "image") else name + ".sha256"
        info = None
        expected = hashlib.sha256()
        expected_size = 0

        def on_open(stat_info):
            nonlocal info
            info = stat_info

        def write(out, chunk):
            nonlocal expected_size
            if out.write(chunk) != len(chunk):
                raise OSError("incomplete local artifact write")
            expected.update(chunk)
            expected_size += len(chunk)

        try:
            if not self._ready(task_id):
                return
            if kind == "generate":
                completed = self._run_generate_task(task_id, steps, part, write, on_open)
            elif kind == "image":
                completed = self._run_image_task(task_id, name, part, write, on_open)
            else:
                completed = self._run_hash_task(task_id, name, part, write, on_open)
            if not completed:
                return
            self._verify_and_publish_worker_artifact(
                task_id, kind, filename, taskdir, part, info, expected, expected_size
            )
        except (OSError, APIError):
            with self.cv:
                task = self.tasks[task_id]
                if task["state"] in STATES:
                    task.update(state="failed", subtitle="File operation failed")
                    self.bump()
        finally:
            discard_owned_artifact(part, info)

    def attachment(self, task_id, aid):
        with self.cv:
            attach = self.attachment_record(task_id) if task_id == aid else None
            if attach is None:
                raise APIError(404, "attachment_not_found")
            if not self._valid_attachment(attach, task_id):
                raise APIError(409, "attachment_integrity")
            attach = dict(attach)
        # Resolve through internally generated private run/task folders, never request path.
        path = self.run / str(task_id) / attach["name"]
        if path.parent.is_symlink() or path.is_symlink():
            raise APIError(409, "attachment_integrity")
        try:
            fd = os.open(path, os.O_RDONLY | getattr(os, "O_NOFOLLOW", 0) | getattr(os, "O_NONBLOCK", 0))
            with os.fdopen(fd, "rb") as f:
                if not stat.S_ISREG(os.fstat(f.fileno()).st_mode):
                    raise APIError(409, "attachment_integrity")
                raw = f.read(MAX_FILE + 1)
        except OSError:
            raise APIError(409, "attachment_integrity") from None
        if len(raw) != attach["size"] or not hmac.compare_digest(hashlib.sha256(raw).hexdigest(), attach["sha256"]):
            raise APIError(409, "attachment_integrity")
        return attach, raw

    def voice(self, operation, rid, epoch, content, params=None):
        if str(epoch) != str(self.epoch):
            raise APIError(409, "session_mismatch")
        if not isinstance(rid, str) or not REQUEST.fullmatch(rid):
            raise APIError(400, "bad_request_id")
        signature = json.dumps([operation, hashlib.sha256(content).hexdigest(), params], sort_keys=True)
        with self.cv:
            prior = self.requests.lookup(rid, signature)
            if prior:
                if prior[0] != signature:
                    raise APIError(409, "request_conflict")
                if prior[1] is None:
                    raise APIError(409, "request_in_progress")
                if rid in self.voice_cache:
                    return self.voice_cache[rid]
                if isinstance(prior[1], APIError):
                    raise APIError(prior[1].status, prior[1].code)
                raise APIError(409, "replay_expired")
            # Prior receipts remain authoritative during shutdown, but no
            # new voice request may claim a provider once closing begins.
            if self.closing:
                raise APIError(503, "gateway_closing")
            callback = self.voice_provider.callback(operation, self.provider)
            if not callable(callback):
                raise APIError(503, "provider_offline")
            if self.voice_active:
                raise APIError(409, "voice_busy")
            self.requests[rid] = (signature, None)
            self.voice_active = True
        try:
            try:
                if operation == "asr":
                    result = callback(content)
                    if (
                        not isinstance(result, dict)
                        or result.get("ok") is not True
                        or not valid_voice_transcript(result.get("text"))
                        or type(result.get("duration_ms")) is not int
                        or not 0 <= result["duration_ms"] <= 16000
                    ):
                        raise APIError(502, "provider_error")
                else:
                    voice_id = getattr(self, "watch_voice", params["voice_id"])
                    result = callback(content.decode("utf-8"), voice_id, params["format"])
                    if not isinstance(result, bytes) or not result or len(result) > MAX_TTS + 44:
                        raise APIError(502, "provider_error")
                # Serialize/size the ASR result inside the error receipt
                # boundary. Invalid Unicode or JSON must not strand this
                # exact request forever as in-progress after a provider call.
                size = len(result) if isinstance(result, bytes) else context_size(result)
                if size > VOICE_CACHE_MAX:
                    raise APIError(502, "provider_error")
            except Exception as exc:
                err = APIError(exc.status, exc.code) if isinstance(exc, APIError) else APIError(502, "provider_error")
                with self.cv:
                    try:
                        self.requests.finish_reserved(rid, signature, err)
                    except Exception:
                        pass
                if isinstance(exc, APIError):
                    raise
                raise APIError(502, "provider_error") from None
            with self.cv:
                self.requests.finish_reserved(rid, signature, "voice_done")
                while self.voice_cache and self.voice_cache_bytes + size > VOICE_CACHE_MAX:
                    oldest = next(iter(self.voice_cache))
                    value = self.voice_cache.pop(oldest)
                    self.voice_cache_bytes -= len(value) if isinstance(value, bytes) else context_size(value)
                self.voice_cache[rid] = result
                self.voice_cache_bytes += size
            return result
        finally:
            with self.cv:
                self.voice_active = False

    def chat(self, data):
        if (
            set(data) - {"request_id", "message", "conversation_id"}
            or not isinstance(data.get("message"), str)
            or not 1 <= len(data["message"]) <= 4096
        ):
            raise APIError(400, "bad_message")
        try:
            data["message"].encode("utf-8")
        except UnicodeEncodeError:
            raise APIError(400, "bad_message") from None
        rid = data.get("request_id")
        cid = data.get("conversation_id", "default")
        if not isinstance(rid, str) or not REQUEST.fullmatch(rid) or not isinstance(cid, str) or not REQUEST.fullmatch(cid):
            raise APIError(400, "bad_request_id")
        signature = json.dumps(["chat", data], sort_keys=True)
        message = {"role": "user", "content": data["message"]}
        with self.cv:
            prior = self.requests.lookup(rid, signature)
            if prior:
                if prior[0] != signature:
                    raise APIError(409, "request_conflict")
                if prior[1] is None:
                    raise APIError(409, "request_in_progress")
                if isinstance(prior[1], APIError):
                    raise APIError(prior[1].status, prior[1].code)
                return copy.deepcopy(prior[1])
            if not self.provider.endpoint:
                raise APIError(503, "provider_offline")
            if cid in self.chat_busy:
                raise APIError(409, "conversation_busy")
            if cid not in self.conversations and len(self.conversations) >= 16:
                evict = next((c for c in self.conversations if c not in self.chat_busy), None)
                if evict is None:
                    raise APIError(429, "conversation_busy")
                self.conversations.pop(evict)
            messages = bounded_context(self.conversations.get(cid, []), message)
            self.requests[rid] = (signature, None)
            self.conversations.setdefault(cid, [])
            self.conversations.move_to_end(cid)
            self.chat_busy.add(cid)
        try:
            text = self.provider.chat(messages)
            if not isinstance(text, str) or not text or len(text) > 8192 or "\0" in text:
                raise APIError(502, "provider_error")
            result = {"ok": True, "text": text}
            # Validate/size the UTF-8 history before committing the receipt.
            history = bounded_history(messages + [{"role": "assistant", "content": text}])
            with self.cv:
                self.requests.finish_reserved(rid, signature, result)
                self.conversations[cid] = history
            return result
        except Exception as exc:
            code = exc.code if isinstance(exc, APIError) else "provider_error"
            status = exc.status if isinstance(exc, APIError) else 502
            with self.cv:
                try:
                    self.requests.finish_reserved(rid, signature, APIError(status, code))
                except Exception:
                    pass
            raise APIError(status, code) from None
        finally:
            with self.cv:
                self.chat_busy.discard(cid)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--workspace", required=True)
    parser.add_argument("--port", type=int, default=8765)
    parser.add_argument("--tls-bind", help="Explicit private LAN address (requires cert/key and strong token)")
    parser.add_argument("--tls-cert")
    parser.add_argument("--tls-key")
    args = parser.parse_args()
    if any((args.tls_bind, args.tls_cert, args.tls_key)) and not all((args.tls_bind, args.tls_cert, args.tls_key)):
        parser.error("all --tls-bind, --tls-cert, --tls-key are required")
    provider = provider_from_environment()
    token = os.getenv("RIO_GATEWAY_TOKEN", "")
    if args.tls_bind:
        server = serve_tls(args.workspace, token, args.tls_bind, args.tls_cert, args.tls_key, args.port, provider)
    else:
        server = serve(args.workspace, token, args.port, provider)
    with server:
        if args.tls_bind:
            print("RiOS gateway on https://" + args.tls_bind + ":" + str(server.server_address[1]), flush=True)
        else:
            print("RiOS gateway on http://127.0.0.1:" + str(server.server_address[1]), flush=True)
        server.serve_forever()


if __name__ == "__main__":
    main()

"""Owner-operated RiOS Connect integration with the existing native gateway.

Runs beside an explicitly paired foreground companion. Native clients reuse
/v1/plan, /v1/snapshot, /v1/proposals/ID/decision, /v1/actions and task attachments.
No model-selected arbitrary device operations and no automatic remote approval.
"""
from __future__ import annotations

import argparse
import copy
import getpass
import hashlib
import hmac
import io
import ipaddress
import json
import os
import re
import ssl
import sys
import time
import types
from pathlib import Path

if __package__ in (None, ""):
    sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from companion.connect.gateway_client import CompanionClientError, ConnectClient, ConnectRef
from gateway.agent_planner import Planner, Proposal, unique_dict
from gateway.http_utils import (
    APIError,
    register_gateway_module,
    MAX_BODY,
    MAX_FILE,
    REQUEST,
    STATES,
    checked_id,
    decode_request_json,
    discard_owned_artifact,
    publish_verified_artifact,
    validate_png,
)
from gateway.rio_gateway import (
    Gateway,
    Handler,
    RiOSServer,
    RiOSTLSServer,
    provider_from_environment,
)

register_gateway_module(__name__, "connect_v2")

DIRECT = {
    "电脑截图": ("windows.screenshot", {}),
    "截取电脑屏幕": ("windows.screenshot", {}),
    "手机截图": ("android.screenshot", {}),
    "截取手机屏幕": ("android.screenshot", {}),
    "检查手机连接": ("android.status", {}),
    "手机连接状态": ("android.status", {}),
    "查看工作区": ("workspace.list", {"path": "."}),
    "列出工作区文件": ("workspace.list", {"path": "."}),
    "computer screenshot": ("windows.screenshot", {}),
    "phone screenshot": ("android.screenshot", {}),
    "android status": ("android.status", {}),
    "list workspace": ("workspace.list", {"path": "."}),
    "手机相机截图": ("android.camera_screenshot", {}),
    "查看手机相机": ("android.camera_screenshot", {}),
}

CONNECT_KINDS = {
    "workspace.list",
    "workspace.read",
    "workspace.export",
    "workspace.write",
    "terminal.run",
    "windows.screenshot",
    "windows.click",
    "android.status",
    "android.screenshot",
    "android.tap",
    "android.swipe",
    "android.camera_screenshot",
    "android.camera_shutter",
}

SCREENSHOT_KINDS = {
    "windows.screenshot",
    "android.screenshot",
    "android.camera_screenshot",
}

SIMPLE_NOARG_KINDS = SCREENSHOT_KINDS | {"android.status"}
CAMERA_KINDS = {"android.camera_screenshot", "android.camera_shutter"}

FILE_SUFFIXES = {
    ".pdf", ".docx", ".pptx", ".xlsx", ".txt", ".md", ".csv", ".tsv", ".json",
    ".png", ".jpg", ".jpeg", ".webp", ".svg", ".py", ".c", ".cpp", ".h", ".hpp",
    ".js", ".ts", ".html", ".css", ".kicad_sch", ".kicad_pcb", ".dxf", ".step",
    ".stp", ".log",
}

HEX64 = re.compile(r"[a-f0-9]{64}\Z")
FRAME_ID_RE = re.compile(r"[a-f0-9]{12}\Z")
PERSONAL_SCOPE_RE = re.compile(r"personal-[a-f0-9]{48}\Z")
FILENAME_RE = re.compile(r"[A-Za-z0-9][A-Za-z0-9_.-]{0,39}\Z")
PRIVATE_IPV4_NETWORKS = (
    ipaddress.IPv4Network("10.0.0.0/8"),
    ipaddress.IPv4Network("172.16.0.0/12"),
    ipaddress.IPv4Network("192.168.0.0/16"),
)
COMPANION_JOB_TIMEOUT_SECONDS = 260
COMPANION_POLL_INTERVAL_SECONDS = 0.25


def canon(obj):
    return json.dumps(obj, ensure_ascii=False, separators=(",", ":"), sort_keys=True, allow_nan=False)


def problem(condition, code="bad_connect_parameters", status=400):
    if not condition:
        raise APIError(status, code)


def plain(s, n):
    try:
        return (
            isinstance(s, str)
            and 0 < len(s.encode("utf-8")) <= n
            and not any(
                ord(c) < 32 or 0x202A <= ord(c) <= 0x202E or 0x2066 <= ord(c) <= 0x2069
                for c in s
            )
        )
    except UnicodeError:
        return False


def integer(n, lo, hi):
    return type(n) is int and lo <= n <= hi


def path_check(value):
    # The actual companion independently validates paths, file status and owner scope.
    problem(
        plain(value, 100)
        and not value.startswith(("/", "\\"))
        and ":" not in value
        and not any(c in value for c in '<>|?*"')
    )
    parts = value.replace("\\", "/").split("/")
    problem(
        not any(
            p == ".."
            or (p != "." and p.startswith("."))
            or (p.endswith((" ", ".")) and p != ".")
            for p in parts
        )
    )
    return value


def _require_keys(params, *names):
    problem(set(params) == set(names))


def _reject_nonfinite(_value):
    raise ValueError("nonfinite JSON number")


def _validate_workspace_action(kind, params):
    if kind in ("workspace.list", "workspace.read", "workspace.export"):
        _require_keys(params, "path")
        target = path_check(params["path"])
        if kind == "workspace.export":
            problem(Path(target).suffix.lower() in FILE_SUFFIXES, "export_type_blocked")
        return f"{kind.split('.')[1]} {target}"
    _require_keys(params, "path", "text", "expected_sha256")
    path_check(params["path"])
    expected_sha = params["expected_sha256"]
    problem(
        plain(params["text"], 100)
        and (expected_sha is None or (isinstance(expected_sha, str) and HEX64.fullmatch(expected_sha)))
    )
    # A small write is fully displayed rather than hiding text or expected hash.
    # Larger edits stay in the local companion UI, with full review before approval.
    return "write " + canon(params)


def _validate_terminal_action(params):
    _require_keys(params, "argv", "cwd", "timeout")
    path_check(params["cwd"])
    argv = params["argv"]
    problem(
        isinstance(argv, list)
        and 1 <= len(argv) <= 12
        and all(plain(arg, 96) for arg in argv)
        and integer(params["timeout"], 1, 120)
    )
    # Never interpret a command string or choose an executable. Every argv,
    # working directory and timeout must be visible in the bounded scope.
    return f"cwd={params['cwd']} {params['timeout']}s {canon(argv)}"


def _validate_pointer_action(kind, params):
    is_swipe = kind == "android.swipe"
    extra_keys = ("x2", "y2", "duration_ms") if is_swipe else ()
    _require_keys(params, "screenshot_id", "x", "y", *extra_keys)
    problem(isinstance(params["screenshot_id"], str) and bool(FRAME_ID_RE.fullmatch(params["screenshot_id"])))
    coord_keys = ("x", "y", "x2", "y2") if is_swipe else ("x", "y")
    problem(all(integer(params[k], 0, 8191) for k in coord_keys))
    if is_swipe:
        problem(integer(params["duration_ms"], 100, 2000))
        action_desc = f"swipe {params['x']},{params['y']}->{params['x2']},{params['y2']} {params['duration_ms']}ms"
    else:
        action_desc = f"{kind.split('.')[1]} {params['x']},{params['y']}"
    return f"{action_desc} frame {params['screenshot_id']}"


def validate_direct(kind, p, workspace, camera_package=None):
    problem(isinstance(kind, str) and kind in CONNECT_KINDS and isinstance(p, dict), "bad_connect_kind")
    if kind.startswith("workspace."):
        scope = _validate_workspace_action(kind, p)
    elif kind == "terminal.run":
        scope = _validate_terminal_action(p)
    elif kind in SIMPLE_NOARG_KINDS:
        _require_keys(p)
        scope = kind.replace(".", " ") + "; local approval"
    else:
        scope = _validate_pointer_action(kind, p)

    # Workspace name identifies the paired local owner scope. Fail closed rather
    # than rendering an action whose arguments are truncated on a native watch.
    if kind in CAMERA_KINDS:
        problem(isinstance(camera_package, str) and plain(camera_package, 128), "camera_not_configured", 503)
        scope = f"{scope} @{camera_package}"
    if kind.startswith("workspace.") or kind == "terminal.run":
        problem(plain(workspace, 60), "bad_workspace_name")
        scope = f"@{workspace} {scope}"
    problem(plain(scope, 95), "connect_proposal_display_limit", 409)
    return scope


class ConnectPlanner(Planner):
    _connect_revoked = False

    def _verify_companion_for_request(self, kind, params):
        problem(
            isinstance(self.companion, ConnectClient)
            and not self.companion._disconnected
            and not self._connect_revoked,
            "connect_offline",
            503,
        )
        try:
            self.companion.status_info()
        except CompanionClientError:
            raise APIError(503, "connect_offline") from None
        scope = validate_direct(kind, params, self.companion.workspace(), self.companion.camera_package())
        problem(kind in self.companion.capabilities(), "connect_capability_unavailable", 503)
        return scope

    def _admit_connect_proposal_locked(self, rid, signature, kind, params, scope):
        problem(not self.requests.cancelled(rid), "plan_cancelled", 409)
        problem(not self._connect_revoked and not self.companion._disconnected, "connect_offline", 503)
        if self.busy or any(self._current(pid)["state"] == "pending" for pid in self.proposals):
            raise APIError(409, "approval_pending")
        self._make_proposal_room()
        pid = self.next_id
        checked_id(pid)
        self.next_id += 1
        ttl = int(self.wall() + self.ttl)
        fields = {
            "id": pid,
            "session_epoch": self.gateway.epoch,
            "target": "companion",
            "action": kind,
            "scope": scope,
            "params": params,
            "expires_at": ttl,
        }
        digest = hashlib.sha256(
            json.dumps(fields, sort_keys=True, separators=(",", ":"), ensure_ascii=True).encode()
        ).hexdigest()
        params_json = json.dumps(params, sort_keys=True, separators=(",", ":"), ensure_ascii=True)
        self.proposals[pid] = Proposal(
            pid, self.gateway.epoch, "companion", kind, scope, params_json, ttl, self.clock() + self.ttl, digest
        )
        self.states[pid] = "pending"
        self.plan_ids[pid] = rid
        reply = {
            "ok": True,
            "text": "Review this action, then approve separately on the paired device.",
            "proposal": self._current(pid),
        }
        self.requests[rid] = (signature, copy.deepcopy(reply))
        return reply

    def request_connect(self, data):
        problem(
            isinstance(data, dict) and set(data) == {"request_id", "session_epoch", "kind", "params"},
            "bad_fields",
        )
        self._epoch(data["session_epoch"])
        kind, params, rid = data["kind"], data["params"], data["request_id"]
        problem(not isinstance(rid, str) or not PERSONAL_SCOPE_RE.fullmatch(rid), "reserved_personal_scope")
        signature = canon(["connect", data])
        with self.lock:
            # Delivery retries and request conflicts are local operations, not
            # dependent on a second successful round trip to the companion.
            replay = self._request(rid, signature)
            if replay is not None:
                replay["proposal"] = self._current(replay["proposal"]["id"])
                return replay
        try:
            scope = self._verify_companion_for_request(kind, params)
            with self.lock:
                reply = self._admit_connect_proposal_locked(rid, signature, kind, params, scope)
        except APIError:
            with self.lock:
                # Cancellation wins over a concurrent offline/validation error.
                if self.requests.cancelled(rid):
                    raise APIError(409, "plan_cancelled") from None
                self.requests.pop(rid, None)
            raise
        self._notify()
        return reply

    @staticmethod
    def _direct_kind_params(message):
        msg = message.strip()
        kind_params = DIRECT.get(msg.lower().rstrip("。.!！"))
        if msg.startswith("connect "):
            try:
                obj = json.loads(msg[8:], object_pairs_hook=unique_dict, parse_constant=_reject_nonfinite)
                if not isinstance(obj, dict) or set(obj) != {"kind", "params"}:
                    raise ValueError
                kind_params = (obj["kind"], obj["params"])
            except (ValueError, TypeError):
                raise APIError(400, "bad_connect_command") from None
        return kind_params

    def requires_provider(self, message):
        return self._direct_kind_params(message) is None and super().requires_provider(message)

    def plan(self, data):
        # Voice transport already sends the recognized user turn to /v1/plan.
        # Exact phrases do not need a model and never fabricate a target.
        if isinstance(data, dict) and isinstance(data.get("message"), str):
            kind_params = self._direct_kind_params(data["message"])
            if kind_params:
                problem(set(data) <= {"message", "request_id", "session_epoch", "conversation_id"}, "bad_fields")
                cid = data.get("conversation_id", "default")
                problem(isinstance(cid, str) and bool(REQUEST.fullmatch(cid)), "bad_message")
                problem(not PERSONAL_SCOPE_RE.fullmatch(cid), "reserved_personal_scope")
                return self.request_connect(
                    {
                        "request_id": data.get("request_id"),
                        "session_epoch": data.get("session_epoch"),
                        "kind": kind_params[0],
                        "params": kind_params[1],
                    }
                )
        return super().plan(data)

    def cancel_pending_connect(self):
        changed = False
        cancel_ids = []
        with self.lock:
            # Close the local admission gate before revocation goes over the wire.
            self._connect_revoked = True
            for pid, proposal in self.proposals.items():
                if (proposal.action in CONNECT_KINDS or proposal.action == "build.project") and self.states[pid] == "pending":
                    self.states[pid] = "cancelled"
                    changed = True
                    source = self.plan_ids.get(pid)
                    if source:
                        self.requests.cancel(source)
                        self._retire_plan_notice_locked(source)
                        cancel_ids.append(source)
        if changed:
            self._notify()
        cancel_provider = getattr(self.provider, "cancel_request", None)
        if callable(cancel_provider):
            for source in cancel_ids:
                cancel_provider(source)


def file_name(name, fallback):
    if isinstance(name, str) and FILENAME_RE.fullmatch(name):
        return name
    if isinstance(name, str) and Path(name).suffix.lower() in FILE_SUFFIXES:
        return "export" + Path(name).suffix.lower()
    return fallback


def actual_screen(raw, meta):
    """Verify source PNG first; normalize an oversized capture for native preview.

    Never substitute a synthetic picture. Source dimensions and hash remain metadata.
    """
    from PIL import Image

    with Image.open(io.BytesIO(raw)) as source:
        if (
            source.format != "PNG"
            or getattr(source, "n_frames", 1) != 1
            or not 1 <= source.width <= 8192
            or not 1 <= source.height <= 8192
            or source.width * source.height > 24_000_000
        ):
            raise ValueError("invalid screenshot dimensions")
        if (source.width, source.height) != (meta.get("width"), meta.get("height")):
            raise ValueError("screenshot metadata mismatch")
        if source.width <= 2048 and source.height <= 2048 and source.width * source.height <= 4_000_000:
            validate_png(raw)
            return raw, False
        image = source.convert("RGB")
        image.thumbnail((1950, 1950), Image.Resampling.LANCZOS)
        out = io.BytesIO()
        image.save(out, format="PNG")
        normalized = out.getvalue()
        validate_png(normalized)
        return normalized, True


def _terminal_subtitle(payload):
    result = payload.get("result")
    code = result.get("exit_code") if isinstance(result, dict) else None
    if payload["status"] == "cancelled":
        return "Cancelled; output ready"
    if type(code) is int:
        return f"Exit {code}; output ready"
    return "Command failed; output ready" if payload["status"] == "failed" else "Verified Connect result"


def _running_subtitle(payload):
    output_bytes = payload.get("output_bytes")
    age_ms = payload.get("last_output_age_ms")
    if type(output_bytes) is not int or not 0 <= output_bytes <= 2 * 1024 * 1024:
        return "Connect executing"
    if age_ms is None:
        return "Running; no output yet"
    if type(age_ms) is not int or not 0 <= age_ms <= 86400000:
        return "Connect executing"
    # Only bounded metadata on the watch. Never stream raw command text into task cards.
    amount = f"{output_bytes} B" if output_bytes < 1024 else f"{output_bytes // 1024} KiB"
    capped = " (capped)" if payload.get("truncated") is True else ""
    return f"Output {amount}; {age_ms // 1000}s ago{capped}"


def _build_connect_attachment(client, ref, payload):
    kind = payload["kind"]
    result = payload.get("result")
    if kind in SCREENSHOT_KINDS:
        raw_png, meta = client.artifact(ref)
        raw, scaled = actual_screen(raw_png, meta)
        extra = {
            "source_sha256": meta["sha256"],
            "source_width": meta["width"],
            "source_height": meta["height"],
            "frame_id": ref.id,
            "scaled": scaled,
        }
        return raw, f"screen-{ref.id}.png", "image/png", True, extra
    if kind == "workspace.export":
        raw, meta = client.artifact(ref)
        name = file_name(meta.get("name"), "export.bin")
        mime = "application/octet-stream"
        is_image = False
        if name.lower().endswith(".png"):
            try:
                validate_png(raw)
                is_image = True
                mime = "image/png"
            except APIError:
                pass  # Preserve exact selected bytes; don't advertise a bad preview.
        return raw, name, mime, is_image, {"source_sha256": meta["sha256"]}
    if kind == "workspace.read":
        if not isinstance(result, dict) or not isinstance(result.get("text"), str):
            raise ValueError("invalid read payload")
        raw = result["text"].encode("utf-8")
        expected_sha = result.get("sha256", "")
        if len(raw) != result.get("bytes") or not hmac.compare_digest(hashlib.sha256(raw).hexdigest(), expected_sha):
            raise ValueError("read payload failed integrity check")
        name = file_name(Path(payload["params"]["path"]).name, "result.txt")
        return raw, name, "text/plain", False, {}
    if kind == "terminal.run":
        # Nonzero/timeout also delivers actual output, not a fabricated 'done'.
        if not isinstance(payload.get("stdout"), str) or not isinstance(payload.get("stderr"), str):
            raise ValueError("bad terminal output")
        data = {
            "state": payload["status"],
            "result": result,
            "stdout": payload["stdout"],
            "stderr": payload["stderr"],
            "truncated": payload.get("truncated"),
            "error": payload.get("error"),
        }
        raw = json.dumps(data, ensure_ascii=False, indent=2).encode("utf-8")
        return raw, "terminal-result.json", "application/json", False, {}
    raw = json.dumps(result, ensure_ascii=False, indent=2).encode("utf-8")
    return raw, "connect-result.json", "application/json", False, {}


class _ConnectJobRunner:
    """Poll, execute, and finalize a single paired Connect job for a task."""

    def __init__(self, gateway, task_id, ref, client, taskdir):
        self.gateway = gateway
        self.task_id = task_id
        self.ref = ref
        self.client = client
        self.taskdir = taskdir
        self.execution_sent = False
        self.execution_observed = False
        self.verified_terminal = None
        self.stop_sent = False
        self.deadline = time.monotonic() + COMPANION_JOB_TIMEOUT_SECONDS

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
            self.gateway.cv.wait(timeout=COMPANION_POLL_INTERVAL_SECONDS)
        return False

    def run(self):
        try:
            while time.monotonic() < self.deadline:
                if self._poll_once():
                    return
            self._report_interrupted(timeout=True)
        except (CompanionClientError, APIError, OSError, ValueError, KeyError, TypeError, ImportError):
            self._report_interrupted()


class ConnectGateway(Gateway):
    def __init__(self, workspace, token, client, provider=None, step_delay=0.12, planner_provider=None):
        if not isinstance(client, ConnectClient):
            raise ValueError("Explicit paired ConnectClient required")
        self.connect_client = client
        super().__init__(workspace, token, provider, step_delay, planner_provider, companion=client)
        self.planner = ConnectPlanner(self, provider=planner_provider, companion=client)

    def disconnect_connect(self):
        # Fence active workers and late registrations before the revocation
        # round trip. Never hold a local state lock across the network call.
        with self.cv:
            self.companion_revoked = True
            changed = False
            for tid, job in self.companion_jobs.items():
                task = self.tasks.get(tid)
                if task is not None and task["state"] in STATES and not job["stop"]:
                    job["stop"] = True
                    task["subtitle"] = "Stop requested; awaiting companion"
                    changed = True
            if changed:
                self.bump()
        self.planner.cancel_pending_connect()
        # Stop active jobs using the paired companion's session revoke. Keep
        # already delivered owner-authorized artifacts as normal local results.
        self.connect_client.disconnect()
        return {"ok": True, "connected": False}

    def _companion_worker(self, task_id, ref, client, taskdir):
        if not isinstance(ref, ConnectRef):
            return Gateway._companion_worker(self, task_id, ref, client, taskdir)
        _ConnectJobRunner(self, task_id, ref, client, taskdir).run()


def read_connect_body(handler):
    return decode_request_json(handler, MAX_BODY, "json_required")


def _dispatch_connect_route(handler, method):
    gateway = handler.server.gateway
    try:
        problem(gateway.auth(handler.headers.get("Authorization")), "unauthorized", 401)
        problem(handler.headers.get("Origin") is None, "cross_origin_blocked", 403)
        problem(handler.headers.get("X-RIO-Session") == str(gateway.epoch), "session_mismatch", 409)
        if handler.path == "/v1/connect/status" and method == "GET":
            try:
                handler.send_json(200, {"ok": True, **gateway.connect_client.status_info()})
            except CompanionClientError:
                handler.send_json(200, {"ok": True, "connected": False, "capabilities": []})
        elif handler.path == "/v1/connect/proposals" and method == "POST":
            handler.send_json(200, gateway.planner.request_connect(read_connect_body(handler)))
        elif handler.path == "/v1/connect/disconnect" and method == "POST":
            problem(read_connect_body(handler) == {}, "bad_fields")
            try:
                handler.send_json(200, gateway.disconnect_connect())
            except CompanionClientError:
                raise APIError(502, "connect_revocation_unconfirmed") from None
        else:
            raise APIError(404, "not_found")
    except APIError as err:
        handler.send_json(err.status, {"ok": False, "error": err.code})
    except (OSError, TimeoutError):
        handler.close_connection = True


class ConnectHandler(Handler):
    def route(self, method):
        if not self.path.startswith("/v1/connect/"):
            return super().route(method)
        _dispatch_connect_route(self, method)


def _close_connect_gateway(gateway):
    if gateway is None:
        return
    gateway.begin_shutdown()
    try:
        gateway.disconnect_connect()
    except CompanionClientError:
        pass


class _ConnectServerCloseMixin:
    def server_close(self):
        _close_connect_gateway(getattr(self, "gateway", None))
        super().server_close()


class ConnectServer(_ConnectServerCloseMixin, RiOSServer):
    pass


class ConnectTLSServer(_ConnectServerCloseMixin, RiOSTLSServer):
    pass


def _create_connect_server(port, token, tls_bind, tls_cert, tls_key):
    if not any((tls_bind, tls_cert, tls_key)):
        return ConnectServer(("127.0.0.1", port), ConnectHandler)
    if not all((tls_bind, tls_cert, tls_key)):
        raise ValueError("All gateway TLS parameters required")
    addr = ipaddress.IPv4Address(tls_bind)
    if not addr.is_loopback and not any(addr in net for net in PRIVATE_IPV4_NETWORKS):
        raise ValueError("Explicit private IPv4 gateway listener only")
    if len(token) < 32:
        raise ValueError("TLS gateway token needs at least 32 characters")
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.minimum_version = ssl.TLSVersion.TLSv1_2
    ctx.load_cert_chain(tls_cert, tls_key)
    return ConnectTLSServer((str(addr), port), ConnectHandler, ctx)


def serve_connect(
    workspace,
    token,
    client,
    port=8765,
    provider=None,
    planner_provider=None,
    step_delay=0.12,
    tls_bind=None,
    tls_cert=None,
    tls_key=None,
):
    server = _create_connect_server(port, token, tls_bind, tls_cert, tls_key)
    try:
        server.daemon_threads = True
        server.gateway = ConnectGateway(workspace, token, client, provider, step_delay, planner_provider)
        return server
    except BaseException:
        server.server_close()
        raise


def install(server, client, planner_provider=None):
    """Attach Connect to a fresh existing native gateway (before serve_forever).

    Preserves Gateway identity and prior watch-services/backend instance, allowing
    independent modules to layer the RequestHandlerClass afterwards. Refuses to
    silently replace a live planner or switch the identity of an approved device.
    """
    gateway = server.gateway
    if not isinstance(client, ConnectClient) or getattr(gateway, "connect_client", None) is not None:
        raise ValueError("Fresh gateway and explicit paired ConnectClient required")
    with gateway.cv:
        if gateway.tasks or gateway.requests or gateway.planner.proposals or gateway.planner.requests or gateway.planner.busy:
            raise ValueError("Install Connect before serving any requests")
        old_provider = gateway.planner.provider if planner_provider is None else planner_provider
        if gateway.planner.companion is not None:
            raise ValueError("Existing legacy companion paired; do not replace")
        gateway.connect_client = client
        gateway.planner = ConnectPlanner(gateway, provider=old_provider, companion=client)
        gateway.disconnect_connect = types.MethodType(ConnectGateway.disconnect_connect, gateway)
        gateway._companion_worker = types.MethodType(ConnectGateway._companion_worker, gateway)

    previous = server.RequestHandlerClass

    class InstalledHandler(previous):
        def route(self, method):
            if self.path.startswith("/v1/connect/"):
                # ConnectHandler's implementation dispatches only matching paths;
                # all other existing and future module routes retain the previous handler.
                return ConnectHandler.route(self, method)
            return super().route(method)

    server.RequestHandlerClass = InstalledHandler
    old_close = server.server_close

    def close():
        _close_connect_gateway(gateway)
        old_close()

    server.server_close = close
    return server


def main():
    parser = argparse.ArgumentParser(description="RiOS native gateway with separately approved local Connect")
    parser.add_argument("--workspace", required=True)
    parser.add_argument("--port", type=int, default=8765)
    parser.add_argument("--connect-url", required=True, help="explicit loopback or private LAN HTTPS endpoint")
    parser.add_argument("--connect-ca")
    parser.add_argument("--tls-bind")
    parser.add_argument("--tls-cert")
    parser.add_argument("--tls-key")
    args = parser.parse_args()
    if not sys.stdin.isatty():
        parser.error("Pairing requires a visible interactive owner console")
    code = getpass.getpass("One-time code from the Connect console: ")
    token = os.getenv("RIO_GATEWAY_TOKEN") or getpass.getpass("RiOS gateway bearer token: ")
    client = ConnectClient.pair(args.connect_url, code, "RiOS native gateway", args.connect_ca)
    del code
    try:
        with serve_connect(
            args.workspace,
            token,
            client,
            args.port,
            provider_from_environment(),
            tls_bind=args.tls_bind,
            tls_cert=args.tls_cert,
            tls_key=args.tls_key,
        ) as srv:
            host, port = srv.server_address
            scheme = "https" if args.tls_bind else "http"
            print(f"RiOS gateway online: {scheme}://{host}:{port}", flush=True)
            print("Companion requires separate local approval. Ctrl+C disconnects this paired session.", flush=True)
            try:
                srv.serve_forever()
            except KeyboardInterrupt:
                pass
    finally:
        try:
            client.disconnect()
        except CompanionClientError:
            pass


if __name__ == "__main__":
    main()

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
import ipaddress
import json
import os
import ssl
import sys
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

# Re-export the existing Connect validation/attachment surface from its owner.
from gateway.connect_contract import (
    DIRECT, CONNECT_KINDS, SCREENSHOT_KINDS, SIMPLE_NOARG_KINDS, CAMERA_KINDS,
    FILE_SUFFIXES, HEX64, FRAME_ID_RE, PERSONAL_SCOPE_RE, FILENAME_RE,
    canon, problem, plain, integer, path_check, _require_keys, _reject_nonfinite,
    _validate_workspace_action, _validate_terminal_action, _validate_pointer_action,
    validate_direct,
)
from gateway.connect_artifacts import (
    file_name, actual_screen, _terminal_subtitle, _running_subtitle, _build_connect_attachment,
)
from gateway.connect_jobs import (
    _ConnectJobRunner, COMPANION_JOB_TIMEOUT_SECONDS, COMPANION_POLL_INTERVAL_SECONDS,
)

PRIVATE_IPV4_NETWORKS = (
    ipaddress.IPv4Network("10.0.0.0/8"),
    ipaddress.IPv4Network("172.16.0.0/12"),
    ipaddress.IPv4Network("192.168.0.0/16"),
)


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
        _ConnectJobRunner(
            self, task_id, ref, client, taskdir,
            timeout=COMPANION_JOB_TIMEOUT_SECONDS,
            poll_interval=COMPANION_POLL_INTERVAL_SECONDS,
        ).run()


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

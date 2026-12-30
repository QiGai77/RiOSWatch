#!/usr/bin/env python3
"""HTTP/TLS server, request handler, and domain route dispatchers for RiOS gateway."""
import hashlib
import ipaddress
import json
import re
import sqlite3
import ssl
import sys
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

_SOFTWARE_DIR = str(Path(__file__).resolve().parents[1])
if _SOFTWARE_DIR not in sys.path:
    sys.path.insert(0, _SOFTWARE_DIR)

from services import ServiceError
from gateway.http_utils import (
    APIError,
    MAX_ASR,
    checked_id,
    decode_request_json,
    preview_rgb565,
    read_request_payload,
    register_gateway_module,
    wav_duration,
)

register_gateway_module(__name__, "http_server")


def _import_gateway_cls():
    from gateway.rio_gateway import Gateway

    return Gateway


def _require_session(handler, gateway, *, strict_all=False):
    if strict_all:
        if handler.headers.get_all("X-RIO-Session") != [str(gateway.epoch)]:
            raise APIError(409, "session_mismatch")
    elif handler.headers.get("X-RIO-Session") != str(gateway.epoch):
        raise APIError(409, "session_mismatch")


def _reject_browser_origin(handler, *, present_only=False):
    origin = handler.headers.get("Origin")
    if (origin is not None) if present_only else bool(origin):
        raise APIError(403, "browser_origin_not_allowed")


def _handle_agent_notify(handler, gateway, source):
    if __package__:
        from .agent_notices import authorized
    else:
        from agent_notices import authorized
    _reject_browser_origin(handler, present_only=True)
    if not authorized(gateway.agent_notice_tokens, source, handler.headers.get("Authorization")):
        raise APIError(401, "unauthorized")
    try:
        result = gateway.personal.reminders.record_external(source, handler.data())
    except sqlite3.Error:
        raise APIError(503, "personal_storage_unavailable") from None
    handler.send_json(200, result)


def _collect_connector_status(gateway, has_origin):
    # Native connector discovery is a local projection only. Never
    # contact a provider or expose scopes, account IDs or credentials.
    providers = ("github", "gmail", "calendar", "drive")
    valid_states = {"not_configured", "unverified", "verified", "reauthorize_required"}
    connector_status = {name: "unavailable" for name in providers}
    registry = getattr(gateway, "connector_registry", None)
    if registry is not None and not has_origin:
        try:
            status = registry.status()
            for name in providers:
                value = status[name]["connection_state"]
                if value in valid_states:
                    connector_status[name] = value
        except (KeyError, TypeError, AttributeError, ValueError):
            connector_status = {name: "unavailable" for name in providers}
    connector_status["mcp"] = "unavailable"
    if not has_origin:
        try:
            from gateway.mcp_stdio import watch_state

            connector_status["mcp"] = watch_state(gateway)
        except ImportError:
            pass
    return connector_status


def _collect_agent_ui_overview(gateway):
    overview = gateway.planner.watch_ui_summary()
    try:
        overview["memory"] = gateway.personal.memory.watch_summary()
    except (OSError, sqlite3.Error, ValueError):
        overview["memory"] = {"available": False}
    try:
        overview["schedules"] = gateway.personal.automations.watch_details()
    except (OSError, sqlite3.Error, ValueError):
        overview["schedules"] = []
    try:
        overview["quiet"] = gateway.personal.reminders.quiet()
    except (sqlite3.Error, OSError, ValueError):
        pass
    return overview


def _enrich_watch_snapshot(handler, gateway, response):
    has_origin = bool(handler.headers.get("Origin"))
    response["connectors"] = _collect_connector_status(gateway, has_origin)
    if not has_origin:
        from gateway.owner_skills import watch_status

        response["skills"] = watch_status(gateway)
        response["automations"] = gateway.personal.automations.watch_summary()
        response["agent_ui"] = _collect_agent_ui_overview(gateway)
        try:
            response["offline_cues"] = gateway.personal.reminders.offline_plan()
        except (sqlite3.Error, OSError, ValueError):
            response["offline_cues"] = {"status": "unavailable"}
    else:
        response["skills"] = {"state": "unavailable", "aliases": [], "truncated": False}
        response["automations"] = {"status": "unavailable"}
        response["offline_cues"] = {"status": "unavailable"}


def _handle_watch_route(handler, gateway, method, path):
    if path == "/v1/watch/action" and method == "POST":
        _require_session(handler, gateway)
        _reject_browser_origin(handler, present_only=True)
        from gateway.watch_profile import configure_action

        try:
            result = configure_action(gateway.planner, handler.data())
        except Exception:
            raise APIError(400, "watch_action_rejected") from None
        handler.send_json(200, result)
        return True
    if path == "/v1/watch/profile" and method == "POST":
        _require_session(handler, gateway, strict_all=True)
        _reject_browser_origin(handler, present_only=True)
        if __package__:
            from .watch_profile import configure
        else:
            from watch_profile import configure
        data = handler.data()
        try:
            configured = configure(gateway.planner, data)
        except APIError:
            raise
        except Exception:
            raise APIError(400, "profile_rejected") from None
        handler.send_json(200, configured)
        return True
    if path.startswith("/v1/watch/") and path not in ("/v1/watch/profile", "/v1/watch/action"):
        _require_session(handler, gateway)
        if method == "GET" and path in ("/v1/watch/snapshot", "/v1/watch/notifications"):
            with gateway.cv:
                gateway._record_terminal_alerts()
        try:
            response = gateway.watch.handle(method, path, handler.data() if method == "POST" else None, authenticated=True)
        except ServiceError as exc:
            raise APIError(exc.status, exc.code) from None
        if method == "GET" and path == "/v1/watch/snapshot":
            _enrich_watch_snapshot(handler, gateway, response)
        handler.send_json(200, response)
        return True
    return False


def _handle_voice_route(handler, gateway, method, path):
    if method != "POST":
        return False
    if path == "/v1/asr":
        raw = handler.wav_data()
        result = gateway.voice("asr", handler.headers.get("X-Request-ID"), handler.headers.get("X-RIO-Session"), raw)
        handler.send_json(200, result)
        return True
    if path == "/v1/tts":
        data = handler.data()
        if set(data) != {"request_id", "session_epoch", "text", "voice_id", "format"}:
            raise APIError(400, "bad_fields")
        text = data["text"]
        voice = data["voice_id"]
        fmt = data["format"]
        if (
            not isinstance(text, str)
            or not text.strip()
            or len(text) > 512
            or voice not in ("stella", "tide")
            or fmt not in ("wav", "pcm")
            or type(data["session_epoch"]) is not int
        ):
            raise APIError(400, "bad_voice")
        try:
            encoded_text = text.encode("utf-8")
        except UnicodeEncodeError:
            raise APIError(400, "bad_voice") from None
        raw = gateway.voice(
            "tts", data["request_id"], data["session_epoch"], encoded_text, {"voice_id": voice, "format": fmt}
        )
        handler.send_payload(
            200,
            raw,
            "audio/wav" if fmt == "wav" else "application/octet-stream",
            {
                "X-Sample-Rate": "24000",
                "X-Channels": "1",
                "X-Bits-Per-Sample": "16",
                "X-SHA256": hashlib.sha256(raw).hexdigest(),
            },
        )
        return True
    return False


def _handle_planner_route(handler, gateway, method, path):
    if method == "POST" and path == "/v1/plan":
        handler.send_json(200, gateway.planner.plan(handler.data()))
        return True
    if method == "POST" and path == "/v1/plan/async":
        res = gateway.planner.plan_async(handler.data())
        handler.send_json(202 if res.get("status") == "accepted" else 200, res)
        return True
    if method == "GET" and (run := re.fullmatch(r"/v1/plan/async/([A-Za-z0-9_.-]{1,80})", path)):
        _require_session(handler, gateway)
        handler.send_json(200, gateway.planner.plan_async_status(run[1], gateway.epoch))
        return True
    if method == "GET" and path == "/v1/policy/trust":
        _require_session(handler, gateway)
        handler.send_json(200, gateway.planner.trust_policy())
        return True
    if method == "POST" and path == "/v1/policy/trust":
        _require_session(handler, gateway)
        handler.send_json(200, gateway.planner.set_trust_policy(handler.data()))
        return True
    if method == "POST" and path == "/v1/plan/cancel":
        _require_session(handler, gateway)
        handler.send_json(200, gateway.planner.cancel(handler.data()))
        return True
    if method == "GET" and (run := re.fullmatch(r"/v1/plan/runs/([A-Za-z0-9_.-]{1,80})", path)):
        _require_session(handler, gateway)
        handler.send_json(200, gateway.planner.pi_run_status(run[1], gateway.epoch))
        return True
    if method == "GET" and (proposal := re.fullmatch(r"/v1/proposals/([0-9]{1,10})", path)):
        _require_session(handler, gateway)
        handler.send_json(200, gateway.planner.get(checked_id(int(proposal[1])), gateway.epoch))
        return True
    if method == "POST" and (proposal := re.fullmatch(r"/v1/proposals/([0-9]{1,10})/decision", path)):
        handler.send_json(200, gateway.planner.decide(checked_id(int(proposal[1])), handler.data()))
        return True
    return False


def _handle_task_route(handler, gateway, method, path):
    if method == "POST" and path == "/v1/tasks":
        # Like other epoch-scoped mutations, reject old (or absent)
        # sessions before creating a task under a reused numeric ID.
        _require_session(handler, gateway, strict_all=True)
        handler.send_json(201, gateway.submit(handler.data()))
        return True
    if method == "POST" and path == "/v1/actions":
        handler.send_json(200, gateway.action(handler.data()))
        return True
    if method == "GET" and (m := re.fullmatch(r"/v1/tasks/([0-9]{1,10})/attachments/([0-9]{1,10})(/preview)?", path)):
        _require_session(handler, gateway)
        a, raw = gateway.attachment(checked_id(int(m[1])), checked_id(int(m[2])))
        if m[3]:
            if not a["is_image"]:
                raise APIError(400, "not_image")
            raw = preview_rgb565(raw)
            handler.send_payload(
                200,
                raw,
                "application/octet-stream",
                {"X-SHA256": hashlib.sha256(raw).hexdigest(), "X-Width": "160", "X-Height": "160"},
            )
        else:
            handler.send_payload(200, raw, "application/octet-stream", {"X-SHA256": a["sha256"]})
        return True
    return False


class Handler(BaseHTTPRequestHandler):
    server_version = "RiOSGateway/0.3.0"
    sys_version = ""

    def setup(self):
        super().setup()
        self.connection.settimeout(30)

    def log_message(self, *args):
        pass

    def send_json(self, status, value):
        self.send_payload(
            status,
            json.dumps(value, ensure_ascii=False, separators=(",", ":")).encode(),
            "application/json",
        )

    def send_payload(self, status, body, ctype, headers=None):
        self.send_response(status)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("X-Content-Type-Options", "nosniff")
        for k, v in (headers or {}).items():
            self.send_header(k, v)
        self.end_headers()
        self.wfile.write(body)

    def data(self):
        return decode_request_json(self)

    def wav_data(self):
        raw = read_request_payload(self, "audio/wav", 44, MAX_ASR, "wav_required")
        wav_duration(raw)
        return raw

    def route(self, method):
        gateway = self.server.gateway
        try:
            if method == "POST" and (notice := re.fullmatch(r"/v1/agent-notify/([a-z-]{1,24})", self.path)):
                _handle_agent_notify(self, gateway, notice[1])
                return
            if not gateway.auth(self.headers.get("Authorization")):
                raise APIError(401, "unauthorized")
            path = self.path
            if method == "GET" and path == "/v1/snapshot":
                self.send_json(200, gateway.snapshot())
            elif path == "/v1/tasks/history":
                _require_session(self, gateway)
                _reject_browser_origin(self)
                if method != "GET":
                    raise APIError(405, "method_not_allowed")
                self.send_json(200, gateway.task_history())
            elif path == "/v1/skills/status":
                _require_session(self, gateway)
                _reject_browser_origin(self)
                if method != "GET":
                    raise APIError(405, "method_not_allowed")
                from gateway.owner_skills import status

                self.send_json(200, {"ok": True, **status()})
            elif path.startswith("/v1/personal/"):
                _require_session(self, gateway)
                _reject_browser_origin(self)
                try:
                    result = gateway.personal.handle(method, path, self.data() if method == "POST" else None)
                except sqlite3.Error:
                    raise APIError(503, "personal_storage_unavailable") from None
                self.send_json(200, result)
            elif method == "POST" and path == "/v1/chat":
                _require_session(self, gateway)
                self.send_json(200, gateway.chat(self.data()))
            elif (
                _handle_watch_route(self, gateway, method, path)
                or _handle_task_route(self, gateway, method, path)
                or _handle_voice_route(self, gateway, method, path)
                or _handle_planner_route(self, gateway, method, path)
            ):
                return
            else:
                raise APIError(404, "not_found")
        except APIError as e:
            self.send_json(e.status, {"ok": False, "error": e.code})
        except (OSError, TimeoutError):
            self.close_connection = True

    def do_GET(self):
        self.route("GET")

    def do_POST(self):
        self.route("POST")


class RiOSServer(ThreadingHTTPServer):
    def server_close(self):
        if getattr(self, "gateway", None):
            self.gateway.begin_shutdown()
            personal = getattr(self.gateway, "personal", None)
            manager = getattr(personal, "automations", None)
            if manager is not None:
                manager.close()
            voice = getattr(self.gateway, "voice_provider", None)
            if callable(getattr(voice, "close", None)):
                voice.close()
            self.gateway.watch.close()
            planner = getattr(self.gateway, "planner", None)
            if planner:
                with planner.lock:
                    providers = [p.get("provider") for p in planner.profiles.values()]
                for provider in providers:
                    if callable(getattr(provider, "close", None)):
                        provider.close()
        super().server_close()


def _attach_gateway(server, workspace, token, provider, step_delay, planner_provider, companion, gateway_cls):
    cls = gateway_cls or _import_gateway_cls()
    try:
        server.daemon_threads = True
        server.gateway = cls(workspace, token, provider, step_delay, planner_provider, companion)
        return server
    except BaseException:
        server.server_close()
        raise


def serve(workspace, token, port=8765, provider=None, step_delay=0.12, planner_provider=None, companion=None, gateway_cls=None):
    # Default listener is loopback-only and never opens a LAN port implicitly.
    server = RiOSServer(("127.0.0.1", port), Handler)
    return _attach_gateway(server, workspace, token, provider, step_delay, planner_provider, companion, gateway_cls)


class RiOSTLSServer(RiOSServer):
    def __init__(self, address, handler, context):
        self.context = context
        self.slots = threading.BoundedSemaphore(16)
        super().__init__(address, handler)

    def process_request(self, request, client_address):
        if not self.slots.acquire(blocking=False):
            self.shutdown_request(request)
            return
        try:
            super().process_request(request, client_address)
        except BaseException:
            self.slots.release()
            raise

    def process_request_thread(self, request, client_address):
        wrapped = None
        try:
            request.settimeout(5)
            wrapped = self.context.wrap_socket(request, server_side=True)
            super().process_request_thread(wrapped, client_address)
        except (OSError, ssl.SSLError):
            self.shutdown_request(wrapped or request)
        finally:
            self.slots.release()


def serve_tls(
    workspace,
    token,
    address,
    certfile,
    keyfile,
    port=8765,
    provider=None,
    step_delay=0.12,
    planner_provider=None,
    companion=None,
    gateway_cls=None,
):
    """Explicit owner-operated private LAN TLS listener. No public/any-address bind.
    Owner must provision a CA/SAN matching the selected host; clients must verify it."""
    try:
        addr = ipaddress.IPv4Address(address)
    except ValueError:
        raise ValueError("TLS bind requires explicit IPv4 address") from None
    allowed = addr.is_loopback or any(
        addr in ipaddress.IPv4Network(n) for n in ("10.0.0.0/8", "172.16.0.0/12", "192.168.0.0/16")
    )
    if not allowed:
        raise ValueError("TLS bind requires explicit private LAN or loopback address")
    if not certfile or not keyfile:
        raise ValueError("TLS certificate and private key are required")
    if len(token) < 32:
        raise ValueError("Private LAN TLS requires a strong (at least 32-character) paired token")
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.minimum_version = ssl.TLSVersion.TLSv1_2
    context.load_cert_chain(certfile, keyfile)
    server = RiOSTLSServer((str(addr), port), Handler, context)
    return _attach_gateway(server, workspace, token, provider, step_delay, planner_provider, companion, gateway_cls)

"""Authenticated phone HTTP route dispatch and ordinary watch-service adapter.

Routes check transport/session authority, read complete bounded payloads, then
call the single PhoneLink owner. Relay inference never holds the phone lock.
"""
from __future__ import annotations

import ipaddress
import re
import sqlite3
import ssl

from gateway.http_utils import APIError, decode_request_json, register_gateway_module
from gateway.phone_contract import CALL, PHONE_BODY_LIMIT, RELAY_ASYNC_RE, check, strict
from services.watch_services import ServiceError

register_gateway_module(__name__, "phone_http")

class PhoneWatch:
    def __init__(self, base, link, policy_store=None):
        self.base = base
        self.link = link
        self.policy_store = policy_store

    def policy(self):
        try:
            return self.policy_store.phone_settings() if self.policy_store is not None else None
        except (OSError, sqlite3.Error, ValueError, TypeError, APIError):
            # Fail closed for paired notifications, not the ordinary inbox.
            return {"mode": "off", "packages": [], "keywords": [], "allow_calls": False, "quiet_now": True, "status": "unavailable"}

    def notices(self, base):
        return self.link.notice_snapshot(base, self.policy())

    def __getattr__(self, key):
        return getattr(self.base, key)

    def snapshot(self):
        snap = self.base.snapshot()
        snap["notifications"] = self.notices(snap["notifications"])
        if self.link.media_selected():
            snap["music"] = self.link.music_snapshot()
        phone_status = self.link.status()
        call = phone_status["call"]
        snap["phone"] = {
            "connected": phone_status["connected"],
            "link_state": phone_status["link_state"],
            "lease_seconds": phone_status["lease_seconds"],
            "call": call,
            "pending": call["control"]
            and any(
                c["action"] in CALL and c["status"] in ("pending", "claimed") and c["target_id"] == call["id"]
                for c in phone_status["commands"]
            ),
        }
        return snap

    def handle(self, method, path, payload=None, *, authenticated=False):
        if not authenticated:
            raise ServiceError(401, "unauthorized")
        try:
            if method == "GET":
                if path == "/v1/watch/snapshot":
                    return self.snapshot()
                if path == "/v1/watch/notifications":
                    return self.notices(self.base.notifications.snapshot())
                if path == "/v1/watch/music" and self.link.media_selected():
                    return self.link.music_snapshot()
            if (
                method == "POST"
                and path == "/v1/watch/notifications/read"
                and isinstance(payload, dict)
                and isinstance(payload.get("id"), str)
                and payload["id"].startswith("ph-")
            ):
                strict(payload, ("id",))
                return self.link.mark_read(payload["id"], self.policy())
            if method == "POST" and path == "/v1/watch/music/control" and self.link.media_selected():
                return self.link.music_control(payload)
            return self.base.handle(method, path, payload, authenticated=authenticated)
        except APIError as err:
            raise ServiceError(err.status, err.code) from None

    def close(self):
        self.link.revoke()
        self.base.close()


def body(handler):
    return decode_request_json(handler, PHONE_BODY_LIMIT, "json_required")


def _require_phone_transport_and_auth(handler):
    peer = ipaddress.ip_address(handler.client_address[0])
    local = ipaddress.ip_address(handler.server.server_address[0])
    check(isinstance(handler.connection, ssl.SSLSocket) or (peer.is_loopback and local.is_loopback), "phone_tls_required", 403)
    check(handler.headers.get("Origin") is None, "cross_origin_blocked", 403)
    auth = handler.headers.get("Authorization", "")
    check(auth.startswith("Bearer ") and len(auth) <= 264 and auth.isascii(), "unauthorized", 401)
    return auth, auth[7:], handler.headers.get("X-RIO-Phone-Session")


def _require_relay_authorized(link, token, sid):
    with link.lock:
        session = link.auth(token, sid)
        check(session.get("watch_relay") is True, "phone_relay_not_authorized", 403)


def _route_phone_watch(handler, gateway, link, method, path, auth, *, read_body):
    check(gateway.auth(auth) and handler.headers.get("X-RIO-Session") == str(gateway.epoch), "unauthorized", 401)
    if method == "GET" and path == "/v1/phone/watch/devices":
        return 200, link.list_devices()
    if method == "POST" and path == "/v1/phone/watch/devices/confirm":
        return 200, link.confirm_device(read_body(handler))
    if method == "POST" and path == "/v1/phone/watch/devices/revoke":
        return 200, link.revoke_device(read_body(handler))
    if method == "GET" and path == "/v1/phone/watch/status":
        return 200, link.status()
    if method == "POST" and path == "/v1/phone/watch/request":
        return 200, {"ok": True, "command": link.queue(read_body(handler))}
    if method == "POST" and path == "/v1/phone/watch/revoke":
        strict(read_body(handler), ())
        link.revoke()
        return 200, {"ok": True}
    if method == "POST" and path == "/v1/phone/watch/pair-code":
        strict(read_body(handler), ())
        return 200, link.issue_pair_code()
    raise APIError(404, "not_found")


def _route_phone_relay(handler, gateway, link, method, path, token, sid, *, read_body):
    _require_relay_authorized(link, token, sid)
    check(gateway.auth(handler.headers.get("X-RIO-Watch-Auth", "")), "watch_auth_required", 401)
    if method == "GET" and path == "/v1/phone/relay/snapshot":
        return 200, gateway.snapshot()
    if method == "POST" and path in ("/v1/phone/relay/plan", "/v1/phone/relay/plan/async"):
        payload = read_body(handler)
        # On a weak link, reading a fragmented body may outlive revoke or
        # lease/heartbeat expiry. Check authority at admission of the complete
        # request, not just headers. Do not hold the phone lock during inference.
        _require_relay_authorized(link, token, sid)
        is_async = path.endswith("/async")
        response = gateway.planner.plan_async(payload) if is_async else gateway.planner.plan(payload)
        status = 202 if (is_async and response.get("status") == "accepted") else 200
        return status, response
    if method == "GET":
        match = RELAY_ASYNC_RE.fullmatch(path)
        if match:
            return 200, gateway.planner.plan_async_status(match[1], gateway.epoch)
    raise APIError(404, "not_found")


def _route_phone_device(handler, link, method, path, token, sid, *, read_body):
    if method == "POST" and path == "/v1/phone/devices/enroll":
        return 200, link.enroll_device(token, sid, read_body(handler))
    if method == "POST" and path == "/v1/phone/devices/challenge":
        return 200, link.device_challenge(token, read_body(handler))
    if method == "POST" and path in ("/v1/phone/devices/resume", "/v1/phone/devices/remove"):
        return 200, link.device_proof(token, read_body(handler), path.rsplit("/", 1)[1])
    if method == "POST" and path == "/v1/phone/pair":
        return 200, link.pair(token, read_body(handler))
    if method == "POST" and path == "/v1/phone/event":
        return 200, link.event(token, sid, read_body(handler))
    if method == "POST" and path == "/v1/phone/renew":
        strict(read_body(handler), ())
        return 200, link.renew(token, sid)
    if method == "GET" and path == "/v1/phone/commands":
        return 200, link.pending(token, sid)
    if method == "GET" and (match := re.fullmatch(r"/v1/phone/commands/([0-9a-f]{24})/status", path)):
        digests = handler.headers.get_all("X-RIO-Command-Digest", [])
        check(len(digests) == 1 and re.fullmatch(r"[0-9a-f]{64}", digests[0]), "bad_phone_fields")
        return 200, link.command_status(token, sid, match[1], digests[0])
    if method == "POST" and path == "/v1/phone/claim":
        return 200, link.claim(token, sid, read_body(handler))
    if method == "POST" and path == "/v1/phone/result":
        return 200, link.result(token, sid, read_body(handler))
    if method == "POST" and path == "/v1/phone/close":
        strict(read_body(handler), ())
        with link.lock:
            link.auth(token, sid)
            link.revoke()
        return 200, {"ok": True}
    raise APIError(404, "not_found")

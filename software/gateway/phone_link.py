"""Explicit, short-lived Android companion link. No device discovery or hidden sync."""
from __future__ import annotations

import argparse
import copy
import hashlib
import hmac
import os
import secrets
import ssl
import sys
import threading
import time
from pathlib import Path

if __package__ in (None, ""):
    sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from gateway.http_utils import APIError, decode_request_json, register_gateway_module
from gateway.rio_gateway import provider_from_environment, serve_tls
from services.watch_services import ServiceError

register_gateway_module(__name__, "phone_link")

# Keep the original public validation, protocol constants and watch adapter
# import surface, while delegating to the modules that own those contracts.
from gateway.phone_contract import (
    SESSION_TTL, ABSOLUTE_TTL, PAIR_TTL, HEARTBEAT_TTL, NOTICE_TTL, COMMAND_TTL,
    ID, PKG, NOTICE_ID, RELAY_ASYNC_RE, SENSITIVE_RE, MEDIA, CALL,
    CALL_STATES, MEDIA_STATES, RELAY_EXACT_PATHS, PHONE_BODY_LIMIT,
    canon, digest, check, strict, ident, plain, package, integer, boolean, sensitive,
    _default_call_state, _default_media_state, _validate_pair_payload,
)
from gateway import phone_events, phone_http
from gateway.phone_http import (
    PhoneWatch, body, _require_phone_transport_and_auth, _require_relay_authorized,
)


class PhoneLink:
    """Single paired session owner; lease and confirmation transitions under its RLock."""

    def __init__(self, pair_token, clock=time.monotonic, wall=time.time, devices=None):
        check(
            isinstance(pair_token, str)
            and 32 <= len(pair_token) <= 128
            and pair_token.isascii()
            and not any(c.isspace() for c in pair_token),
            "bad_setup_token",
        )
        self.lock = threading.RLock()
        self.clock = clock
        self.wall = wall
        self.devices = devices
        self.pending_binding = None
        self.pair_hash = digest(pair_token)
        self.pair_until = clock() + PAIR_TTL
        self.attempts = 5
        self.session = None
        self.link_state = "not_paired"
        self.media_mode = False
        self.notices = {}
        self.notice_seen = {}
        self.commands = {}
        self.requests = {}
        self.call = _default_call_state()
        self.media = _default_media_state()

    def revoke(self, reason="revoked"):
        with self.lock:
            self.pair_hash = None
            self.session = None
            self.link_state = reason
            self.notices.clear()
            self.notice_seen.clear()
            self.commands.clear()
            self.requests.clear()
            self.call = _default_call_state()
            self.media = _default_media_state()

    def fresh(self):
        now = self.clock()
        if self.session:
            bound = self.session.get("device_id")
            try:
                generation = self.devices.current_generation(bound) if bound and self.devices else None
            except APIError:
                generation = None  # fail closed without disrupting ordinary watch state
            if bound and (generation is None or generation != self.session["device_generation"]):
                self.revoke("revoked")
            elif now >= self.session["expires"]:
                self.revoke("lease_expired")
            elif now - self.session["heartbeat"] > HEARTBEAT_TTL:
                self.revoke("heartbeat_lost")
        for key in list(self.notices):
            if now >= self.notices[key]["until"]:
                self.notices.pop(key, None)
        for cmd in self.commands.values():
            if now >= cmd["deadline"] and cmd["status"] in ("pending", "claimed"):
                cmd["status"] = "expired" if cmd["status"] == "pending" else "unconfirmed"

    def issue_pair_code(self):
        with self.lock:
            self.fresh()
            check(self.session is None, "phone_already_connected", 409)
            token = secrets.token_urlsafe(32)
            self.pair_hash = digest(token)
            self.pair_until = self.clock() + PAIR_TTL
            self.attempts = 5
            return {"ok": True, "pair_token": token, "expires_in": PAIR_TTL}

    def pair(self, bearer, b):
        pkgs, media_pkg, renewable, watch_relay = _validate_pair_payload(b)
        with self.lock:
            self.fresh()
            check(
                self.pair_hash and self.session is None and self.clock() < self.pair_until and self.attempts > 0,
                "phone_pair_expired",
                403,
            )
            self.attempts -= 1
            check(hmac.compare_digest(digest(bearer), self.pair_hash), "phone_pair_denied", 403)
            return self._issue_session(b, pkgs, media_pkg, renewable, watch_relay)

    def _issue_session(self, b, pkgs, media_pkg, renewable, watch_relay):
        self.pair_hash = None
        self.media_mode = media_pkg is not None
        token = secrets.token_urlsafe(32)
        sid = secrets.token_hex(16)
        now = self.clock()
        absolute = ABSOLUTE_TTL if renewable else SESSION_TTL
        self.link_state = "connected"
        self.session = {
            "id": sid,
            "hash": digest(token),
            "expires": now + SESSION_TTL,
            "absolute_expires": now + absolute,
            "renewable": renewable,
            "watch_relay": watch_relay,
            "heartbeat": now,
            "packages": set(pkgs),
            "media_package": media_pkg,
            "media_details": b["media_details"],
            "call_state": b["call_state"],
            "call_control": b["call_control"],
        }
        response = {
            "ok": True,
            "session": sid,
            "token": token,
            "expires_in": SESSION_TTL,
            "absolute_expires_in": absolute,
            "renewable": renewable,
            "watch_relay": watch_relay,
            "reconnect_version": 1,
        }

        if self.devices:
            response.update(binding_version=1, gateway_id=self.devices.gateway_id)
        return response

    def _binding(self):
        check(self.devices is not None, "phone_binding_disabled", 404)
        return self.devices

    def enroll_device(self, token, sid, payload):
        with self.lock:
            devices = self._binding()
            from gateway.phone_devices import session_scope
            session = self.auth(token, sid)
            result = devices.enroll(payload, session_scope(session))
            self.pending_binding = (result["device_id"], sid)
            return result

    def confirm_device(self, payload):
        strict(payload, ("device_id", "confirm"))
        check(payload["confirm"] is True, "phone_binding_denied", 403)
        with self.lock:
            devices = self._binding()
            result = devices.confirm(payload["device_id"])
            if self.session and self.pending_binding == (payload["device_id"], self.session["id"]):
                self.session.update(device_id=payload["device_id"], device_generation=devices.current_generation(payload["device_id"]))
            self.pending_binding = None
            return result

    def list_devices(self):
        with self.lock:
            return self._binding().list()

    def revoke_device(self, payload):
        strict(payload, ("device_id",))
        with self.lock:
            result = self._binding().revoke(payload["device_id"])
            if self.session and (self.session.get("device_id") == payload["device_id"] or
                    self.pending_binding == (payload["device_id"], self.session["id"])):
                self.revoke()
            self.pending_binding = None
            return result

    def device_challenge(self, token, payload):
        strict(payload, ("purpose", "scope"))
        with self.lock:
            devices = self._binding()
            from gateway.phone_devices import scope
            return devices.challenge(token, scope(payload["scope"]), payload["purpose"])

    def device_proof(self, token, payload, purpose):
        with self.lock:
            devices = self._binding()
            self.fresh()
            if purpose == "resume":
                check(not self.session or self.session.get("device_id") == token, "phone_already_connected", 409)
            effective, generation = devices.prove(token, payload, purpose)
            if purpose == "remove":
                if self.session and (self.session.get("device_id") == token or
                        self.pending_binding == (token, self.session["id"])):
                    self.revoke()
                self.pending_binding = None
                return {"ok": True}
            self.revoke()
            pkgs, media, renewable, relay = _validate_pair_payload(effective)
            response = self._issue_session(effective, pkgs, media, renewable, relay)
            self.session.update(device_id=token, device_generation=generation)
            response["scope"] = effective
            return response

    def renew(self, bearer, sid):
        with self.lock:
            session = self.auth(bearer, sid)
            check(session["renewable"], "phone_renewal_not_authorized", 403)
            now = self.clock()
            session["expires"] = min(now + SESSION_TTL, session["absolute_expires"])
            session["heartbeat"] = now
            return {
                "ok": True,
                "expires_in": int(session["expires"] - now),
                "absolute_expires_in": int(session["absolute_expires"] - now),
            }

    def auth(self, bearer, sid):
        self.fresh()
        check(
            self.session
            and sid == self.session["id"]
            and hmac.compare_digest(digest(bearer), self.session["hash"]),
            "phone_unauthorized",
            401,
        )
        return self.session

    def notice(self, nid, pkg, title, body_text, source):
        return phone_events.notice(self, nid, pkg, title, body_text, source)

    def _handle_notice_event(self, session, b):
        return phone_events._handle_notice_event(self, session, b)

    def _handle_notice_remove_event(self, session, b):
        return phone_events._handle_notice_remove_event(self, session, b)

    def _handle_call_event(self, session, b):
        return phone_events._handle_call_event(self, session, b)

    def _handle_media_event(self, session, b):
        return phone_events._handle_media_event(self, session, b)

    def _invalidate_stale_pending_commands(self):
        # A pending approval is for the previously observed exact target. Once
        # it becomes unavailable, do not let it block a current target or revive
        # if the old ID later reappears. Claimed commands remain unconfirmed
        # until result/expiry.
        for cmd in self.commands.values():
            if cmd["status"] == "pending":
                try:
                    self.target(cmd["action"], cmd["target_id"])
                except APIError:
                    cmd["status"] = "stale"

    def event(self, bearer, sid, b):
        with self.lock:
            session = self.auth(bearer, sid)
            check(isinstance(b, dict))
            kind = b.get("kind")
            if kind == "heartbeat":
                strict(b, ("kind",))
            elif kind == "notice":
                self._handle_notice_event(session, b)
            elif kind == "notice_remove":
                self._handle_notice_remove_event(session, b)
            elif kind == "notice_sync":
                phone_events.sync_notices(self, session, b)
            elif kind == "call":
                self._handle_call_event(session, b)
            elif kind == "media":
                self._handle_media_event(session, b)
            else:
                check(False, "unknown_phone_event")
            if kind in ("call", "media"):
                self._invalidate_stale_pending_commands()
            session["heartbeat"] = self.clock()
            return {"ok": True, "expires_in": int(session["expires"] - self.clock())}

    def target(self, action, target_id):
        if action in CALL:
            check(self.call["control"] and self.call["id"] == target_id, "phone_call_unavailable", 409)
            valid_state = (
                (action == "call.answer" and self.call["state"] == "ringing")
                or (action == "call.hangup" and self.call["state"] in ("active", "held", "dialing"))
            )
            check(valid_state, "phone_call_changed", 409)
            return "call"
        check(self.media["id"] == target_id and action in self.media.get("actions", []), "phone_media_unavailable", 409)
        return self.media["app"]

    @staticmethod
    def public(cmd):
        return {k: v for k, v in cmd.items() if k != "deadline"}

    def _evict_completed_commands(self):
        while len(self.commands) >= 32:
            old = next((key for key, cmd in self.commands.items() if cmd["status"] not in ("pending", "claimed")), None)
            check(old is not None, "phone_command_limit", 429)
            del self.commands[old]

    def queue(self, b):
        strict(b, ("request_id", "action", "target_id", "value"))
        rid, action, target_id, val = b["request_id"], b["action"], b["target_id"], b["value"]
        check(ident(rid) and isinstance(action, str) and action in CALL | MEDIA and ident(target_id))
        check(integer(val, 0, 100) if action == "media.volume" else val is None)
        with self.lock:
            self.fresh()
            check(self.session, "phone_not_connected", 503)
            sig = canon(b)
            if rid in self.requests:
                prior, jid = self.requests[rid]
                check(prior == digest(sig), "phone_request_conflict", 409)
                check(jid in self.commands, "phone_replay_expired", 409)
                return self.public(self.commands[jid])
            # Retain compact request hashes for the entire explicitly bounded
            # phone pairing; old commands cannot be silently re-enqueued.
            check(len(self.requests) < 4096, "phone_command_limit", 429)
            self._evict_completed_commands()
            check(
                not any(cmd["status"] in ("pending", "claimed") for cmd in self.commands.values()),
                "phone_confirmation_pending",
                409,
            )
            app = self.target(action, target_id)
            jid = secrets.token_hex(12)
            payload = {
                "id": jid,
                "action": action,
                "target_id": target_id,
                "value": val,
                "app": app,
                "expires_at": int(self.wall() + COMMAND_TTL),
            }
            cmd = {**payload, "digest": digest(canon(payload)), "deadline": self.clock() + COMMAND_TTL, "status": "pending"}
            self.commands[jid] = cmd
            self.requests[rid] = (digest(sig), jid)
            return self.public(cmd)

    def pending(self, bearer, sid):
        with self.lock:
            session = self.auth(bearer, sid)
            session["heartbeat"] = self.clock()
            return {"ok": True, "commands": [self.public(c) for c in self.commands.values() if c["status"] == "pending"]}

    def _lookup_command_locked(self, cmd_id, cmd_digest, expected_status):
        cmd = self.commands.get(cmd_id) if ident(cmd_id) else None
        check(
            cmd
            and isinstance(cmd_digest, str)
            and hmac.compare_digest(cmd["digest"], cmd_digest)
            and cmd["status"] == expected_status,
            "phone_command_invalid",
            409,
        )
        return cmd

    def claim(self, bearer, sid, b):
        strict(b, ("id", "digest", "decision"))
        with self.lock:
            self.auth(bearer, sid)
            cmd = self._lookup_command_locked(b["id"], b["digest"], "pending")
            check(b["decision"] in ("approve", "reject"), "phone_command_invalid", 409)
            if b["decision"] == "reject":
                cmd["status"] = "rejected"
                return {"ok": True, "command": self.public(cmd)}
            try:
                self.target(cmd["action"], cmd["target_id"])
            except APIError:
                cmd["status"] = "stale"
                raise
            cmd["status"] = "claimed"
            return {"ok": True, "command": self.public(cmd)}

    def result(self, bearer, sid, b):
        strict(b, ("id", "digest", "status"))
        with self.lock:
            self.auth(bearer, sid)
            check(b["status"] in ("dispatched", "stale", "unsupported", "failed"))
            cmd = self.commands.get(b["id"]) if ident(b["id"]) else None
            check(cmd and isinstance(b["digest"], str) and hmac.compare_digest(cmd["digest"], b["digest"]),
                  "phone_command_invalid", 409)
            # A lost result response may be retried as the exact same receipt;
            # never change a terminal status or grant a second execution.
            check(cmd["status"] in ("claimed", b["status"]), "phone_command_invalid", 409)
            cmd["status"] = b["status"]
            return {"ok": True}

    def command_status(self, bearer, sid, cmd_id, cmd_digest):
        with self.lock:
            session = self.auth(bearer, sid)
            cmd = self.commands.get(cmd_id) if ident(cmd_id) else None
            check(cmd and isinstance(cmd_digest, str) and hmac.compare_digest(cmd["digest"], cmd_digest),
                  "phone_command_invalid", 409)
            session["heartbeat"] = self.clock()
            return {"ok": True, "command": self.public(cmd)}

    def status(self):
        with self.lock:
            self.fresh()
            now = self.clock()
            session = self.session
            lease_seconds = max(0, int(session["expires"] - now)) if session else 0
            absolute_seconds = max(0, int(session["absolute_expires"] - now)) if session else 0
            return {
                "ok": True,
                "connected": session is not None,
                "link_state": self.link_state,
                "lease_seconds": lease_seconds,
                "absolute_lease_seconds": absolute_seconds,
                "renewable": bool(session and session["renewable"]),
                "watch_relay": bool(session and session.get("watch_relay")),
                "call": copy.deepcopy(self.call),
                "media": copy.deepcopy(self.media),
                "commands": [self.public(c) for c in self.commands.values()],
            }

    @staticmethod
    def allowed_notice(row, policy):
        return phone_events.allowed_notice(row, policy)

    def notice_snapshot(self, base, policy=None):
        return phone_events.notice_snapshot(self, base, policy)

    def mark_read(self, nid, policy=None):
        return phone_events.mark_read(self, nid, policy)

    def media_selected(self):
        return phone_events.media_selected(self)

    def music_snapshot(self):
        return phone_events.music_snapshot(self)

    def music_control(self, b):
        return phone_events.music_control(self, b)


def _route_phone_watch(handler, gateway, link, method, path, auth):
    return phone_http._route_phone_watch(handler, gateway, link, method, path, auth, read_body=body)


def _route_phone_relay(handler, gateway, link, method, path, token, sid):
    return phone_http._route_phone_relay(handler, gateway, link, method, path, token, sid, read_body=body)


def _route_phone_device(handler, link, method, path, token, sid):
    return phone_http._route_phone_device(handler, link, method, path, token, sid, read_body=body)


def install(server, pair_token, trusted_devices=False):
    gateway = server.gateway
    check(not hasattr(gateway, "phone_link") and pair_token != gateway.token, "phone_token_must_be_separate")
    devices = None
    if trusted_devices:
        from gateway.phone_devices import PhoneDevices
        devices = PhoneDevices(gateway.profile_dir)
    link = PhoneLink(pair_token, devices=devices)
    gateway.phone_link = link
    gateway.watch = PhoneWatch(gateway.watch, link, gateway.personal.reminders)
    previous = server.RequestHandlerClass

    class PhoneHandler(previous):
        def route(self, method):
            path = self.path
            if not path.startswith("/v1/phone/"):
                return super().route(method)
            try:
                auth, token, sid = _require_phone_transport_and_auth(self)
                if path.startswith("/v1/phone/watch/"):
                    status, response = _route_phone_watch(self, gateway, link, method, path, auth)
                elif path in RELAY_EXACT_PATHS or path.startswith("/v1/phone/relay/plan/async/"):
                    status, response = _route_phone_relay(self, gateway, link, method, path, token, sid)
                else:
                    status, response = _route_phone_device(self, link, method, path, token, sid)
                self.send_json(status, response)
            except APIError as err:
                self.send_json(err.status, {"ok": False, "error": err.code})
            except (OSError, TimeoutError):
                self.close_connection = True
            except (ValueError, TypeError, KeyError):
                self.send_json(400, {"ok": False, "error": "bad_phone_fields"})

    server.RequestHandlerClass = PhoneHandler
    return link


def show_setup(cert, pair):
    pem = Path(cert).read_text(encoding="utf-8")
    begin = pem.index("-----BEGIN CERTIFICATE-----")
    end_marker = "-----END CERTIFICATE-----"
    first = pem[begin : pem.index(end_marker) + len(end_marker)]
    fp = hashlib.sha256(ssl.PEM_cert_to_DER_cert(first)).hexdigest()
    print("Owner local one-time phone setup token (5 minutes):", pair, flush=True)
    print("Expected SHA-256 leaf certificate:", fp, flush=True)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--workspace", required=True)
    parser.add_argument("--port", type=int, default=8765)
    parser.add_argument("--tls-bind", required=True)
    parser.add_argument("--tls-cert", required=True)
    parser.add_argument("--tls-key", required=True)
    parser.add_argument("--trusted-device-binding", action="store_true", help="Opt in to owner-confirmed phone binding")
    args = parser.parse_args()
    token = os.getenv("RIO_GATEWAY_TOKEN", "")
    pair = secrets.token_urlsafe(32)
    with serve_tls(
        args.workspace,
        token,
        args.tls_bind,
        args.tls_cert,
        args.tls_key,
        args.port,
        provider_from_environment(),
    ) as srv:
        install(srv, pair, trusted_devices=args.trusted_device_binding)
        print(f"Private phone endpoint: https://{args.tls_bind}:{srv.server_port}", flush=True)
        show_setup(args.tls_cert, pair)
        del pair
        try:
            srv.serve_forever()
        except KeyboardInterrupt:
            pass


if __name__ == "__main__":
    main()

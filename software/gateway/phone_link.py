"""Explicit, short-lived Android companion link. No device discovery or hidden sync."""
from __future__ import annotations

import argparse
import copy
import hashlib
import hmac
import ipaddress
import json
import os
import re
import secrets
import sqlite3
import ssl
import sys
import threading
import time
import unicodedata
from pathlib import Path

if __package__ in (None, ""):
    sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from gateway.http_utils import APIError, decode_request_json, register_gateway_module
from gateway.rio_gateway import provider_from_environment, serve_tls
from services.watch_services import ServiceError

register_gateway_module(__name__, "phone_link")

SESSION_TTL = 900
ABSOLUTE_TTL = 6 * 3600
PAIR_TTL = 300
HEARTBEAT_TTL = 25
NOTICE_TTL = 120
COMMAND_TTL = 30

ID = re.compile(r"[A-Za-z0-9_.-]{1,64}\Z")
PKG = re.compile(r"[A-Za-z][A-Za-z0-9_]*(?:\.[A-Za-z][A-Za-z0-9_]*)+\Z")
NOTICE_ID = re.compile(r"[0-9a-f]{24}\Z")
RELAY_ASYNC_RE = re.compile(r"/v1/phone/relay/plan/async/([A-Za-z0-9_.-]{1,80})\Z")
SENSITIVE_RE = re.compile(r"(?i)(verification code|one.time password|\botp\b|验证码|校验码|动态码|安全码)")

MEDIA = {"media.play", "media.pause", "media.next", "media.previous", "media.stop", "media.volume"}
CALL = {"call.answer", "call.hangup"}
CALL_STATES = ("idle", "ringing", "active", "held", "dialing", "unavailable")
MEDIA_STATES = ("playing", "paused", "stopped", "unavailable")
RELAY_EXACT_PATHS = ("/v1/phone/relay/snapshot", "/v1/phone/relay/plan", "/v1/phone/relay/plan/async")
PHONE_BODY_LIMIT = 4096


def canon(o):
    return json.dumps(o, ensure_ascii=False, sort_keys=True, separators=(",", ":"), allow_nan=False)


def digest(s):
    return hashlib.sha256(s.encode()).hexdigest()


def check(v, code="bad_phone_fields", status=400):
    if not v:
        raise APIError(status, code)


def strict(o, keys):
    check(isinstance(o, dict) and set(o) == set(keys))


def ident(v, rx=ID):
    return isinstance(v, str) and bool(rx.fullmatch(v))


def plain(s, n, empty=False):
    try:
        return (
            isinstance(s, str)
            and len(s.encode()) <= n
            and (empty or bool(s.strip()))
            and not any(
                ord(c) < 32 or 0x202A <= ord(c) <= 0x202E or 0x2066 <= ord(c) <= 0x2069
                for c in s
            )
        )
    except UnicodeError:
        return False


def package(v):
    return ident(v, PKG) and len(v) <= 120


def integer(v, a, b):
    return type(v) is int and a <= v <= b


def boolean(v):
    return type(v) is bool


def sensitive(title, body_text):
    return bool(SENSITIVE_RE.search(title + " " + body_text))


def _default_call_state():
    return {"state": "unavailable", "id": None, "control": False}


def _default_media_state():
    return {"state": "unavailable", "id": None, "control": False, "app": None}


def _validate_pair_payload(payload):
    allowed = ("packages", "media_package", "media_details", "call_state", "call_control")
    if isinstance(payload, dict):
        if "renewable" in payload:
            allowed = allowed + ("renewable",)
        if "watch_relay" in payload:
            allowed = allowed + ("watch_relay",)
    strict(payload, allowed)
    renewable = payload.get("renewable", False)
    watch_relay = payload.get("watch_relay", False)
    check(boolean(renewable) and boolean(watch_relay))
    pkgs = payload["packages"]
    media_pkg = payload["media_package"]
    check(isinstance(pkgs, list) and len(pkgs) <= 12 and all(package(p) for p in pkgs) and len(set(pkgs)) == len(pkgs))
    check(media_pkg is None or package(media_pkg))
    check(all(boolean(payload[k]) for k in ("media_details", "call_state", "call_control")))
    check(not payload["call_control"] or payload["call_state"])
    check(not payload["media_details"] or media_pkg is not None)
    return pkgs, media_pkg, renewable, watch_relay


class PhoneLink:
    def __init__(self, pair_token, clock=time.monotonic, wall=time.time):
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
        self.pair_hash = digest(pair_token)
        self.pair_until = clock() + PAIR_TTL
        self.attempts = 5
        self.session = None
        self.link_state = "not_paired"
        self.media_mode = False
        self.notices = {}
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
            self.commands.clear()
            self.requests.clear()
            self.call = _default_call_state()
            self.media = _default_media_state()

    def fresh(self):
        now = self.clock()
        if self.session:
            if now >= self.session["expires"]:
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
            return {
                "ok": True,
                "session": sid,
                "token": token,
                "expires_in": SESSION_TTL,
                "absolute_expires_in": absolute,
                "renewable": renewable,
                "watch_relay": watch_relay,
            }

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
        # RAM only, short retention. Preserve exact package internally for auth.
        old = self.notices.pop(nid, None)
        self.notices[nid] = {
            "id": nid,
            "app": pkg[:48],
            "package": pkg,
            "title": title,
            "body": body_text,
            "source": source,
            "read": bool(old and old["read"]),
            "received_at": int(self.wall()),
            "until": self.clock() + NOTICE_TTL,
        }
        while len(self.notices) > 16:
            self.notices.pop(next(iter(self.notices)))

    def _handle_notice_event(self, session, b):
        mode = b.get("mode")
        expected_keys = (
            ("kind", "package", "id", "mode")
            if mode == "metadata"
            else ("kind", "package", "id", "mode", "title", "body", "selected")
        )
        strict(b, expected_keys)
        pkg, nid = b["package"], b["id"]
        check(pkg in session["packages"] and ident(nid, NOTICE_ID), "phone_notice_scope", 403)
        key = "ph-" + nid
        previous = self.notices.get(key)
        check(not previous or previous["package"] == pkg, "phone_notice_id_conflict", 409)
        if mode == "metadata":
            self.notice(key, pkg, "New notification", "Content not shared", "phone_metadata")
        elif mode == "selected":
            check(b["selected"] is True and previous and previous["package"] == pkg, "phone_notice_not_selected", 403)
            check(
                plain(b["title"], 96) and plain(b["body"], 256, True) and not sensitive(b["title"], b["body"]),
                "sensitive_or_invalid_notice",
                403,
            )
            self.notice(key, pkg, b["title"], b["body"], "phone_selected")
        else:
            check(False)

    def _handle_notice_remove_event(self, session, b):
        strict(b, ("kind", "id", "package"))
        check(b["package"] in session["packages"] and ident(b["id"], NOTICE_ID), "phone_notice_scope", 403)
        key = "ph-" + b["id"]
        if key in self.notices and self.notices[key]["package"] == b["package"]:
            self.notices.pop(key)

    def _handle_call_event(self, session, b):
        strict(b, ("kind", "id", "state", "control"))
        state, cid, control = b["state"], b["id"], b["control"]
        check(session["call_state"] and state in CALL_STATES and boolean(control), "phone_call_scope", 403)
        if state in ("idle", "unavailable"):
            check(cid is None and not control)
        else:
            check(ident(cid) and (not control or session["call_control"]))
        old = self.call
        self.call = {"id": cid, "state": state, "control": control}
        for key in list(self.notices):
            if key.startswith("ph-call-") and (state != "ringing" or key != "ph-call-" + str(cid)):
                self.notices.pop(key)
        if state == "ringing" and self.call != old:
            self.notice("ph-call-" + cid, "Phone", "Incoming call", "Review and confirm on phone", "phone_call")

    def _handle_media_event(self, session, b):
        strict(b, ("kind", "package", "id", "state", "title", "artist", "duration_ms", "position_ms", "volume", "actions"))
        state, mid, acts = b["state"], b["id"], b["actions"]
        check(
            session["media_package"] is not None
            and b["package"] == session["media_package"]
            and state in MEDIA_STATES,
            "phone_media_scope",
            403,
        )
        check((mid is None and state == "unavailable" and acts == []) or (state != "unavailable" and ident(mid)))
        check(
            plain(b["title"], 96, True)
            and plain(b["artist"], 64, True)
            and integer(b["duration_ms"], 0, 0xFFFFFFFF)
            and integer(b["volume"], 0, 100)
        )
        check(b["position_ms"] is None or integer(b["position_ms"], 0, b["duration_ms"]))
        check(isinstance(acts, list) and len(acts) <= 6 and all(a in MEDIA for a in acts) and len(set(acts)) == len(acts))
        self.media = {
            "state": state,
            "id": mid,
            "control": bool(acts),
            "app": b["package"],
            "title": (b["title"] if session["media_details"] else "") or "Phone media",
            "artist": b["artist"] if session["media_details"] else "",
            "duration_ms": b["duration_ms"],
            "position_ms": b["position_ms"],
            "volume": b["volume"],
            "actions": acts,
        }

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
            cmd = self._lookup_command_locked(b["id"], b["digest"], "claimed")
            check(b["status"] in ("dispatched", "stale", "unsupported", "failed"))
            cmd["status"] = b["status"]
            return {"ok": True}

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
        if row["source"] == "phone_call":
            return policy["allow_calls"]
        if policy["quiet_now"] or policy["mode"] == "off":
            return False
        if policy["mode"] == "all" or row["package"] in policy["packages"]:
            return True
        # Never inspect unshared notification content. Metadata can only match
        # an explicitly prioritized package, not title/body keywords.
        if row["source"] != "phone_selected":
            return False
        text = unicodedata.normalize("NFKC", row["title"] + " " + row["body"]).casefold()
        return any(term in text for term in policy["keywords"])

    def notice_snapshot(self, base, policy=None):
        if policy is None:
            policy = {"mode": "all", "packages": [], "keywords": [], "allow_calls": True, "quiet_now": False}
        with self.lock:
            self.fresh()
            visible = [n for n in reversed(list(self.notices.values())) if self.allowed_notice(n, policy)]
            rows = [{k: v for k, v in n.items() if k not in ("until", "package")} for n in visible]
            personal = [n for n in base["items"] if n["id"].startswith("rio.personal.") and not n["read"]]
            other = [n for n in base["items"] if n not in personal]
            # Active ringing and unread events precede read history. Keep
            # personal reminders ahead of normal phone notifications.
            ringing = [n for n in rows if n["source"] == "phone_call" and not n["read"]]
            pending = [n for n in rows if not n["read"] and n not in ringing]
            if policy["mode"] == "important" and pending:
                # Reserve two of the eight native slots for explicitly matched
                # phone messages even during a burst of background task results.
                priority = personal[:4] + pending[:2] + personal[4:] + pending[2:]
            else:
                priority = personal + pending
            items = (ringing + priority + [n for n in other if not n["read"]] + [n for n in rows + other if n["read"]])[:16]
            return {
                **base,
                "status": "available",
                "source": "paired_phone_and_owner_local",
                "unread": sum(not n["read"] for n in items),
                "items": items,
                "phone_filter_status": policy.get("status", "available"),
            }

    def mark_read(self, nid, policy=None):
        with self.lock:
            self.fresh()
            check(
                nid in self.notices and (policy is None or self.allowed_notice(self.notices[nid], policy)),
                "phone_notice_not_found",
                404,
            )
            self.notices[nid]["read"] = True
            return {k: v for k, v in self.notices[nid].items() if k not in ("until", "package")}

    def media_selected(self):
        with self.lock:
            self.fresh()
            return self.media_mode

    def music_snapshot(self):
        with self.lock:
            self.fresh()
            media = self.media
            if not media.get("id"):
                return {
                    "status": "unavailable",
                    "source": "paired_phone",
                    "state": "unavailable",
                    "playing": False,
                    "volume": 0,
                    "position_ms": None,
                    "selected": None,
                    "playlist": [],
                }
            row = {
                "id": media["id"],
                "title": media["title"],
                "artist": media["artist"],
                "duration_ms": media["duration_ms"],
            }
            return {
                "status": "available",
                "source": "paired_phone",
                "state": media["state"],
                "playing": media["state"] == "playing",
                "volume": media["volume"],
                "position_ms": media["position_ms"],
                "selected": row,
                "playlist": [row],
            }

    def music_control(self, b):
        check(isinstance(b, dict))
        action = b.get("action")
        with self.lock:
            if action == "select":
                strict(b, ("action", "id"))
                check(b["id"] == self.media.get("id"), "phone_media_unavailable", 409)
                return self.music_snapshot()
            strict(b, ("action", "volume") if action == "volume" else ("action",))
            cmd = self.queue(
                {
                    "request_id": secrets.token_hex(16),
                    "action": "media." + ("play" if action == "resume" else str(action)),
                    "target_id": self.media.get("id"),
                    "value": b.get("volume"),
                }
            )
            return {**self.music_snapshot(), "phone_confirmation": cmd}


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


def _route_phone_watch(handler, gateway, link, method, path, auth):
    check(gateway.auth(auth) and handler.headers.get("X-RIO-Session") == str(gateway.epoch), "unauthorized", 401)
    if method == "GET" and path == "/v1/phone/watch/status":
        return 200, link.status()
    if method == "POST" and path == "/v1/phone/watch/request":
        return 200, {"ok": True, "command": link.queue(body(handler))}
    if method == "POST" and path == "/v1/phone/watch/revoke":
        strict(body(handler), ())
        link.revoke()
        return 200, {"ok": True}
    if method == "POST" and path == "/v1/phone/watch/pair-code":
        strict(body(handler), ())
        return 200, link.issue_pair_code()
    raise APIError(404, "not_found")


def _route_phone_relay(handler, gateway, link, method, path, token, sid):
    _require_relay_authorized(link, token, sid)
    check(gateway.auth(handler.headers.get("X-RIO-Watch-Auth", "")), "watch_auth_required", 401)
    if method == "GET" and path == "/v1/phone/relay/snapshot":
        return 200, gateway.snapshot()
    if method == "POST" and path in ("/v1/phone/relay/plan", "/v1/phone/relay/plan/async"):
        payload = body(handler)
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


def _route_phone_device(handler, link, method, path, token, sid):
    if method == "POST" and path == "/v1/phone/pair":
        return 200, link.pair(token, body(handler))
    if method == "POST" and path == "/v1/phone/event":
        return 200, link.event(token, sid, body(handler))
    if method == "POST" and path == "/v1/phone/renew":
        strict(body(handler), ())
        return 200, link.renew(token, sid)
    if method == "GET" and path == "/v1/phone/commands":
        return 200, link.pending(token, sid)
    if method == "POST" and path == "/v1/phone/claim":
        return 200, link.claim(token, sid, body(handler))
    if method == "POST" and path == "/v1/phone/result":
        return 200, link.result(token, sid, body(handler))
    if method == "POST" and path == "/v1/phone/close":
        strict(body(handler), ())
        with link.lock:
            link.auth(token, sid)
            link.revoke()
        return 200, {"ok": True}
    raise APIError(404, "not_found")


def install(server, pair_token):
    gateway = server.gateway
    check(not hasattr(gateway, "phone_link") and pair_token != gateway.token, "phone_token_must_be_separate")
    link = PhoneLink(pair_token)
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
        install(srv, pair)
        print(f"Private phone endpoint: https://{args.tls_bind}:{srv.server_port}", flush=True)
        show_setup(args.tls_cert, pair)
        del pair
        try:
            srv.serve_forever()
        except KeyboardInterrupt:
            pass


if __name__ == "__main__":
    main()

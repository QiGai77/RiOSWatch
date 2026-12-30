"""Canonical Android pairing/lease/command limits and request validation.

This module has no mutable session state or HTTP I/O. PhoneLink remains the
single authority for all leases, approvals, notices and paired capabilities.
"""
from __future__ import annotations

import hashlib
import json
import re

from gateway.http_utils import APIError, register_gateway_module

register_gateway_module(__name__, "phone_contract")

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

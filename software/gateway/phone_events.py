"""Paired phone notifications, call/media event admission, and watch projections.

All mutable data belongs to the PhoneLink instance passed to these helpers.
Event admission helpers run with the owner's lock held (from PhoneLink.event);
projection/control helpers acquire that same reentrant lock before reads/writes.
No HTTP routing, pairing, or independent state/lock lives here.
"""
from __future__ import annotations

import secrets
import unicodedata

from gateway.http_utils import register_gateway_module
from gateway.phone_contract import (
    CALL_STATES, MEDIA_STATES, MEDIA, NOTICE_ID, NOTICE_TTL,
    boolean, check, ident, integer, plain, sensitive, strict,
)

register_gateway_module(__name__, "phone_events")


def notice(link, nid, pkg, title, body_text, source):
    # RAM only, short retention. Preserve exact package internally for auth.
    old = link.notices.pop(nid, None)
    link.notices[nid] = {
        "id": nid,
        "app": pkg[:48],
        "package": pkg,
        "title": title,
        "body": body_text,
        "source": source,
        "read": bool(old and old["read"]),
        "received_at": int(link.wall()),
        "until": link.clock() + NOTICE_TTL,
    }
    while len(link.notices) > 16:
        link.notices.pop(next(iter(link.notices)))


def _handle_notice_event(link, session, b):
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
    previous = link.notices.get(key)
    seen = link.notice_seen.get(nid)
    check((not previous or previous["package"] == pkg) and (seen is None or seen == pkg),
          "phone_notice_id_conflict", 409)
    if mode == "metadata":
        # The same notification ID is a single event for this lease. Metadata
        # retries cannot extend its expiry, overwrite selected content, or
        # revive a removed/evicted notification.
        if seen is None:
            check(len(link.notice_seen) < 4096, "phone_notice_limit", 429)
            link.notice_seen[nid] = pkg
            link.notice(key, pkg, "New notification", "Content not shared", "phone_metadata")
    elif mode == "selected":
        check(b["selected"] is True and previous and previous["package"] == pkg, "phone_notice_not_selected", 403)
        check(
            plain(b["title"], 96) and plain(b["body"], 256, True) and not sensitive(b["title"], b["body"]),
            "sensitive_or_invalid_notice",
            403,
        )
        link.notice(key, pkg, b["title"], b["body"], "phone_selected")
    else:
        check(False)


def sync_notices(link, session, b):
    """Reconcile only IDs observed in this visible phone lease, never bodies."""
    strict(b, ("kind", "items"))
    items = b["items"]
    check(isinstance(items, list) and len(items) <= 16)
    active = {}
    for item in items:
        strict(item, ("id", "package"))
        nid, pkg = item["id"], item["package"]
        check(ident(nid, NOTICE_ID) and isinstance(pkg, str) and pkg in session["packages"],
              "phone_notice_scope", 403)
        check(nid not in active)
        check(nid not in link.notice_seen or link.notice_seen[nid] == pkg, "phone_notice_id_conflict", 409)
        active[nid] = pkg
    check(len(link.notice_seen) + sum(nid not in link.notice_seen for nid in active) <= 4096,
          "phone_notice_limit", 429)
    # Validate the whole snapshot before touching existing rows.
    for key, row in list(link.notices.items()):
        if row["source"] in ("phone_metadata", "phone_selected") and key[3:] not in active:
            link.notices.pop(key)
    for nid, pkg in active.items():
        if nid not in link.notice_seen:
            link.notice_seen[nid] = pkg
            link.notice("ph-" + nid, pkg, "New notification", "Content not shared", "phone_metadata")


def _handle_notice_remove_event(link, session, b):
    strict(b, ("kind", "id", "package"))
    check(b["package"] in session["packages"] and ident(b["id"], NOTICE_ID), "phone_notice_scope", 403)
    nid, pkg = b["id"], b["package"]
    check(nid not in link.notice_seen or link.notice_seen[nid] == pkg, "phone_notice_id_conflict", 409)
    if nid not in link.notice_seen:
        check(len(link.notice_seen) < 4096, "phone_notice_limit", 429)
        link.notice_seen[nid] = pkg
    key = "ph-" + nid
    if key in link.notices and link.notices[key]["package"] == pkg:
        link.notices.pop(key)


def _handle_call_event(link, session, b):
    strict(b, ("kind", "id", "state", "control"))
    state, cid, control = b["state"], b["id"], b["control"]
    check(session["call_state"] and state in CALL_STATES and boolean(control), "phone_call_scope", 403)
    if state in ("idle", "unavailable"):
        check(cid is None and not control)
    else:
        check(ident(cid) and (not control or session["call_control"]))
    old = link.call
    link.call = {"id": cid, "state": state, "control": control}
    for key in list(link.notices):
        if key.startswith("ph-call-") and (state != "ringing" or key != "ph-call-" + str(cid)):
            link.notices.pop(key)
    if state == "ringing" and link.call != old:
        link.notice("ph-call-" + cid, "Phone", "Incoming call", "Review and confirm on phone", "phone_call")


def _handle_media_event(link, session, b):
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
    link.media = {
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


def notice_snapshot(link, base, policy=None):
    if policy is None:
        policy = {"mode": "all", "packages": [], "keywords": [], "allow_calls": True, "quiet_now": False}
    with link.lock:
        link.fresh()
        visible = [n for n in reversed(list(link.notices.values())) if link.allowed_notice(n, policy)]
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


def mark_read(link, nid, policy=None):
    with link.lock:
        link.fresh()
        check(
            nid in link.notices and (policy is None or link.allowed_notice(link.notices[nid], policy)),
            "phone_notice_not_found",
            404,
        )
        link.notices[nid]["read"] = True
        return {k: v for k, v in link.notices[nid].items() if k not in ("until", "package")}


def media_selected(link):
    with link.lock:
        link.fresh()
        return link.media_mode


def music_snapshot(link):
    with link.lock:
        link.fresh()
        media = link.media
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


def music_control(link, b):
    check(isinstance(b, dict))
    action = b.get("action")
    with link.lock:
        if action == "select":
            strict(b, ("action", "id"))
            check(b["id"] == link.media.get("id"), "phone_media_unavailable", 409)
            return link.music_snapshot()
        strict(b, ("action", "volume") if action == "volume" else ("action",))
        cmd = link.queue(
            {
                "request_id": secrets.token_hex(16),
                "action": "media." + ("play" if action == "resume" else str(action)),
                "target_id": link.media.get("id"),
                "value": b.get("volume"),
            }
        )
        return {**link.music_snapshot(), "phone_confirmation": cmd}

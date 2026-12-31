"""Opt-in single trusted phone. Persist public credentials, never session secrets."""
from __future__ import annotations

import base64
import hashlib
import json
import os
import re
import secrets
import sqlite3
import time
from contextlib import contextmanager
from pathlib import Path

from cryptography.exceptions import InvalidSignature
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec

from gateway.http_utils import APIError, register_gateway_module
from gateway.phone_contract import check, strict, _validate_pair_payload

register_gateway_module(__name__, "phone_devices")

BINDING_TTL = 30 * 86400
PENDING_TTL = 300
CHALLENGE_TTL = 60
HEX64 = re.compile(r"[0-9a-f]{64}")
HEX32 = re.compile(r"[0-9a-f]{32}")
FLAGS = ("call_control", "call_state", "media_details", "renewable", "watch_relay")


def scope(payload):
    packages, media, renewable, relay = _validate_pair_payload(payload)
    return {"packages": sorted(packages), "media_package": media,
            "media_details": payload["media_details"], "call_state": payload["call_state"],
            "call_control": payload["call_control"], "renewable": renewable, "watch_relay": relay}


def session_scope(session):
    return scope({k: sorted(session[k]) if k == "packages" else session[k]
                  for k in ("packages", "media_package", *FLAGS)})


def intersect(requested, allowed):
    effective = {key: requested[key] and allowed[key] for key in FLAGS}
    effective["packages"] = sorted(set(requested["packages"]) & set(allowed["packages"]))
    effective["media_package"] = requested["media_package"] if requested["media_package"] == allowed["media_package"] else None
    effective["media_details"] &= effective["media_package"] is not None
    effective["call_control"] &= effective["call_state"]
    return effective


def scope_json(value):
    return json.dumps(value, sort_keys=True, separators=(",", ":"), ensure_ascii=True)


def decode(value, maximum):
    check(isinstance(value, str) and len(value) <= maximum * 2, "phone_binding_denied", 403)
    try:
        result = base64.b64decode(value, validate=True)
    except (ValueError, TypeError):
        raise APIError(403, "phone_binding_denied") from None
    check(len(result) <= maximum, "phone_binding_denied", 403)
    return result


def public_key(encoded):
    raw = decode(encoded, 128)
    try:
        key = serialization.load_der_public_key(raw)
    except (ValueError, TypeError):
        raise APIError(403, "phone_binding_denied") from None
    check(isinstance(key, ec.EllipticCurvePublicKey) and isinstance(key.curve, ec.SECP256R1), "phone_binding_denied", 403)
    canonical = key.public_bytes(serialization.Encoding.DER, serialization.PublicFormat.SubjectPublicKeyInfo)
    check(raw == canonical, "phone_binding_denied", 403)
    return raw, key


class PhoneDevices:
    """All methods called under PhoneLink's lock; SQLite transaction per operation."""
    def __init__(self, root, wall=time.time, clock=time.monotonic):
        self.path = Path(root) / "phone-devices.sqlite3"
        self.wall, self.clock = wall, clock
        self.challenges = {}
        self.rate = []
        # O_EXCL avoids following a pre-existing link during creation.
        if not self.path.exists():
            try:
                fd = os.open(self.path, os.O_CREAT | os.O_EXCL | os.O_WRONLY, 0o600)
                os.close(fd)
            except FileExistsError:
                pass
        check(not self.path.is_symlink(), "phone_binding_store_unavailable", 503)
        if os.name != "nt":
            os.chmod(self.path, 0o600)
        with self.db() as db:
            db.execute("CREATE TABLE IF NOT EXISTS identity (id INTEGER PRIMARY KEY CHECK(id=1), value TEXT NOT NULL)")
            db.execute("INSERT OR IGNORE INTO identity VALUES (1,?)", (secrets.token_hex(16),))
            self.gateway_id = db.execute("SELECT value FROM identity WHERE id=1").fetchone()[0]
            check(HEX32.fullmatch(self.gateway_id), "phone_binding_store_unavailable", 503)
            db.execute("""CREATE TABLE IF NOT EXISTS device (
                slot INTEGER PRIMARY KEY CHECK(slot=1), id TEXT NOT NULL,
                public_key TEXT NOT NULL, name TEXT NOT NULL, scopes TEXT NOT NULL,
                state TEXT NOT NULL, created REAL NOT NULL, expires REAL NOT NULL,
                generation TEXT NOT NULL)""")

    @contextmanager
    def db(self):
        try:
            db = sqlite3.connect(self.path, timeout=0.25)
            db.row_factory = sqlite3.Row
            try:
                with db:
                    db.execute("BEGIN IMMEDIATE")
                    yield db
            finally:
                db.close()
        except sqlite3.Error:
            raise APIError(503, "phone_binding_store_unavailable") from None

    def _row(self, db):
        return db.execute("SELECT * FROM device WHERE slot=1").fetchone()

    def _valid(self, row, device_id, state="approved"):
        return bool(row and row["id"] == device_id and row["state"] == state
                    and row["created"] <= self.wall() < row["expires"])

    def _public(self, row):
        return {"device_id": row["id"], "name": row["name"], "scope": json.loads(row["scopes"]),
                "state": row["state"] if row["created"] <= self.wall() < row["expires"] else "expired",
                "created": row["created"], "expires": row["expires"]}

    def list(self):
        with self.db() as db:
            row = self._row(db)
            return {"ok": True, "gateway_id": self.gateway_id, "devices": [self._public(row)] if row else []}

    def enroll(self, payload, authorization):
        strict(payload, ("name", "public_key"))
        name = payload["name"]
        check(isinstance(name, str) and 1 <= len(name) <= 64 and name.isprintable(), "bad_phone_fields")
        key, _ = public_key(payload["public_key"])
        device_id = hashlib.sha256(key).hexdigest()
        with self.db() as db:
            old = self._row(db)
            if old and old["state"] in ("pending", "approved") and old["expires"] > self.wall():
                check(old["id"] == device_id and old["state"] == "pending" and old["scopes"] == scope_json(authorization),
                      "phone_binding_exists", 409)
                return {"ok": True, "gateway_id": self.gateway_id, **self._public(old)}
            now = self.wall()
            db.execute("DELETE FROM device WHERE slot=1")
            db.execute("INSERT INTO device VALUES (1,?,?,?,?,?,?,?,?)",
                       (device_id, base64.b64encode(key).decode("ascii"), name, scope_json(authorization),
                        "pending", now, now + PENDING_TTL, secrets.token_hex(16)))
            return {"ok": True, "gateway_id": self.gateway_id, **self._public(self._row(db))}

    def confirm(self, device_id):
        with self.db() as db:
            row = self._row(db)
            check(self._valid(row, device_id, "pending"), "phone_binding_denied", 403)
            db.execute("UPDATE device SET state='approved',expires=? WHERE slot=1", (self.wall() + BINDING_TTL,))
            return {"ok": True, "gateway_id": self.gateway_id, **self._public(self._row(db))}

    def revoke(self, device_id):
        with self.db() as db:
            row = self._row(db)
            check(row and row["id"] == device_id, "phone_binding_denied", 403)
            db.execute("UPDATE device SET state='revoked',generation=? WHERE slot=1", (secrets.token_hex(16),))
        self.challenges.clear()
        return {"ok": True}

    def current_generation(self, device_id):
        with self.db() as db:
            row = self._row(db)
            return row["generation"] if self._valid(row, device_id) else None

    def challenge(self, device_id, requested, purpose):
        check(isinstance(device_id, str) and HEX64.fullmatch(device_id) and purpose in ("resume", "remove"),
              "phone_binding_denied", 403)
        now = self.clock()
        self.rate = [t for t in self.rate if now - t < CHALLENGE_TTL]
        self.challenges = {k:v for k,v in self.challenges.items() if now < v["until"]}
        check(len(self.rate) < 20 and len(self.challenges) < 8, "phone_binding_rate", 429)
        self.rate.append(now)
        with self.db() as db:
            row = self._row(db)
            check(self._valid(row, device_id) or (purpose == "remove" and self._valid(row, device_id, "pending")), "phone_binding_denied", 403)
            effective = intersect(requested, scope(json.loads(row["scopes"])))
            cid, nonce = secrets.token_hex(16), secrets.token_hex(32)
            rh = hashlib.sha256(scope_json(requested).encode()).hexdigest()
            sh = hashlib.sha256(scope_json(effective).encode()).hexdigest()
            message = "\n".join(("RIO-PHONE-DEVICE-1", self.gateway_id, device_id, purpose, cid, nonce, rh, sh))
            self.challenges[cid] = {"device_id": device_id, "generation": row["generation"], "message": message,
                                    "scope": effective, "purpose": purpose, "until": now + CHALLENGE_TTL}
            return {"ok": True, "gateway_id": self.gateway_id, "device_id": device_id, "purpose": purpose,
                    "challenge_id": cid, "nonce": nonce, "scope": effective, "expires_in": CHALLENGE_TTL}

    def prove(self, device_id, payload, purpose):
        strict(payload, ("challenge_id", "signature"))
        cid = payload["challenge_id"]
        check(isinstance(cid, str) and HEX32.fullmatch(cid), "phone_binding_denied", 403)
        challenge = self.challenges.get(cid)
        check(challenge and challenge["device_id"] == device_id, "phone_binding_denied", 403)
        self.challenges.pop(cid)
        check(challenge["purpose"] == purpose and self.clock() < challenge["until"], "phone_binding_denied", 403)
        signature = decode(payload["signature"], 80)
        with self.db() as db:
            row = self._row(db)
            check((self._valid(row, device_id) or (purpose == "remove" and self._valid(row, device_id, "pending")))
                  and row["generation"] == challenge["generation"], "phone_binding_denied", 403)
            _, key = public_key(row["public_key"])
            try:
                key.verify(signature, challenge["message"].encode(), ec.ECDSA(hashes.SHA256()))
            except (InvalidSignature, ValueError):
                raise APIError(403, "phone_binding_denied") from None
            if purpose == "remove":
                db.execute("UPDATE device SET state='revoked',generation=? WHERE slot=1", (secrets.token_hex(16),))
                self.challenges.clear()
            return challenge["scope"], row["generation"]

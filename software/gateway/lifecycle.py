"""Session-scoped replay protection with bounded in-memory response cache.

The append-only identities contain hashes only; evicted responses never cause
the original operation to run again. The owner-private run directory persists
this small audit ledger. A new gateway epoch creates a new ledger.
"""
from collections import OrderedDict
import hashlib
import hmac
import secrets
import sqlite3
from contextlib import closing

class RequestLedger:
    def __init__(self, root, name, capacity, error):
        self.path = root / (name + "-" + secrets.token_hex(6) + ".sqlite")
        self.capacity = capacity
        self.error = error
        self.cache = OrderedDict()
        with self._db() as db:
            db.execute("CREATE TABLE requests (id TEXT PRIMARY KEY, signature TEXT, cancelled INTEGER NOT NULL DEFAULT 0)")
            db.commit()

    def _db(self):
        return closing(sqlite3.connect(self.path, timeout=5))

    @staticmethod
    def _hash(signature):
        return hashlib.sha256(signature.encode("utf-8")).hexdigest()

    def _row(self, rid):
        with self._db() as db:
            return db.execute("SELECT signature,cancelled FROM requests WHERE id=?", (rid,)).fetchone()

    def __bool__(self):
        if self.cache:return True
        with self._db() as db:return db.execute("SELECT 1 FROM requests LIMIT 1").fetchone() is not None

    def lookup(self, rid, signature):
        row = self._row(rid)
        if row is None:
            return None
        digest, cancelled = row
        if cancelled:
            raise self.error(409, "plan_cancelled")
        if not hmac.compare_digest(digest, self._hash(signature)):
            raise self.error(409, "request_conflict")
        prior = self.cache.get(rid)
        if prior is None:
            raise self.error(409, "replay_expired")
        self.cache.move_to_end(rid)
        return prior

    def __setitem__(self, rid, value):
        signature, result = value
        row = self._row(rid)
        digest = self._hash(signature)
        if row is not None and row[1]:
            return  # Cancellation is irrevocable, even for a late provider response.
        if row is not None and not hmac.compare_digest(row[0], digest):
            raise self.error(409, "request_conflict")
        if row is None:
            self._trim(self.capacity - 1)
            if len(self.cache) >= self.capacity:
                raise self.error(429, "request_limit")  # All in flight; never evict them.
            with self._db() as db:
                db.execute("INSERT INTO requests VALUES (?, ?, 0)", (rid, digest))
                db.commit()
        self.cache[rid] = value
        self.cache.move_to_end(rid)
        self._trim(self.capacity)

    def finish_reserved(self, rid, signature, result):
        """Finish an already durable reservation under the owner's lock.

        The terminal response is memory-only. A transient SQLite read lock
        must not strand a provider response that has already returned.
        Cancellation removes the reservation from this cache under the
        same owner lock; never recreate a missing or terminal reservation.
        """
        prior = self.cache.get(rid)
        if prior is None:
            self.lookup(rid, signature)  # Preserve tombstone/expired/conflict errors.
            raise self.error(409, "request_not_reserved")
        if not hmac.compare_digest(self._hash(prior[0]), self._hash(signature)):
            raise self.error(409, "request_conflict")
        if prior[1] is not None or result is None:
            raise self.error(409, "request_not_reserved")
        try:
            row = self._row(rid)
        except sqlite3.OperationalError as exc:
            code = getattr(exc, "sqlite_errorcode", 0)
            if (code & 0xff) not in (sqlite3.SQLITE_BUSY, sqlite3.SQLITE_LOCKED) or self.cache.get(rid) is not prior:
                raise
        else:
            if row is None:
                raise self.error(409, "request_not_reserved")
            if row[1]:
                raise self.error(409, "plan_cancelled")
            if not hmac.compare_digest(row[0], self._hash(signature)):
                raise self.error(409, "request_conflict")
        self.cache[rid] = (signature, result)
        self.cache.move_to_end(rid)
        self._trim(self.capacity)

    def update_finished(self, rid, signature, result):
        """Refresh only a live terminal receipt under the owner's lock.

        Cancellation and LRU eviction remove the cache entry. An update must
        never recreate that entry or reserve a new durable request. SQLite
        records only identity, so refreshing the cached result requires no I/O.
        """
        prior = self.cache.get(rid)
        if prior is None:
            return False
        if not hmac.compare_digest(self._hash(prior[0]), self._hash(signature)):
            raise self.error(409, "request_conflict")
        if prior[1] is None or result is None:
            raise self.error(409, "request_not_finished")
        self.cache[rid] = (signature, result)
        self.cache.move_to_end(rid)
        return True

    def _trim(self, limit):
        for key, (_, result) in list(self.cache.items()):
            if len(self.cache) <= limit:
                break
            if result is not None:
                del self.cache[key]

    def pop(self, rid, default=None):
        # Only called by the owner BEFORE entering external execution, after a
        # retryable validation/busy error. It must not undo cancellations.
        with self._db() as db:
            db.execute("DELETE FROM requests WHERE id=? AND cancelled=0", (rid,))
            db.commit()
        return self.cache.pop(rid, default)

    def peek(self, rid):
        return self.cache.get(rid)

    def cancelled(self, rid):
        row = self._row(rid)
        return bool(row and row[1])

    def cancel(self, rid):
        # Covers a cancel racing ahead of the corresponding plan POST.
        with self._db() as db:
            db.execute("INSERT INTO requests VALUES (?, NULL, 1) ON CONFLICT(id) DO UPDATE SET cancelled=1", (rid,))
            db.commit()
        self.cache.pop(rid, None)

    def known(self, rid):
        return self._row(rid) is not None

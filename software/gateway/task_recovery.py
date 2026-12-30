"""Bounded durable task receipts; recovery never authorizes or replays work."""
from contextlib import contextmanager
import os
from pathlib import Path
import re
import sqlite3
import stat
import threading
import time

RUN_ID = re.compile(r"run-[0-9a-f]{16}\Z")
MAX_HISTORY = 512
VISIBLE_HISTORY = 64
MAX_RECOVERY_RUNS = 4
MAX_RECOVERY_NOTICES = 8
TERMINAL = ("completed", "failed", "cancelled", "unconfirmed")


class RunLease:
    """A kernel-held per-run lock distinguishes live peers from exited processes."""

    def __init__(self, run, *, create=False):
        self.fd = None
        path = Path(run) / ".task-recovery.lock"
        if path.parent.is_symlink() or path.is_symlink():
            raise OSError("Invalid recovery lock path")
        flags = os.O_RDWR | getattr(os, "O_NOFOLLOW", 0) | getattr(os, "O_BINARY", 0)
        before = None
        if create:
            flags |= os.O_CREAT | os.O_EXCL
        else:
            before = path.lstat()
            if not stat.S_ISREG(before.st_mode):
                raise OSError("Invalid recovery lock")
        fd = os.open(path, flags, 0o600)
        try:
            if create:
                os.write(fd, b"1")
            info = os.fstat(fd)
            if (not stat.S_ISREG(info.st_mode) or info.st_size != 1 or
                    (before is not None and (before.st_dev, before.st_ino) != (info.st_dev, info.st_ino))):
                raise OSError("Invalid recovery lock")
            os.lseek(fd, 0, os.SEEK_SET)
            if os.name == "nt":
                import msvcrt
                msvcrt.locking(fd, msvcrt.LK_NBLCK, 1)
            else:
                import fcntl
                fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
            self.fd = fd
        except BaseException:
            os.close(fd)
            raise

    def close(self):
        if self.fd is not None:
            os.close(self.fd)
            self.fd = None

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()

    def __del__(self):
        self.close()


class TaskRecovery:
    """Only record identity, title, and outcome; no arguments or approvals survive."""

    def __init__(self, root, run):
        self.root = Path(root)
        self.run_id = run.name
        self.db = self.root / "personal" / "task-recovery.sqlite"
        if self.db.is_symlink():
            raise OSError("Invalid task recovery database")
        self.lease = RunLease(run, create=True)
        self._recovery_lock = threading.Lock()
        self.last_recovery = -10.0
        try:
            with self.conn(timeout=2) as c:
                c.execute("""CREATE TABLE IF NOT EXISTS task_receipts (
                    run_id TEXT NOT NULL, task_id INTEGER NOT NULL,
                    kind TEXT NOT NULL, title TEXT NOT NULL, state TEXT NOT NULL,
                    started INTEGER NOT NULL, updated INTEGER NOT NULL,
                    notice_pending INTEGER NOT NULL DEFAULT 0,
                    PRIMARY KEY (run_id,task_id))""")
            os.chmod(self.db, 0o600)
        except BaseException:
            self.close()
            raise

    def close(self):
        self.lease.close()

    @contextmanager
    def conn(self, timeout=.1):
        c = sqlite3.connect(self.db, timeout=timeout)
        c.row_factory = sqlite3.Row
        try:
            with c:
                yield c
        finally:
            c.close()

    def begin(self, task):
        """Commit a receipt before a worker can cause a side effect."""
        now = time.time_ns() // 1_000_000
        title = " ".join("".join(ch if ch.isprintable() else " " for ch in task["title"]).split())
        title = title.encode("utf-8", "replace")[:96].decode("utf-8", "ignore")
        with self.conn() as c:
            c.execute("BEGIN IMMEDIATE")
            if c.execute("SELECT COUNT(*) FROM task_receipts").fetchone()[0] >= MAX_HISTORY:
                c.execute("""DELETE FROM task_receipts WHERE rowid IN (
                    SELECT rowid FROM task_receipts WHERE state!='active' AND notice_pending=0
                    ORDER BY updated,run_id,task_id LIMIT 1)""")
            if c.execute("SELECT COUNT(*) FROM task_receipts").fetchone()[0] >= MAX_HISTORY:
                raise OSError("Task recovery capacity exhausted")
            c.execute("INSERT INTO task_receipts VALUES(?,?,?,?, 'active',?,?,0)",
                      (self.run_id, task["id"], task["kind"][:24], title, now, now))

    def finish(self, task_id, state):
        if state not in TERMINAL:
            raise ValueError("Invalid task recovery state")
        with self.conn() as c:
            c.execute("""UPDATE task_receipts SET state=?,updated=?,notice_pending=?
                WHERE run_id=? AND task_id=? AND state='active'""",
                      (state, time.time_ns() // 1_000_000, int(state != "cancelled"), self.run_id, task_id))

    def marked_noticed(self, run_id, task_id):
        with self.conn() as c:
            c.execute("UPDATE task_receipts SET notice_pending=0 WHERE run_id=? AND task_id=?",
                      (run_id, task_id))

    def history(self):
        with self.conn() as c:
            rows = c.execute("""SELECT run_id,task_id,kind,title,state,started,updated
                FROM task_receipts ORDER BY started DESC,run_id,task_id DESC LIMIT ?""",
                             (VISIBLE_HISTORY,)).fetchall()
            return {"current_run": self.run_id, "tasks": [
                {**dict(r), "current_run": r["run_id"] == self.run_id} for r in rows]}

    def recover(self, reminders, *, force=False):
        """Resolve dead runs conservatively and retry the notice outbox.

        A concurrent live Gateway owns the lease and cannot be reclassified.
        Never execute a recovered task, recreate a proposal, or restore an epoch.
        """
        if not self._recovery_lock.acquire(blocking=False):
            return
        try:
            now = time.monotonic()
            if not force and now - self.last_recovery < 5:
                return
            self.last_recovery = now
            with self.conn() as c:
                runs = [r[0] for r in c.execute("""SELECT run_id FROM task_receipts
                    WHERE run_id!=? AND (state='active' OR notice_pending=1)
                    GROUP BY run_id ORDER BY MIN(updated),run_id""", (self.run_id,))]
            processed = 0
            available = MAX_RECOVERY_NOTICES
            for run_id in runs:
                if not RUN_ID.fullmatch(run_id):
                    continue
                try:
                    lease = RunLease(self.root / run_id)
                except OSError:
                    continue  # live peer or unavailable/malformed lock; no unsafe conclusion
                with lease:
                    processed += 1
                    with self.conn() as c:
                        c.execute("""UPDATE task_receipts SET state='unconfirmed',updated=?,notice_pending=1
                            WHERE run_id=? AND state='active'""", (time.time_ns() // 1_000_000, run_id))
                        pending = c.execute("""SELECT task_id,title,state FROM task_receipts
                            WHERE run_id=? AND notice_pending=1 ORDER BY updated LIMIT ?""",
                                            (run_id, available)).fetchall()
                    for row in pending:
                        if reminders.record_task(run_id, {"id":row["task_id"],"title":row["title"],"state":row["state"]}):
                            self.marked_noticed(run_id, row["task_id"])
                            available -= 1
                        else:
                            return  # bounded notification queue is full; retry later
                if processed >= MAX_RECOVERY_RUNS or available <= 0:
                    break
        except (OSError, sqlite3.Error):
            # Persisted outbox survives contention; next snapshot retries.
            pass
        finally:
            self._recovery_lock.release()

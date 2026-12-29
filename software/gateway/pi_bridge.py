"""Owner-local RiOS bridge to the real Pi Durable Node runtime.

Only private inherited stdin/stdout, no HTTP listener, no model-selected process
or device action. The Planner remains the sole authority for execution. A Pi
review receipt is not a capability and cannot be replayed as gateway approval.
"""
from dataclasses import dataclass, field
import copy
import hashlib
import json
import os
from pathlib import Path
import queue
import re
import shutil
import subprocess
import threading
import time

if __package__:
    from .rio_gateway import APIError
else:
    from rio_gateway import APIError

LIMIT = 32 * 1024
PENDING_LIMIT = 16
REQUEST_TIMEOUT = 3.0
PLAN_TIMEOUT = 20.0
MODEL_RESERVATION = 4  # conservative per-turn reservation for injected/shared-budget clients
HEX = re.compile(r"[a-f0-9]{64}\Z")
IDENT = re.compile(r"[A-Za-z0-9_.-]{1,80}\Z")


def strict_json(line):
    def unique(pairs):
        out = {}
        for key, value in pairs:
            if key in out:
                raise ValueError("duplicate key")
            out[key] = value
        return out
    return json.loads(line, object_pairs_hook=unique,
                      parse_constant=lambda _: (_ for _ in ()).throw(ValueError("constant")))


class SidecarRPC:
    """Multiplex bounded calls with request IDs; never route an untrusted command."""

    def __init__(self, command, *, env, cwd):
        self._lock = threading.RLock()
        self._close_lock = threading.Lock()
        self._pending = {}
        self._sending = {}
        self._writes = queue.Queue(maxsize=PENDING_LIMIT)
        self._writing = False
        self._write_aborted = False
        self._next = 0
        self._closed = False
        try:
            self.process = subprocess.Popen(
                command, cwd=str(cwd), env=env, stdin=subprocess.PIPE,
                stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, bufsize=0,
            )
        except OSError:
            raise APIError(503, "pi_runtime_unavailable") from None
        self._reader = threading.Thread(target=self._read, daemon=True, name="rio-pi-rpc")
        self._writer = threading.Thread(target=self._write_loop, daemon=True, name="rio-pi-writer")
        try:
            self._reader.start()
            self._writer.start()
        except RuntimeError:
            self._abort_write()
            self.process.wait()
            self.process.stdin.close()
            self.process.stdout.close()
            if self._reader.is_alive():self._reader.join(timeout=.5)
            raise APIError(503,"pi_runtime_unavailable") from None

    def _disconnect(self):
        """Close admission and wake both response and send waiters."""
        with self._lock:
            self._closed = True
            writing = self._writing
            for waiter in (*self._pending.values(), *self._sending.values()):
                try:waiter.put_nowait(None)
                except queue.Full:pass
            # Discard unsent owner messages as well as their waiters. No call
            # may enqueue a new frame after this admission fence.
            while True:
                try:self._writes.get_nowait()
                except queue.Empty:break
            self._writes.put_nowait(None)
        return writing

    def _abort_write(self):
        # A partially sent frame has an unknown outcome. Stop this private
        # child instead of reusing the stream, resending, or trusting a late
        # reply to have resolved the ambiguous dispatch.
        with self._lock:self._write_aborted=True
        self._disconnect()
        try:
            if self.process.poll() is None:self.process.kill()
        except OSError:pass

    def _write_loop(self):
        try:
            while True:
                item=self._writes.get()
                if item is None:return
                frame,sent=item
                with self._lock:
                    if self._closed:return
                    self._writing=True
                try:
                    remaining=memoryview(frame)
                    while remaining:
                        written=self.process.stdin.write(remaining)
                        if not written:raise BrokenPipeError("sidecar write stopped")
                        remaining=remaining[written:]
                    self.process.stdin.flush()
                    try:sent.put_nowait(True)
                    except queue.Full:pass
                except (OSError,ValueError):
                    self._abort_write()
                    return
                finally:
                    with self._lock:self._writing=False
        finally:self._disconnect()

    def _read(self):
        try:
            while True:
                raw = self.process.stdout.readline(LIMIT + 1)
                if not raw:
                    break
                if len(raw) > LIMIT or not raw.endswith(b"\n"):
                    raise ValueError("frame")
                reply = strict_json(raw)
                if (isinstance(reply, dict) and reply.get("id") is None
                        and reply.get("ok") is False and set(reply) == {"id", "ok", "error"}):
                    continue
                if not isinstance(reply, dict) or set(reply) not in (
                    {"id", "ok", "result"}, {"id", "ok", "error"}
                ) or type(reply["ok"]) is not bool or not isinstance(reply["id"], str):
                    raise ValueError("response")
                if reply["ok"] != ("result" in reply):
                    raise ValueError("response")
                with self._lock:
                    waiter = self._pending.get(reply["id"])
                    if waiter is not None:
                        try:
                            waiter.put_nowait(reply)
                        except queue.Full:
                            pass
        except (OSError, ValueError, UnicodeError, TypeError):
            pass
        finally:
            if self._disconnect():self._abort_write()
            with self._lock:aborted=self._write_aborted
            # The killed child is reaped off the caller's deadline path.
            if aborted:
                try:self.process.wait(timeout=1)
                except subprocess.TimeoutExpired:pass

    def call(self, op, *, scope=None, timeout=REQUEST_TIMEOUT, **fields):
        # All calls originate from our typed host adapter, not HTTP input.
        # The caller timeout covers serialization, queued/blocked send, and
        # response waiting together, not just the final response read.
        deadline=time.monotonic()+timeout
        with self._lock:
            if self._closed or self.process.poll() is not None:
                raise APIError(503, "pi_runtime_unavailable")
            if len(self._pending) >= PENDING_LIMIT:
                raise APIError(429, "pi_busy")
            self._next += 1
            ident = str(self._next)
            waiter = queue.Queue(maxsize=1);sent=queue.Queue(maxsize=1)
            self._pending[ident] = waiter
            self._sending[ident] = sent
        try:
            data = {"id": ident, "op": op, **fields}
            if scope is not None:
                data["scope"] = scope
            frame = (json.dumps(data, ensure_ascii=False, allow_nan=False, separators=(",", ":")) + "\n").encode()
            if len(frame) > LIMIT:
                raise APIError(413, "pi_request_too_large")
            with self._lock:
                if self._closed:raise APIError(503,"pi_runtime_unavailable")
                try:self._writes.put_nowait((frame,sent))
                except queue.Full:raise APIError(429,"pi_busy") from None
            try:written=sent.get(timeout=max(0,deadline-time.monotonic()))
            except queue.Empty:
                self._abort_write()
                raise APIError(504,"pi_runtime_timeout") from None
            if written is not True:raise APIError(503,"pi_runtime_unavailable")
            try:
                reply = waiter.get(timeout=max(0,deadline-time.monotonic()))
            except queue.Empty:
                raise APIError(504, "pi_runtime_timeout") from None
            if reply is None:
                raise APIError(503, "pi_runtime_unavailable")
            if not reply["ok"]:
                # Do not expose SDK diagnostics, paths, or credential errors.
                known = {"request_conflict": 409, "session_capacity": 429,
                         "rpc_busy": 429,
                         "invalid_message": 400, "approval_mismatch": 409,
                         "approval_final": 409, "approval_expired": 409,
                         "model_budget_exhausted": 429, "provider_offline": 503}
                code = reply.get("error")
                if isinstance(code, dict):
                    code = code.get("code")
                if isinstance(code, str) and code in known:
                    raise APIError(known[code], "pi_" + code)
                raise APIError(502, "pi_runtime_error")
            return reply["result"]
        finally:
            with self._lock:
                self._pending.pop(ident, None)
                self._sending.pop(ident, None)

    def close(self):
        with self._close_lock:
            # Never wait for a writer lock before stopping an unresponsive
            # child. Admission closes first, then an active write is broken.
            if self._disconnect():
                self._abort_write()
            else:
                try:self.process.stdin.close()
                except OSError:pass
            try:
                self.process.wait(timeout=2)
            except subprocess.TimeoutExpired:
                self.process.terminate()
                try:
                    self.process.wait(timeout=1)
                except subprocess.TimeoutExpired:
                    self.process.kill()
                    self.process.wait()
            self._writer.join(timeout=1)
            self._reader.join(timeout=1)
            # The sole writer/reader have exited; close both pipe handles.
            # Avoid blocking on an inherited pipe still owned by a descendant.
            if not self._writer.is_alive():self.process.stdin.close()
            if not self._reader.is_alive():self.process.stdout.close()


@dataclass
class Turn:
    rid: str
    scope: str
    io: threading.RLock = field(default_factory=threading.RLock)
    cancelled: bool = False
    released: bool = False
    attempted: bool = False
    submission: int | None = None
    gate: dict | None = None
    settling: bool = False
    steps: int = 1
    seen: set = field(default_factory=set)


class PiPlanProvider:
    endpoint = "owner-local-pi-durable"

    def __init__(self, rpc, *, budget=None, model_provider="deepseek", plan_timeout=PLAN_TIMEOUT):
        self.rpc = rpc
        self.budget = budget
        self.model_provider = model_provider
        self.plan_timeout = max(.1, min(PLAN_TIMEOUT, plan_timeout))
        self.lock = threading.RLock()
        self.turns = {}
        self.scopes = {}
        self.quarantine = set()

    def _reserve(self):
        if self.budget is None or self.model_provider != "deepseek":
            return
        # The native DeepSeek gateway and Pi share an upper bound. We reserve the
        # known per-turn maximum before submission and never refund uncertain calls.
        with self.budget.lock:
            if self.budget.calls + MODEL_RESERVATION > self.budget.max_calls:
                raise APIError(429, "provider_call_limit")
            self.budget.calls += MODEL_RESERVATION

    @staticmethod
    def _scope(cid, epoch):
        if type(epoch) is not int or not IDENT.fullmatch(cid):
            raise APIError(400, "bad_message")
        return f"epoch-{epoch:08x}-" + hashlib.sha256(cid.encode()).hexdigest()[:48]

    def _forget(self, turn):
        with self.lock:
            if self.turns.get(turn.rid) is turn:
                self.turns.pop(turn.rid, None)
            if self.scopes.get(turn.scope) is turn:
                self.scopes.pop(turn.scope, None)

    def _cleanup(self, turn, *, abort=False):
        # Per-turn synchronization prevents a late cancellation cutting the next
        # turn on the same conversation. The scope cannot reopen until release.
        with turn.io:
            if turn.released:
                with self.lock:return turn.scope not in self.quarantine
            uncertain=False
            try:
                if turn.attempted:
                    if abort:
                        try:
                            self.rpc.call("cancel", scope=turn.scope)
                        except Exception:
                            uncertain=True
                    try:
                        self.rpc.call("release", scope=turn.scope)
                    except Exception:
                        uncertain=True
            finally:
                if uncertain:
                    # Any late approval or cancellation could otherwise attach to
                    # a future turn. New gateway epoch gets new scope identities.
                    with self.lock:
                        self.quarantine.add(turn.scope)
                turn.released = True
                self._forget(turn)
            return not uncertain

    def _check_live(self, turn, cancelled):
        if turn.cancelled or turn.released or cancelled():
            raise APIError(409, "plan_cancelled")

    @staticmethod
    def _parse_gate(pending):
        if not isinstance(pending, list) or len(pending) > 1:
            raise APIError(502, "pi_multiple_or_invalid_reviews")
        if not pending:
            return None
        row = pending[0]
        if not isinstance(row, dict) or set(row) != {"taskId", "digest", "action", "target", "expires"}:
            raise APIError(502, "pi_invalid_review")
        if (type(row["taskId"]) is not int or row["taskId"] < 1
            or not isinstance(row["digest"], str) or not HEX.fullmatch(row["digest"])
            or not isinstance(row["action"], str) or not IDENT.fullmatch(row["action"])
            or not isinstance(row["target"], str) or not 1 <= len(row["target"].encode("utf-8")) <= 128
            or type(row["expires"]) not in (int, float) or row["expires"] <= time.time() * 1000
            or row["expires"] > time.time() * 1000 + 100_000):
            raise APIError(502, "pi_invalid_review")
        return copy.deepcopy(row)

    def choose_scoped(self, messages, *, cid, rid, epoch, cancelled):
        # Only an explicit owner skill invocation may read the selected local file.
        # The Planner still validates proposal targets against the original user message.
        from gateway.owner_skills import expand,SkillError
        try:prepared=expand(messages[-1]["content"])
        except SkillError as e:raise APIError(e.status,e.code) from None
        scope = self._scope(cid, epoch)
        self.expire_old()
        with self.lock:
            if scope in self.quarantine or len(self.quarantine)>=128:
                raise APIError(503,"pi_scope_quarantined")
            if scope in self.scopes:
                raise APIError(409, "pi_scope_busy")
            turn = Turn(rid, scope)
            self.turns[rid] = self.scopes[scope] = turn
        try:
            with turn.io:
                self._check_live(turn, cancelled)
                self._reserve()
                # Pi owns persisted conversation context; only the new explicit
                # user message crosses the process boundary (no gateway history duplication).
                turn.attempted=True
                receipt = self.rpc.call("submit", scope=scope, request_id=rid, message=prepared)
                if (not isinstance(receipt, dict) or receipt.get("requestId") != rid
                    or type(receipt.get("id")) is not int or receipt["id"] < 1):
                    raise APIError(502, "pi_invalid_receipt")
                turn.submission = receipt["id"]
            started=time.monotonic()
            end = started + self.plan_timeout
            while time.monotonic() < end:
                with turn.io:
                    self._check_live(turn, cancelled)
                    gate = self._parse_gate(self.rpc.call("pending", scope=scope))
                    if gate:
                        turn.gate = gate
                        turn.seen.add((gate["action"],gate["target"]))
                        self._check_live(turn, cancelled)
                        return {"pi_action": gate["action"], "pi_target": gate["target"]}
                    status = self.rpc.call("status", scope=scope, submission_id=turn.submission)
                    if not isinstance(status, dict) or not isinstance(status.get("status"), str):
                        raise APIError(502, "pi_invalid_status")
                    if status["status"] == "done":
                        text = status.get("text")
                        if not isinstance(text, str) or not text or len(text) > 8192:
                            raise APIError(502, "pi_invalid_text")
                        self._check_live(turn, cancelled)
                        self._cleanup(turn)
                        return {"text": text}
                    if status["status"] in {"failed", "aborted", "cancelled", "withdrawn", "unanswered"}:
                        raise APIError(502, "pi_submission_failed")
                time.sleep(.02 if time.monotonic()-started<.6 else .10)
            raise APIError(504, "pi_plan_timeout")
        except BaseException:
            self._cleanup(turn, abort=True)
            raise

    def ttl(self, rid):
        with self.lock:
            turn = self.turns.get(rid)
            if not turn or not turn.gate:
                return None
            # Round down; the outer gateway never approves beyond Pi's gate.
            return max(0, int((turn.gate["expires"] - time.time() * 1000) / 1000))

    def cancel_request(self, rid):
        with self.lock:
            turn = self.turns.get(rid)
            if turn:
                turn.cancelled = True
        if turn:
            return self._cleanup(turn, abort=True)
        return True

    def expire_old(self):
        with self.lock:
            ids = [rid for rid, turn in self.turns.items() if turn.gate
                   and turn.gate["expires"] <= time.time()*1000 and not turn.settling]
        for rid in ids:
            self.cancel_request(rid)

    def finish_request(self, rid, *, allow):
        """Called only after the authoritative gateway decided and committed.

        Signal Pi's exact *review receipt* separately. It cannot dispatch a real
        action, and any extra tool request from the model is cancelled.
        """
        with self.lock:
            turn = self.turns.get(rid)
            if not turn or not turn.gate or turn.cancelled or turn.settling:
                return
            turn.settling = True
        # Do not block the watch's approval acknowledgement on model settlement.
        def settle():
            try:
                with turn.io:
                    if turn.released or turn.cancelled:
                        return
                    row = turn.gate
                    self.rpc.call("decision", scope=turn.scope, task_id=row["taskId"],
                                  digest=row["digest"], allow=allow)
                end = time.monotonic() + 8
                while time.monotonic() < end:
                    with turn.io:
                        if turn.released or turn.cancelled:
                            return
                        pending = self.rpc.call("pending", scope=turn.scope)
                        if isinstance(pending, list) and any(isinstance(x, dict) and x.get("taskId") != row["taskId"] for x in pending):
                            break
                        status = self.rpc.call("status", scope=turn.scope, submission_id=turn.submission)
                        if isinstance(status, dict) and status.get("status") in {"done", "aborted", "failed", "withdrawn", "unanswered"}:
                            self._cleanup(turn)
                            return
                    time.sleep(.10)
            except (APIError, OSError):
                pass
            finally:
                self._cleanup(turn, abort=True)
        threading.Thread(target=settle, daemon=True, name="rio-pi-settlement").start()

    def has_turn(self, rid):
        with self.lock:
            return rid in self.turns

    def settle_verified(self, rid, *, allow, outcome, next_review, ended, observed, declined_state="rejected"):
        """Park the same Pi submission until the trusted gateway observes a
        terminal result. Only state + verified-artifact boolean cross into Pi.
        Never resend an uncertain dispatch; each next step has a new exact gate.
        """
        with self.lock:
            turn = self.turns.get(rid)
            if not turn or not turn.gate or turn.cancelled or turn.settling:
                return
            turn.settling=True
        def settle():
            handed_off=False
            final_state="unconfirmed"
            final_text=""
            try:
                with turn.io:
                    if turn.released or turn.cancelled:return
                    row=turn.gate
                result=None
                if allow:
                    # The original Pi signal has an absolute deadline. Stop
                    # collecting before it; a slow companion can finish on its
                    # task card but must not trigger an unconfirmed next action.
                    deadline=min(time.monotonic()+60,
                                 time.monotonic()+max(0,(row["expires"]-time.time()*1000)/1000-2))
                    while time.monotonic()<deadline and not turn.cancelled:
                        result=outcome()
                        if result is not None:break
                        time.sleep(.01)
                    if result is None:result={"state":"unconfirmed","artifact_verified":False}
                    observed(result)
                with turn.io:
                    if turn.released or turn.cancelled:return
                    if allow:
                        self.rpc.call("result",scope=turn.scope,task_id=row["taskId"],digest=row["digest"],outcome=result)
                    else:
                        self.rpc.call("decision",scope=turn.scope,task_id=row["taskId"],digest=row["digest"],allow=False)
                final_state=result["state"] if allow else declined_state
                started=time.monotonic();end=started+self.plan_timeout
                while time.monotonic()<end:
                    with turn.io:
                        if turn.released or turn.cancelled:return
                        gate=self._parse_gate(self.rpc.call("pending",scope=turn.scope))
                        if gate and gate["taskId"]!=row["taskId"]:
                            key=(gate["action"],gate["target"])
                            if final_state!="completed" or turn.steps>=2 or key in turn.seen:
                                final_state="stopped";break
                            turn.gate=gate;turn.steps+=1;turn.seen.add(key);turn.settling=False
                            # The callback validates against the original user
                            # message and atomically publishes the next approval.
                            next_review(gate)
                            handed_off=True
                            return
                        status=self.rpc.call("status",scope=turn.scope,submission_id=turn.submission)
                        if isinstance(status,dict) and status.get("status")=="done":
                            value=status.get("text")
                            if isinstance(value,str):final_text=value[:8192]
                            self._cleanup(turn)
                            return
                        if isinstance(status,dict) and status.get("status") in {"aborted","failed","withdrawn","unanswered","cancelled"}:
                            final_state="stopped";break
                    time.sleep(.02 if time.monotonic()-started<.6 else .10)
                else:
                    final_state="unconfirmed"
            except (APIError,OSError,ValueError,TypeError,KeyError):
                final_state="unconfirmed"
            finally:
                if not handed_off:
                    self._cleanup(turn,abort=True)
                    ended("cancelled" if turn.cancelled else final_state,final_text)
        threading.Thread(target=settle,daemon=True,name="rio-pi-verified-settlement").start()

    def close(self):
        with self.lock:
            turns = list(self.turns)
        for rid in turns:
            self.cancel_request(rid)
        self.rpc.close()


def local_provider(workspace, shared_budget, *, model_provider="deepseek", model=None, credential_store=None):
    """Explicit owner invocation only; no ambient secrets or package installs."""
    root = Path(workspace).expanduser().resolve()
    storage = root / "pi-durable"
    storage.mkdir(mode=0o700, parents=True, exist_ok=True)
    if storage.is_symlink() or not storage.is_dir():
        raise ValueError("Pi storage must be a real owner-local directory")
    if os.name != "nt" and storage.stat().st_mode & 0o077:
        raise ValueError("Pi storage must have owner-only permissions (0700)")
    if model_provider not in ("deepseek", "openai-codex"):
        raise ValueError("Pi model provider must be deepseek or openai-codex")
    if model_provider == "openai-codex" and (not model or not credential_store):
        raise ValueError("Codex Pi mode requires an explicitly selected model and Pi credential store")
    if model_provider == "deepseek" and not getattr(shared_budget, "endpoint", ""):
        raise ValueError("DeepSeek credentials required for live Pi mode")
    # Explicitly select fixed local executable + checked-in runner; no shell.
    node = shutil.which("node")
    runner = Path(__file__).resolve().parent / "pi_agent" / "src" / "rpc.mjs"
    if not node or not runner.is_file():
        raise ValueError("Pi runtime unavailable: install pinned gateway/pi_agent dependencies")
    # Minimal allowlist: no gateway token, connector secrets, proxy credentials, or
    # unrelated process settings. Provider credentials stay on the owner host.
    env = {k: os.environ[k] for k in ("PATH", "HOME", "USERPROFILE", "SYSTEMROOT",
           "SystemRoot", "TEMP", "TMP", "LANG", "LC_ALL", "SSL_CERT_FILE", "SSL_CERT_DIR")
           if k in os.environ}
    env.update(RIO_PI_STORAGE=str(storage), RIO_PI_ENABLE_LIVE="1", RIO_PI_PROVIDER=model_provider,
               RIO_PI_MODEL=model or getattr(shared_budget, "model", "deepseek-flash"))
    reserved=0
    if model_provider == "deepseek":
        env["DEEPSEEK_API_KEY"] = shared_budget.token
        # Partition the existing budget before spawning. The Node provider
        # counts actual invocations (including retries), and legacy DS accesses
        # are limited by the remaining Python balance. Never double-spend.
        with shared_budget.lock:
            remaining=shared_budget.max_calls-shared_budget.calls
            reserved=remaining//2
            if reserved<1:raise ValueError("No remaining shared DeepSeek budget for Pi")
            shared_budget.calls+=reserved
        env["RIO_PI_MAX_MODEL_CALLS"]=str(reserved)
    else:
        # The owner creates the private store through Pi's own login tool.
        # This path is an explicit local choice, not inferred from browser/app data.
        store=Path(credential_store).expanduser()
        if not store.is_absolute() or not store.is_dir() or store.is_symlink():
            raise ValueError("OpenAI subscription requires a real explicit Pi credential-store directory")
        env["RIO_PI_CREDENTIAL_STORE"] = str(store)
    # The optional Codex provider uses only the explicit Pi-owned auth mechanism;
    # never fetch or copy account credentials from other programs.
    rpc=None
    try:
        rpc=SidecarRPC([node,str(runner)],env=env,cwd=runner.parents[1])
        # Auth/catalog startup is checked before serving. Asking for pending
        # reviews creates no prompt, paid request or connector action.
        if rpc.call("pending",scope="startup-check",timeout=10)!=[]:
            raise APIError(503,"pi_startup_unexpected_state")
        rpc.call("release",scope="startup-check")
    except (APIError,OSError):
        if rpc:rpc.close()
        # No model request was submitted, so the unused startup reservation
        # may be returned safely.
        if reserved:
            with shared_budget.lock:shared_budget.calls-=reserved
        raise ValueError("Pi runtime/provider unavailable; verify pinned dependencies and owner login") from None
    provider=PiPlanProvider(rpc,model_provider=model_provider)
    provider.reserved_calls=reserved
    return provider


def compatible_provider(workspace, candidate):
    """Each explicitly configured profile gets an isolated actual Pi runtime.
    No fallback to another model and no credentials in the gateway transcript.
    """
    import secrets
    storage=Path(workspace)/("compatible-"+secrets.token_hex(12))
    storage.mkdir(mode=0o700,parents=True)
    node=shutil.which("node")
    runner=Path(__file__).resolve().parent/"pi_agent"/"src"/"rpc.mjs"
    if not node or not runner.is_file():raise ValueError("Pi runtime unavailable")
    env={k:os.environ[k] for k in ("PATH","HOME","USERPROFILE","SYSTEMROOT","SystemRoot","TEMP","TMP","LANG","LC_ALL","SSL_CERT_FILE","SSL_CERT_DIR") if k in os.environ}
    env.update(RIO_PI_STORAGE=str(storage),RIO_PI_ENABLE_LIVE="1",RIO_PI_PROVIDER="compatible",
               RIO_PI_MODEL=candidate.model,RIO_PI_COMPAT_BASE=candidate.endpoint.removesuffix("/chat/completions"),
               RIO_PI_COMPAT_KEY=candidate._key,RIO_PI_MAX_MODEL_CALLS="64")
    rpc=SidecarRPC([node,str(runner)],env=env,cwd=runner.parents[1])
    provider=PiPlanProvider(rpc,model_provider="compatible",plan_timeout=8)
    provider.model=candidate.model
    try:
        if rpc.call("pending",scope="startup-check",timeout=10)!=[]:raise ValueError("unexpected reviews")
        rpc.call("release",scope="startup-check")
        # Test actual SDK streaming with a tiny owner-authorized connectivity
        # prompt. A tool response from the probe is never dispatched.
        check=provider.choose_scoped([{"role":"user","content":"Reply OK."}],cid="startup-probe",rid="startup-probe",epoch=1,cancelled=lambda:False)
        if "text" not in check:raise ValueError("model did not return text")
        provider.plan_timeout=PLAN_TIMEOUT
    except (APIError,OSError,ValueError):
        provider.close()
        raise ValueError("Pi compatible model unavailable") from None
    return provider

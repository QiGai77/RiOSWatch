"""DeepSeek tool selection with immutable, explicit-owner approval. No tool execution by model."""
from __future__ import annotations

import copy
from collections import OrderedDict
import hashlib
import json
import re
import secrets
import threading
import time

from pathlib import Path
import sys

_SOFTWARE_DIR = str(Path(__file__).resolve().parents[1])
if _SOFTWARE_DIR not in sys.path:
    sys.path.insert(0, _SOFTWARE_DIR)
from gateway.http_utils import register_gateway_module

register_gateway_module(__name__, "agent_planner")

from gateway.approval_fsm import (
    MAX_PROPOSALS, PERSONAL_SCOPE_RE, READ_ONLY_ACTIONS,
    CancelReceiptStore, Proposal, ProposalStore, TrustPolicyStore,
    verify_decision_payload, verify_proposal_digest,
)
from gateway.fast_path import execute_fast_path, match_fast_path
from gateway.lifecycle import RequestLedger
from gateway.pi_orchestrator import PiRunOrchestrator
from gateway.planner_async import AsyncPlanCoordinator, plan_notice_id
from gateway.http_utils import (
    APIError, REQUEST, bounded_context, bounded_history,
    checked_id, checked_name, context_size, publish_json_archive,
    replace_verified_json_settings, valid_voice_transcript,
)
from gateway.tool_executor import (
    CAPABILITIES, NAME_SCHEMA, STEPS_SCHEMA, SYSTEM,
    execute_approved_proposal, parse_json_strict, schema,
    tool_schemas, unique_dict, validate_call, validate_pi_call,
    verify_explicit_user_inputs,
)

MAX_PLANS = 128

_VOICE_CID_RE = re.compile(r"rio-[0-9a-f]{8}-[0-9a-f]{8}\Z")
_MUTATING_FAST_INTENTS = frozenset({"quick_reminder", "stop_task", "stop_all_tasks"})
_CANCELLABLE_SIG_PREFIXES = (
    '["plan",',
    '["connect",',
    '["native-agent-draft",',
    '["profile",',
)
_ALLOWED_MODEL_PROVIDERS = frozenset({"deepseek", "openai-codex", "fixture", "compatible"})
_ALLOWED_PLAN_FIELDS = frozenset({"request_id", "session_epoch", "message", "conversation_id"})


class DeepSeekPlanProvider:
    """Reuse actual configured DS transport and shared per-process call budget."""

    def __init__(self, provider):
        self.provider = provider
        self.last_usage = None

    @property
    def endpoint(self):
        return (
            getattr(self.provider, "endpoint", "")
            if callable(getattr(self.provider, "post", None))
            else ""
        )

    def choose(self, messages):
        self.last_usage = None
        if not self.endpoint:
            raise APIError(503, "provider_offline")
        body = json.dumps(
            {
                "model": self.provider.model,
                "messages": [{"role": "system", "content": SYSTEM}] + messages,
                "tools": tool_schemas(),
                "tool_choice": "auto",
                "max_tokens": 512,
                "stream": False,
                "thinking": {"type": "disabled"},
            },
            ensure_ascii=False,
        ).encode()
        try:
            raw = self.provider.post(
                "/chat/completions", body, "application/json", 256 * 1024, "application/json"
            )
            result = json.loads(raw, object_pairs_hook=unique_dict)
            usage = result.get("usage", {})
            total = usage.get("total_tokens") if isinstance(usage, dict) else None
            self.last_usage = total if type(total) is int and 0 <= total <= 10_000_000 else None
            choice = result["choices"][0]
            message = choice["message"]
            if choice.get("finish_reason") not in ("stop", "tool_calls"):
                raise APIError(502, "invalid_tool_plan")
            calls = message.get("tool_calls") or []
            if calls:
                if (
                    choice.get("finish_reason") != "tool_calls"
                    or not isinstance(calls, list)
                    or len(calls) != 1
                ):
                    raise APIError(502, "invalid_tool_plan")
                call = calls[0]
                if call.get("type") != "function":
                    raise APIError(502, "invalid_tool_plan")
                function = call["function"]
                return {
                    "tool": function["name"],
                    "args": parse_json_strict(function["arguments"]),
                }
            if choice.get("finish_reason") != "stop":
                raise APIError(502, "invalid_tool_plan")
            return {"text": message["content"]}
        except (ValueError, KeyError, IndexError, TypeError, AttributeError):
            raise APIError(502, "invalid_tool_plan") from None


class Planner:
    """Orchestrates model planning, local fast-paths, approval FSM, and tool dispatch."""

    def __init__(
        self,
        gateway,
        provider=None,
        ttl_seconds=90,
        clock=time.monotonic,
        wall=time.time,
        companion=None,
    ):
        self.gateway = gateway
        self.provider = provider if provider is not None else DeepSeekPlanProvider(gateway.provider)
        self.ttl = max(1, min(300, ttl_seconds))
        self.lock = threading.RLock()
        self.profiles = {}

        from gateway.watch_profile import load_preferences

        self.watch_preferences = load_preferences(gateway.profile_dir)
        if self.watch_preferences:
            gateway.watch_voice = self.watch_preferences["voice"]

        self._fsm = ProposalStore(gateway.run, clock=clock, wall=wall)
        self.proposals = self._fsm.proposals
        self.states = self._fsm.states
        self.tasks = self._fsm.tasks
        self.plan_ids = self._fsm.plan_ids
        self.plan_conversations = self._fsm.plan_conversations
        self.companion_refs = self._fsm.companion_refs

        self._cancels = CancelReceiptStore()
        self.cancel_results = self._cancels.results
        self.cancel_pending = self._cancels.pending

        self._trust_policy = TrustPolicyStore(self.gateway.run / "trust-policy.json")

        self.requests = RequestLedger(gateway.run, "planner-replay", MAX_PLANS, APIError)
        self.histories = OrderedDict()
        self.active_providers = {}
        self.watch_model_cid = None
        self.max_parallel = 4
        self.busy = set()
        self.companion = companion

        self._pi = PiRunOrchestrator(self)
        self.pi_runs = self._pi.runs

        self._async = AsyncPlanCoordinator(self, max_plans=MAX_PLANS)
        self.async_plans = self._async.plans
        self.async_requests = self._async.requests

        self.watch_provider_calls = 0
        self.watch_reported_tokens = 0
        self.watch_token_reports = 0
        self.watch_last_provider_ms = 0
        self.watch_local_calls = 0

    @property
    def clock(self):
        return self._fsm.clock

    @clock.setter
    def clock(self, value):
        self._fsm.clock = value

    @property
    def wall(self):
        return self._fsm.wall

    @wall.setter
    def wall(self, value):
        self._fsm.wall = value

    @property
    def next_id(self) -> int:
        return self._fsm.next_id

    @next_id.setter
    def next_id(self, value: int):
        self._fsm.next_id = value

    @property
    def auto_approve_readonly(self) -> set[str]:
        return self._trust_policy.actions

    @auto_approve_readonly.setter
    def auto_approve_readonly(self, value: set[str]):
        self._trust_policy.actions = value

    # ── Status & policy ──────────────────────────────────────────────────

    def watch_ui_summary(self):
        with self.lock:
            provider = self.profiles.get(self.watch_model_cid, {}).get("provider", self.provider)
            model = getattr(provider, "model", None) or getattr(
                getattr(provider, "provider", None), "model", ""
            )
            return {
                "available": True,
                "provider_calls": self.watch_provider_calls,
                "local_calls": self.watch_local_calls,
                "token_reports": self.watch_token_reports,
                "reported_tokens": self.watch_reported_tokens,
                "last_provider_ms": self.watch_last_provider_ms,
                "readonly_auto_count": len(self.auto_approve_readonly),
                "provider_ready": bool(getattr(provider, "endpoint", "")),
                "model": str(model)[:63],
                "voice": self.watch_preferences.get("voice", "stella"),
            }

    @property
    def _trust_path(self):
        return self._trust_policy.path

    @_trust_path.setter
    def _trust_path(self, value):
        self._trust_policy.path = value

    def _load_trust_policy(self):
        return self._trust_policy._load()

    def _save_trust_policy(self, actions):
        self._trust_policy.save(actions)

    def trust_policy(self):
        with self.lock:
            return self._trust_policy.snapshot()

    def set_trust_policy(self, data):
        clean = self._trust_policy.validate_update(data)
        with self.lock:
            return self._trust_policy.apply_update(clean)

    # ── Shared helpers & FSM hooks ───────────────────────────────────────

    def _validate_pi_call(self, action, target, messages):
        return validate_pi_call(self.gateway, action, target, messages)

    def _epoch(self, epoch):
        if type(epoch) is not int or epoch != self.gateway.epoch:
            raise APIError(409, "session_mismatch")

    def _request(self, rid, signature):
        if not isinstance(rid, str) or not REQUEST.fullmatch(rid):
            raise APIError(400, "bad_request_id")
        prior = self.requests.lookup(rid, signature)
        if prior is not None:
            _, result = prior
            if result is None:
                raise APIError(409, "request_in_progress")
            if isinstance(result, APIError):
                raise APIError(result.status, result.code)
            return copy.deepcopy(result)
        self.requests[rid] = (signature, None)
        return None

    def _on_proposal_expired(self, _pid, source):
        self._pi.mark_expired_locked(source)
        self._retire_plan_notice_locked(source)
        cancel_provider = getattr(self.active_providers.pop(source, None), "cancel_request", None)
        if callable(cancel_provider):
            def release():
                try:
                    cancel_provider(source)
                except Exception:
                    pass

            try:
                threading.Thread(
                    target=release, daemon=True, name="rio-expired-review"
                ).start()
            except RuntimeError:
                pass

    def _make_proposal_room(self):
        self._fsm.make_room(
            max_proposals=MAX_PROPOSALS,
            pi_runs=self.pi_runs,
            on_expire=self._on_proposal_expired,
        )

    def _current(self, pid):
        return self._fsm.current(
            pid, pi_runs=self.pi_runs, on_expire=self._on_proposal_expired
        )

    def _notify(self):
        # Called only WITHOUT planner lock, avoiding lock-order inversion with Gateway.snapshot.
        with self.gateway.cv:
            self.gateway.bump()

    def snapshot(self):
        with self.lock:
            return self._fsm.snapshot(
                pi_runs=self.pi_runs, on_expire=self._on_proposal_expired
            )

    def get(self, proposal_id, epoch):
        self._epoch(epoch)
        checked_id(proposal_id)
        with self.lock:
            return {"ok": True, "proposal": self._current(proposal_id)}

    def companion_jobs(self):
        with self.lock:
            return list(self.companion_refs.items())

    @staticmethod
    def _plan_notice_id(rid):
        return plan_notice_id(rid)

    def _retire_plan_notice_locked(self, rid):
        self._async.retire_notice(rid)

    def _push_auto_approve_notice(self, pid, action):
        self._async.push_auto_approve_notice(pid, action)

    def _store_cancel_result_locked(self, rid, result, pending=False):
        self._cancels.store(rid, result, capacity=self.requests.capacity, pending=pending)

    # ── Cancellation ─────────────────────────────────────────────────────

    def cancel(self, data):
        if not isinstance(data, dict) or set(data) != {"request_id", "session_epoch"}:
            raise APIError(400, "bad_fields")
        self._epoch(data["session_epoch"])
        rid = data["request_id"]
        if (
            not isinstance(rid, str)
            or not REQUEST.fullmatch(rid)
            or PERSONAL_SCOPE_RE.fullmatch(rid)
        ):
            raise APIError(400, "bad_request_id")

        changed, early_reply, cancel_provider = self._cancel_locked(rid)
        if early_reply is not None:
            return early_reply
        if changed:
            self._notify()
        return self._finish_provider_cancel(rid, cancel_provider)

    def _cancel_locked(self, rid):
        with self.lock:
            if self.requests.cancelled(rid):
                return False, self._cancels.get(rid), None
            if len(self.cancel_pending) >= self.requests.capacity:
                raise APIError(429, "cancel_limit")

            was_pi, changed = self._pi.cancel_active_locked(rid)
            if not was_pi:
                completed, proposal_changed = self._cancel_non_pi_request_locked(rid)
                if completed:
                    return False, {"ok": True, "status": "completed"}, None
                changed = proposal_changed

            self.requests.cancel(rid)
            self._async.mark_cancelled_locked(rid)
            cancel_provider = getattr(
                self.active_providers.pop(rid, None), "cancel_request", None
            )
            if callable(cancel_provider):
                self._store_cancel_result_locked(
                    rid,
                    {"ok": True, "status": "cancelled", "provider_cancel": "unconfirmed"},
                    pending=True,
                )
            else:
                self._store_cancel_result_locked(rid, {"ok": True, "status": "cancelled"})
            return changed, None, cancel_provider

    def _cancel_non_pi_request_locked(self, rid):
        for pid, source in self.plan_ids.items():
            if source == rid:
                if self._current(pid)["state"] == "pending":
                    self.states[pid] = "cancelled"
                    return False, True
                return True, False
        prior = self.requests.peek(rid)
        if prior is not None:
            # Never cancel unrelated decision requests or undo execution.
            if not prior[0].startswith(_CANCELLABLE_SIG_PREFIXES) or prior[1] is not None:
                return True, False
        elif self.requests.known(rid):
            return True, False
        return False, False

    def _finish_provider_cancel(self, rid, cancel_provider):
        result = {"ok": True, "status": "cancelled"}
        if callable(cancel_provider):
            try:
                if cancel_provider(rid) is False:
                    result["provider_cancel"] = "unconfirmed"
            except Exception:
                result["provider_cancel"] = "unconfirmed"
            with self.lock:
                self._store_cancel_result_locked(rid, result)
        return result

    # ── Planning ─────────────────────────────────────────────────────────

    def _validate_plan_fields(self, data, *, require_valid_rid=False):
        if not isinstance(data, dict) or set(data) - _ALLOWED_PLAN_FIELDS:
            raise APIError(400, "bad_fields")
        self._epoch(data.get("session_epoch"))
        message = data.get("message")
        cid = data.get("conversation_id", "default")
        rid = data.get("request_id")
        if (
            not isinstance(message, str)
            or not 1 <= len(message) <= 4096
            or not isinstance(cid, str)
            or not REQUEST.fullmatch(cid)
            or (require_valid_rid and (not isinstance(rid, str) or not REQUEST.fullmatch(rid)))
        ):
            raise APIError(400, "bad_message")
        if PERSONAL_SCOPE_RE.fullmatch(cid) or (
            isinstance(rid, str) and PERSONAL_SCOPE_RE.fullmatch(rid)
        ):
            raise APIError(400, "reserved_personal_scope")
        return rid, cid, message

    def _run_fast_path(self, rid, cid, signature, fast_intent):
        intent = fast_intent[0] if isinstance(fast_intent, tuple) else fast_intent

        def finish_fast():
            try:
                fast = execute_fast_path(self.gateway, fast_intent, wall=self.wall)
                reply = {
                    "ok": True,
                    "text": fast["text"],
                    "proposal": None,
                    "fast_path": fast["intent"],
                    "engine": "local",
                }
            except Exception as exc:
                error = exc if isinstance(exc, APIError) else APIError(502, "fast_path_failed")
                with self.lock:
                    self.requests.finish_reserved(rid, signature, error)
                raise error from None
            with self.lock:
                self.requests.finish_reserved(rid, signature, copy.deepcopy(reply))
                if cid.startswith("watch-"):
                    self.watch_local_calls = min(2147483647, self.watch_local_calls + 1)
            return reply

        if intent in _MUTATING_FAST_INTENTS:
            with self.gateway.cv, self.lock:
                replay = self._request(rid, signature)
                if replay is not None:
                    return replay
                return finish_fast()
        with self.lock:
            replay = self._request(rid, signature)
            if replay is not None:
                return replay
        return finish_fast()

    def _prepare_plan_turn(self, rid, cid, message, signature):
        with self.lock:
            profile = self.profiles.get(cid, {}).copy()
            if cid.startswith("watch-") and self.watch_preferences and not profile.get("style"):
                from gateway.watch_profile import preference_style

                profile["style"] = preference_style(self.watch_preferences)
            provider = profile.get("provider", self.provider)
            replay = self._request(rid, signature)
            if replay is not None:
                if replay.get("proposal"):
                    replay["proposal"] = self._current(replay["proposal"]["id"])
                return replay, None, None, None

            if not provider.endpoint:
                self.requests.pop(rid, None)
                raise APIError(503, "provider_offline")
            if self._fsm.has_active_for_conversation(
                cid, pi_runs=self.pi_runs, on_expire=self._on_proposal_expired
            ):
                self.requests.pop(rid, None)
                raise APIError(409, "approval_pending")
            if self._pi.has_active_for_conversation_locked(cid):
                self.requests.pop(rid, None)
                raise APIError(409, "conversation_busy")

            self._fsm.expire_all(pi_runs=self.pi_runs, on_expire=self._on_proposal_expired)
            if (
                cid in self.busy
                or len(self.busy) >= self.max_parallel
                or len(self.active_providers) >= self.max_parallel
            ):
                self.requests.pop(rid, None)
                raise APIError(409, "conversation_busy")

            self.busy.add(cid)
            self.active_providers[rid] = provider
            if cid not in self.histories and len(self.histories) >= 16:
                for old in list(self.histories):
                    if old not in self.busy:
                        self.histories.pop(old)
                        break
            self.histories.setdefault(cid, [])
            self.histories.move_to_end(cid)
            messages = bounded_context(self.histories[cid], {"role": "user", "content": message})
            return None, provider, profile, messages

    def _invoke_provider(self, provider, profile, cid, rid, messages):
        prepared = copy.deepcopy(messages)
        if profile.get("style"):
            prepared[-1]["content"] += "\n\n[Response preferences] " + profile["style"]
        choose_scoped = getattr(provider, "choose_scoped", None)
        watch_start = time.monotonic()
        if callable(choose_scoped):
            def cancelled():
                with self.lock:
                    return self.requests.cancelled(rid)

            scope_gen = profile.get("generation")
            scoped_cid = (
                "scope-" + hashlib.sha256((cid + ":" + scope_gen).encode()).hexdigest()
                if scope_gen
                else cid
            )
            decision = choose_scoped(
                prepared, cid=scoped_cid, rid=rid, epoch=self.gateway.epoch, cancelled=cancelled
            )
        else:
            try:
                decision = provider.choose(prepared)
            except Exception:
                if "provider" not in profile:
                    raise
                raise APIError(502, "inference_failed") from None

        if cid.startswith("watch-"):
            self._record_watch_metrics(provider, watch_start)
        return decision, callable(choose_scoped)

    def _record_watch_metrics(self, provider, watch_start):
        with self.lock:
            self.watch_provider_calls = min(2147483647, self.watch_provider_calls + 1)
            self.watch_last_provider_ms = min(
                600000, max(0, round((time.monotonic() - watch_start) * 1000))
            )
            total = getattr(provider, "last_usage", None)
            if type(total) is int and 0 <= total <= 10_000_000:
                self.watch_token_reports = min(2147483647, self.watch_token_reports + 1)
                self.watch_reported_tokens = min(
                    2147483647, self.watch_reported_tokens + total
                )

    def _create_plan_proposal(self, decision, provider, cid, rid, message, messages, is_scoped):
        if set(decision) == {"pi_action", "pi_target"}:
            target, action, scope, params = self._validate_pi_call(
                decision["pi_action"], decision["pi_target"], [{"role": "user", "content": message}]
            )
        else:
            target, action, scope, params = validate_call(decision["tool"], decision["args"])
        verify_explicit_user_inputs(action, params, message, messages, is_scoped=is_scoped)

        with self.lock:
            if self.requests.cancelled(rid):
                raise APIError(409, "plan_cancelled")
            ttl = self.ttl
            ttl_provider = getattr(provider, "ttl", None)
            if is_scoped and callable(ttl_provider):
                remaining = ttl_provider(rid)
                if remaining is not None:
                    if remaining <= 0:
                        raise APIError(409, "pi_approval_expired")
                    ttl = min(ttl, remaining)
            proposal, visible = self._fsm.create(
                session_epoch=self.gateway.epoch,
                target=target,
                action=action,
                scope=scope,
                params=params,
                ttl=ttl,
                rid=rid,
                cid=cid,
                max_proposals=MAX_PROPOSALS,
                pi_runs=self.pi_runs,
                on_expire=self._on_proposal_expired,
            )
            reply = {
                "ok": True,
                "text": (
                    "Owner approval required." if visible else "Approval queued; check Tasks."
                ),
                "proposal": self._current(proposal.id) if visible else None,
            }
            if not visible:
                reply["approval_queued"] = True
            if callable(getattr(provider, "settle_verified", None)):
                self._pi.register_locked(rid, cid, message, proposal.id, MAX_PROPOSALS)
            return proposal, visible, reply

    def _annotate_provider_metadata(self, reply, provider, profile, is_scoped):
        if "provider" in profile:
            reply.update(model_provider="compatible", engine="compatible")
        if is_scoped:
            model_provider = getattr(provider, "model_provider", "deepseek")
            if model_provider not in _ALLOWED_MODEL_PROVIDERS:
                raise APIError(502, "invalid_model_provider")
            reply.update(model_provider=model_provider, engine="pi")

    def _build_text_reply(self, decision, cid):
        if not (
            set(decision) == {"text"}
            and isinstance(decision["text"], str)
            and 1 <= len(decision["text"]) <= 8192
        ):
            raise APIError(502, "invalid_tool_plan")
        text = decision["text"]
        if _VOICE_CID_RE.fullmatch(cid) and (
            not valid_voice_transcript(text) or not any(c not in " \r\n\t" for c in text)
        ):
            raise APIError(502, "invalid_tool_plan")
        return {"ok": True, "text": text, "proposal": None}

    def _commit_plan_result_locked(
        self, rid, cid, signature, messages, reply, created_proposal, visible
    ):
        assistant_msg = (
            reply["text"]
            if created_proposal is None
            else f"Proposed {created_proposal.scope}. Awaiting owner approval; not executed."
        )
        history = bounded_history(messages + [{"role": "assistant", "content": assistant_msg}])
        # One reservation fence protects both the receipt and the visible history.
        # A cancelled turn cannot be committed, while a transient read lock after
        # the provider returned must not strand the owner's request.
        self.requests.finish_reserved(rid, signature, copy.deepcopy(reply))
        self.histories[cid] = history
        return (
            created_proposal is not None
            and visible
            and self._trust_policy.allows_auto_approve(created_proposal.action)
        )

    def _apply_auto_approve(self, proposal, rid, signature, reply):
        decided = self.decide(
            proposal.id,
            {
                # The outer plan already owns replay protection. Its caller ID
                # may be 80 characters or collide with a prefixed external ID.
                "request_id": "auto-" + secrets.token_hex(16),
                "session_epoch": self.gateway.epoch,
                "digest": proposal.digest,
                "decision": "approve",
            },
        )
        updated = {
            **reply,
            "text": f"Auto-approved read-only: {proposal.scope}",
            "proposal": decided["proposal"],
            "auto_approved": True,
        }
        with self.lock:
            self.requests.update_finished(rid, signature, copy.deepcopy(updated))
        self._push_auto_approve_notice(proposal.id, proposal.action)
        return updated

    def _handle_plan_failure(self, exc, provider, rid, signature, created_proposal):
        error = exc if isinstance(exc, APIError) else APIError(502, "invalid_tool_plan")
        cancel_provider = getattr(provider, "cancel_request", None)
        if callable(cancel_provider):
            try:
                cancel_provider(rid)
            except Exception:
                pass
        with self.lock:
            if created_proposal is not None:
                if self.states.get(created_proposal.id) == "pending":
                    self.states[created_proposal.id] = "cancelled"
                if rid in self.pi_runs:
                    self.pi_runs[rid]["state"] = "cancelled"
            self.active_providers.pop(rid, None)
            prior = self.requests.peek(rid)
            if prior is not None and prior[1] is not None:
                # Auto-approval may fail after the proposal receipt was committed.
                # Refresh that terminal result without reviving an evicted receipt.
                self.requests.update_finished(rid, signature, error)
            else:
                self.requests.finish_reserved(rid, signature, error)
        return error

    def plan(self, data):
        rid, cid, message = self._validate_plan_fields(data)
        signature = json.dumps(["plan", data], sort_keys=True)

        fast_intent = match_fast_path(message)
        if fast_intent is not None:
            return self._run_fast_path(rid, cid, signature, fast_intent)

        replay, provider, profile, messages = self._prepare_plan_turn(rid, cid, message, signature)
        if replay is not None:
            return replay

        created_proposal = None
        visible = False
        try:
            decision, is_scoped = self._invoke_provider(provider, profile, cid, rid, messages)
            if not isinstance(decision, dict):
                raise APIError(502, "invalid_tool_plan")

            is_tool = set(decision) == {"tool", "args"} or (
                is_scoped and set(decision) == {"pi_action", "pi_target"}
            )
            if is_tool:
                created_proposal, visible, reply = self._create_plan_proposal(
                    decision, provider, cid, rid, message, messages, is_scoped
                )
            else:
                reply = self._build_text_reply(decision, cid)

            self._annotate_provider_metadata(reply, provider, profile, is_scoped)
            with self.lock:
                auto = self._commit_plan_result_locked(
                    rid, cid, signature, messages, reply, created_proposal, visible
                )
            if auto:
                return self._apply_auto_approve(created_proposal, rid, signature, reply)
            return reply
        except (APIError, OSError, ValueError, TypeError, KeyError, ImportError) as exc:
            raise self._handle_plan_failure(exc, provider, rid, signature, created_proposal)
        finally:
            with self.lock:
                self.busy.discard(cid)
                if created_proposal is None:
                    self.active_providers.pop(rid, None)
            if created_proposal is not None:
                self._notify()

    # ── Async planning & Pi multi-step delegation ────────────────────────

    def requires_provider(self, message):
        """Whether the planner needs its configured inference provider for this turn."""
        return True

    def plan_async(self, data):
        rid, cid, message = self._validate_plan_fields(data, require_valid_rid=True)
        fast = match_fast_path(message) is not None
        signature = json.dumps(["plan_async", data], sort_keys=True)
        return self._async.submit(rid, cid, message, data, signature, fast, MAX_PLANS)

    def plan_async_status(self, rid, epoch):
        self._epoch(epoch)
        return self._async.status(rid)

    def pi_run_status(self, rid, epoch):
        self._epoch(epoch)
        return self._pi.status(rid)

    def _pi_next(self, rid, gate):
        self._pi.next_step(rid, gate, max_proposals=MAX_PROPOSALS)

    def _pi_outcome(self, tid):
        return self._pi.outcome(tid)

    def _pi_observed(self, rid, pid, tid, result):
        self._pi.observed(rid, pid, tid, result)

    def _pi_ended(self, rid, state, text):
        self._pi.ended(rid, state, text)

    # ── Decision & execution dispatch ────────────────────────────────────

    def _begin_decision_locked(self, proposal_id, rid, digest, decision, signature):
        proposal = self.proposals.get(proposal_id)
        if not proposal:
            raise APIError(404, "proposal_not_found")
        verify_proposal_digest(proposal, digest)
        replay = self._request(rid, signature)
        if replay is not None:
            return {"ok": True, "proposal": self._current(proposal_id)}, None, None, None
        try:
            proposal, source_rid, dispatch_target = self._fsm.begin_decision(
                proposal_id,
                decision,
                has_connector_registry=hasattr(self.gateway, "connector_registry"),
                has_companion=self.companion is not None,
                pi_runs=self.pi_runs,
                on_expire=self._on_proposal_expired,
            )
        except APIError:
            self.requests.pop(rid, None)
            raise
        self._retire_plan_notice_locked(source_rid)
        return None, proposal, source_rid, dispatch_target

    def decide(self, proposal_id, data):
        self._epoch(data.get("session_epoch"))
        checked_id(proposal_id)
        rid, digest, decision = verify_decision_payload(data)
        signature = json.dumps(["decision", proposal_id, data], sort_keys=True)

        source_rid = None
        accepted = False
        with self.lock:
            replay, proposal, source_rid, dispatch_target = self._begin_decision_locked(
                proposal_id, rid, digest, decision, signature
            )
            if replay is not None:
                return replay

        try:
            if dispatch_target is not None:
                def record_ref(ref):
                    with self.lock:
                        self.companion_refs[proposal_id] = ref

                tid, next_state = execute_approved_proposal(
                    self.gateway,
                    proposal,
                    self.companion,
                    dispatch_target,
                    on_companion_ref=record_ref,
                )
                with self.lock:
                    self.tasks[proposal_id] = tid
                    self.states[proposal_id] = next_state

            with self.lock:
                reply = {"ok": True, "proposal": self._current(proposal_id)}
                self.requests.finish_reserved(rid, signature, copy.deepcopy(reply))
                accepted = decision == "approve"
                return reply
        except (APIError, OSError, KeyError, ValueError, TypeError, ImportError) as exc:
            err = exc if isinstance(exc, APIError) else APIError(502, "submit_failed")
            with self.lock:
                self.states[proposal_id] = "failed"
                self.requests.finish_reserved(rid, signature, err)
            raise err
        finally:
            self._notify()
            self._pi.settle_after_decision(source_rid, proposal_id, decision, accepted)

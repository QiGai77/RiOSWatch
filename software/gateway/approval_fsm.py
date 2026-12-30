"""Proposal approval FSM, SHA-256 digest verification, tiered-trust policy, and bounded receipts."""
from __future__ import annotations

import copy
from collections import OrderedDict
from dataclasses import dataclass
import hashlib
import hmac
import json
import re
from pathlib import Path
import sys

_SOFTWARE_DIR = str(Path(__file__).resolve().parents[1])
if _SOFTWARE_DIR not in sys.path:
    sys.path.insert(0, _SOFTWARE_DIR)
from gateway.http_utils import register_gateway_module

register_gateway_module(__name__, "approval_fsm")

from gateway.http_utils import (
    APIError,
    checked_id,
    publish_json_archive,
    read_json_archive,
    replace_verified_json_settings,
)

MAX_PROPOSALS = 64

READ_ONLY_ACTIONS = frozenset({
    "hash",
    "pc.list_text_files",
    "android.usb_status",
    "github.repos",
    "github.repo_search",
    "github.issues",
    "github.issue_search",
    "gmail.search",
    "gmail.message_metadata",
    "calendar.events",
    "drive.files",
})

DIGEST_RE = re.compile(r"[0-9a-f]{64}\Z")
PERSONAL_SCOPE_RE = re.compile(r"personal-[a-f0-9]{48}\Z")


@dataclass(frozen=True)
class Proposal:
    """Immutable owner-approval proposal bound to an exact SHA-256 digest."""

    id: int
    session_epoch: int
    target: str
    action: str
    scope: str
    params_json: str
    expires_at: int
    expires_mono: float
    digest: str

    def public(self, state, now, task_id=None):
        view = {
            "id": self.id,
            "session_epoch": self.session_epoch,
            "target": self.target,
            "action": self.action,
            "scope": self.scope,
            "params": json.loads(self.params_json),
            "expires_at": self.expires_at,
            "expires_in_ms": max(0, int((self.expires_mono - now) * 1000)),
            "digest": self.digest,
            "state": state,
        }
        if task_id:
            view["task_id"] = task_id
        return view


def compute_proposal_digest(pid, session_epoch, target, action, scope, params, expires_at):
    """Compute canonical SHA-256 hex digest over all immutable proposal fields."""
    exact = {
        "id": pid,
        "session_epoch": session_epoch,
        "target": target,
        "action": action,
        "scope": scope,
        "params": params,
        "expires_at": expires_at,
    }
    encoded = json.dumps(exact, sort_keys=True, separators=(",", ":")).encode()
    return hashlib.sha256(encoded).hexdigest()


def build_proposal(pid, session_epoch, target, action, scope, params, ttl, now_mono, now_wall):
    """Build an immutable Proposal with canonical params JSON and SHA-256 digest."""
    expiration = int(now_wall + ttl)
    params_json = json.dumps(params, sort_keys=True, separators=(",", ":"), ensure_ascii=True)
    digest = compute_proposal_digest(
        pid, session_epoch, target, action, scope, params, expiration
    )
    return Proposal(
        id=pid,
        session_epoch=session_epoch,
        target=target,
        action=action,
        scope=scope,
        params_json=params_json,
        expires_at=expiration,
        expires_mono=now_mono + ttl,
        digest=digest,
    )


def verify_decision_payload(data):
    """Validate decision request body fields and return (request_id, digest, decision)."""
    if set(data) != {"request_id", "session_epoch", "digest", "decision"}:
        raise APIError(400, "bad_fields")
    rid = data.get("request_id")
    digest = data.get("digest")
    decision = data.get("decision")
    if (
        not isinstance(digest, str)
        or not DIGEST_RE.fullmatch(digest)
        or decision not in ("approve", "reject", "cancel")
    ):
        raise APIError(400, "bad_decision")
    return rid, digest, decision


def verify_proposal_digest(proposal, digest):
    """Constant-time SHA-256 digest verification against an immutable Proposal."""
    if not hmac.compare_digest(digest, proposal.digest):
        raise APIError(409, "digest_mismatch")


class TrustPolicyStore:
    """Persistent tiered-trust policy for explicitly opted-in read-only auto-approval."""

    def __init__(self, path: Path):
        self.path = path
        self.actions: set[str] = self._load()

    def _load(self) -> set[str]:
        try:
            if self.path.is_symlink() or not self.path.is_file():
                return set()
            data = json.loads(self.path.read_text(encoding="utf-8"))
            if isinstance(data, list):
                return {a for a in data if isinstance(a, str) and a in READ_ONLY_ACTIONS}
        except (OSError, ValueError):
            pass
        return set()

    def save(self, actions):
        replace_verified_json_settings(self.path, sorted(actions), ".trust-")

    def snapshot(self) -> dict:
        return {
            "ok": True,
            "auto_approve_readonly": sorted(self.actions),
            "allowed_readonly": sorted(READ_ONLY_ACTIONS),
        }

    def validate_update(self, data) -> set[str]:
        if type(data) is not dict or set(data) != {"actions", "confirm"}:
            raise APIError(400, "bad_fields")
        if data["confirm"] is not True:
            raise APIError(403, "confirmation_required")
        actions = data["actions"]
        if not isinstance(actions, list) or any(
            not isinstance(a, str) or a not in READ_ONLY_ACTIONS for a in actions
        ):
            raise APIError(400, "action_not_readonly")
        return set(actions)

    def apply_update(self, clean_actions: set[str]) -> dict:
        try:
            self.save(clean_actions)
        except OSError:
            raise APIError(503, "trust_policy_storage_unavailable") from None
        self.actions = clean_actions
        return self.snapshot()

    def allows_auto_approve(self, action: str) -> bool:
        return action in READ_ONLY_ACTIONS and action in self.actions


class CancelReceiptStore:
    """Bounded LRU store of idempotent cancellation receipts preserving in-flight entries."""

    def __init__(self):
        self.results: OrderedDict[str, dict] = OrderedDict()
        self.pending: set[str] = set()

    def get(self, rid: str):
        result = self.results.get(rid)
        if result is None:
            raise APIError(409, "replay_expired")
        return copy.deepcopy(result)

    def store(self, rid: str, result: dict, capacity: int, pending: bool = False):
        self.pending.discard(rid)
        if pending:
            self.pending.add(rid)
        self.results[rid] = copy.deepcopy(result)
        self.results.move_to_end(rid)
        while len(self.results) > capacity:
            for old_rid in list(self.results):
                if old_rid not in self.pending:
                    del self.results[old_rid]
                    break
            else:
                raise RuntimeError("cancel_receipt_capacity_invariant")


class ProposalStore:
    """In-memory + archived proposal FSM managing queueing, expiry, and state transitions.

    Caller must hold the planner lock when invoking mutating or snapshot methods.
    """

    def __init__(self, run_dir: Path, clock, wall):
        self.run_dir = run_dir
        self.clock = clock
        self.wall = wall
        self.proposals: dict[int, Proposal] = {}
        self.states: dict[int, str] = {}
        self.tasks: dict[int, int] = {}
        self.plan_ids: dict[int, str] = {}
        self.plan_conversations: dict[int, str] = {}
        self.companion_refs: dict[int, object] = {}
        self.next_id: int = 1

    def _archive_path(self, pid: int) -> Path:
        return self.run_dir / "planner-history" / f"{pid}.json"

    def current(self, pid: int, pi_runs=None, on_expire=None) -> dict:
        """Return public view of proposal pid, transitioning expired pending items."""
        proposal = self.proposals.get(pid)
        if not proposal:
            try:
                item = read_json_archive(self._archive_path(pid), 128 * 1024)
                if (type(item) is not dict or type(item.get("id")) is not int or item["id"] != pid or
                        item.get("state") not in ("submitted", "failed", "rejected", "cancelled", "expired") or
                        type(item.get("expires_in_ms")) is not int or item["expires_in_ms"] != 0 or
                        type(item.get("session_epoch")) is not int or not 0 < item["session_epoch"] <= 0xFFFFFFFF or
                        type(item.get("expires_at")) is not int or type(item.get("params")) is not dict or
                        not all(isinstance(item.get(k), str) for k in ("target", "action", "scope", "digest")) or
                        not DIGEST_RE.fullmatch(item["digest"])):
                    raise ValueError("invalid archived proposal")
                expected = compute_proposal_digest(pid, item["session_epoch"], item["target"], item["action"],
                                                   item["scope"], item["params"], item["expires_at"])
                if not hmac.compare_digest(expected, item["digest"]):
                    raise ValueError("archived proposal digest mismatch")
                return item
            except FileNotFoundError:
                raise APIError(404, "proposal_not_found") from None
            except (OSError, ValueError):
                raise APIError(503, "proposal_archive_failed") from None

        if self.states[pid] == "pending" and self.clock() >= proposal.expires_mono:
            self.states[pid] = "expired"
            if on_expire is not None:
                on_expire(pid, self.plan_ids.get(pid))

        view = proposal.public(self.states[pid], self.clock(), self.tasks.get(pid))
        if pi_runs is not None:
            run = pi_runs.get(self.plan_ids.get(pid))
            if run and pid in run["proposal_ids"]:
                view["agent_step"] = run["proposal_ids"].index(pid) + 1
        if pid in self.companion_refs:
            ref = self.companion_refs[pid]
            view["companion_ref"] = {
                "id": ref.id,
                "digest": ref.digest,
                "session": ref.session,
            }
        return view

    def snapshot(self, pi_runs=None, on_expire=None) -> list[dict]:
        """Return at most one (head) pending proposal for watch display."""
        pending = []
        for pid in list(self.proposals):
            item = self.current(pid, pi_runs=pi_runs, on_expire=on_expire)
            if item["state"] == "pending":
                pending.append(item)
                break
        return pending

    def expire_all(self, pi_runs=None, on_expire=None):
        """Advance any stale pending proposals to expired."""
        for pid in list(self.proposals):
            self.current(pid, pi_runs=pi_runs, on_expire=on_expire)

    def has_active_for_conversation(self, cid: str, pi_runs=None, on_expire=None) -> bool:
        """True if conversation cid has a pending or submitting proposal."""
        return any(
            self.plan_conversations.get(pid) == cid
            and self.current(pid, pi_runs=pi_runs, on_expire=on_expire)["state"]
            in ("pending", "submitting")
            for pid in list(self.proposals)
        )

    def make_room(self, max_proposals: int = MAX_PROPOSALS, pi_runs=None, on_expire=None):
        """Archive and evict terminal proposals when capacity is reached."""
        if len(self.proposals) < max_proposals:
            return
        folder = self.run_dir / "planner-history"
        for pid in list(self.proposals):
            item = self.current(pid, pi_runs=pi_runs, on_expire=on_expire)
            if item["state"] in ("pending", "submitting"):
                continue
            item["expires_in_ms"] = 0
            try:
                folder.mkdir(mode=0o700, exist_ok=True)
                publish_json_archive(folder / f"{pid}.json", item)
            except OSError:
                raise APIError(503, "proposal_archive_failed") from None
            self.proposals.pop(pid)
            self.states.pop(pid)
            self.tasks.pop(pid, None)
            self.companion_refs.pop(pid, None)
            self.plan_ids.pop(pid, None)
            self.plan_conversations.pop(pid, None)
            if len(self.proposals) < max_proposals:
                return
        raise APIError(429, "proposal_limit")

    def create(
        self,
        *,
        session_epoch: int,
        target: str,
        action: str,
        scope: str,
        params: dict,
        ttl: float,
        rid: str,
        cid: str,
        max_proposals: int = MAX_PROPOSALS,
        pi_runs=None,
        on_expire=None,
    ) -> tuple[Proposal, bool]:
        """Allocate, persist in-memory, and return (proposal, is_head_visible)."""
        self.make_room(max_proposals=max_proposals, pi_runs=pi_runs, on_expire=on_expire)
        pid = self.next_id
        checked_id(pid)
        self.next_id += 1
        proposal = build_proposal(
            pid, session_epoch, target, action, scope, params, ttl, self.clock(), self.wall()
        )
        self.proposals[pid] = proposal
        self.states[pid] = "pending"
        self.plan_ids[pid] = rid
        self.plan_conversations[pid] = cid
        head = self.snapshot(pi_runs=pi_runs, on_expire=on_expire)
        visible = bool(head and head[0]["id"] == pid)
        return proposal, visible

    def begin_decision(
        self,
        proposal_id: int,
        decision: str,
        *,
        has_connector_registry: bool,
        has_companion: bool,
        pi_runs=None,
        on_expire=None,
    ) -> tuple[Proposal, str | None, str | None]:
        """Validate head-of-queue pending state and transition FSM for a decision.

        Returns (proposal, source_rid, dispatch_target) where dispatch_target is
        None for reject/cancel or one of 'companion', 'connector', 'gateway'.
        """
        proposal = self.proposals[proposal_id]
        state = self.current(proposal_id, pi_runs=pi_runs, on_expire=on_expire)["state"]
        if state != "pending":
            raise APIError(409, "proposal_not_pending")
        head = self.snapshot(pi_runs=pi_runs, on_expire=on_expire)
        if not head or head[0]["id"] != proposal_id:
            raise APIError(409, "approval_queued")
        source_rid = self.plan_ids.get(proposal_id)

        if decision in ("reject", "cancel"):
            self.states[proposal_id] = "rejected" if decision == "reject" else "cancelled"
            return proposal, source_rid, None

        if proposal.target == "connector":
            if proposal.action != "mcp.call" and not has_connector_registry:
                raise APIError(503, "connector_not_configured")
            self.states[proposal_id] = "submitting"
            return proposal, source_rid, "connector"

        if proposal.target == "companion":
            if not has_companion:
                raise APIError(503, "companion_offline")
            self.states[proposal_id] = "submitting"
            return proposal, source_rid, "companion"

        self.states[proposal_id] = "submitting"
        return proposal, source_rid, "gateway"

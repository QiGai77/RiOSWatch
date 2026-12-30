"""Tool capability schemas, strict argument validation, and approved action execution dispatch."""
from __future__ import annotations

import copy
import json
import re

if __package__:
    from .rio_gateway import APIError, checked_id, checked_name
else:
    from rio_gateway import APIError, checked_id, checked_name

SYSTEM = (
    "You are RiOS, a short-response assistant. Select at most one tool only when the "
    "user explicitly requests that operation. Tools merely propose; all actions require separate "
    "owner approval. Do not claim a task executed or access to private files or devices. "
    "If required inputs are absent, ask a short question. Never invent file names, run commands, "
    "request credentials, or use an unlisted operation."
)


def schema(properties):
    return {
        "type": "object",
        "properties": properties,
        "required": list(properties),
        "additionalProperties": False,
    }


NAME_SCHEMA = {
    "type": "string",
    "description": "An explicitly user-specified safe basename, max 40 ASCII characters",
}
STEPS_SCHEMA = {"type": "integer", "description": "Number of generated blocks, 1 to 20"}

# Explicit non-destructive capabilities only; no arbitrary PC/phone inputs, no shell.
CAPABILITIES = {
    "gateway_generate": (
        "gateway",
        "generate",
        "Generate a test file",
        schema({"name": NAME_SCHEMA, "steps": STEPS_SCHEMA}),
    ),
    "gateway_hash": (
        "gateway",
        "hash",
        "Compute SHA-256 of an explicitly staged inbox file",
        schema({"name": NAME_SCHEMA}),
    ),
    "gateway_image": (
        "gateway",
        "image",
        "Import an explicitly staged PNG image",
        schema({"name": NAME_SCHEMA}),
    ),
    "pc_list_text_files": (
        "companion",
        "pc.list_text_files",
        "Propose listing the companion's operator-selected text directory",
        schema({}),
    ),
    "pc_read_text": (
        "companion",
        "pc.read_text",
        "Propose reading one named text file in that directory",
        schema({"name": NAME_SCHEMA}),
    ),
    "windows_client_click": (
        "companion",
        "windows.client_click",
        "Propose one click inside an explicitly configured visible foreground Windows window; "
        "user must explicitly supply x and y",
        schema({"x": {"type": "integer"}, "y": {"type": "integer"}}),
    ),
    "android_app_tap": (
        "companion",
        "android.app_tap",
        "Propose one tap within the operator-configured foreground Android app; "
        "explicit x and y required",
        schema({"x": {"type": "integer"}, "y": {"type": "integer"}}),
    ),
    "android_usb_status": (
        "companion",
        "android.usb_status",
        "Check the explicitly paired authorized USB Android device state only",
        schema({}),
    ),
    "pc_capture_rios_frame": (
        "companion",
        "pc.capture_rios_frame",
        "Propose capture of RiOS demo framebuffer only; not desktop screenshot",
        schema({}),
    ),
}

TEXT_EXTENSIONS = (".txt", ".md", ".json", ".csv", ".log")


def tool_schemas():
    """Return OpenAI-compatible function tool schema list for CAPABILITIES."""
    return [
        {
            "type": "function",
            "function": {
                "name": name,
                "description": spec[2],
                "parameters": copy.deepcopy(spec[3]),
            },
        }
        for name, spec in CAPABILITIES.items()
    ]


def unique_dict(pairs):
    """JSON object_pairs_hook that rejects duplicate keys."""
    out = {}
    for key, value in pairs:
        if key in out:
            raise ValueError("duplicate JSON key")
        out[key] = value
    return out


def parse_json_strict(text):
    """Strictly parse bounded tool-argument JSON, rejecting duplicate keys and NaN/Infinity."""
    if not isinstance(text, str) or len(text) > 2048:
        raise APIError(502, "invalid_tool_plan")
    try:
        return json.loads(
            text,
            object_pairs_hook=unique_dict,
            parse_constant=lambda _: (_ for _ in ()).throw(ValueError("invalid constant")),
        )
    except (ValueError, TypeError):
        raise APIError(502, "invalid_tool_plan") from None


def _build_scope(target, action, args):
    if target == "gateway":
        name = args["name"]
        return {
            "generate": f"Gateway output: {name}; {args.get('steps', 0)} blocks",
            "hash": f"Gateway inbox: {name}; SHA-256",
            "image": f"Gateway inbox: {name}; PNG import",
        }[action]
    return {
        "windows.client_click": (
            f"Configured visible foreground Windows window; click x={args.get('x', 0)},y={args.get('y', 0)}"
        ),
        "android.app_tap": (
            f"Configured foreground Android app; tap x={args.get('x', 0)},y={args.get('y', 0)}"
        ),
        "android.usb_status": "Explicitly paired authorized Android USB device; status only",
        "pc.list_text_files": "Companion operator-selected text directory; list basenames",
        "pc.read_text": f"Companion operator-selected directory: {args.get('name', '')}; read text",
        "pc.capture_rios_frame": "Companion RiOS demo framebuffer; not desktop capture",
    }[action]


def validate_call(name, args):
    """Validate a model-proposed tool call against CAPABILITIES and display limits."""
    if not isinstance(name, str) or name not in CAPABILITIES or not isinstance(args, dict):
        raise APIError(502, "invalid_tool_plan")
    target, action, _, spec = CAPABILITIES[name]
    if set(args) != set(spec["required"]):
        raise APIError(502, "invalid_tool_plan")
    if "name" in args:
        try:
            checked_name(args["name"])
        except APIError:
            raise APIError(502, "invalid_tool_plan") from None
    if action in ("windows.client_click", "android.app_tap") and any(
        type(args[k]) is not int or not 0 <= args[k] <= 32767 for k in ("x", "y")
    ):
        raise APIError(502, "invalid_tool_plan")
    if "steps" in args and (type(args["steps"]) is not int or not 1 <= args["steps"] <= 20):
        raise APIError(502, "invalid_tool_plan")
    if action == "image" and not args["name"].lower().endswith(".png"):
        raise APIError(502, "invalid_tool_plan")
    if action == "pc.read_text" and not args["name"].lower().endswith(TEXT_EXTENSIONS):
        raise APIError(502, "invalid_tool_plan")
    scope = _build_scope(target, action, args)
    if len(action.encode()) > 39 or len(scope.encode()) > 95:
        raise APIError(409, "proposal_display_limit")
    return target, action, scope, dict(args)


def validate_pi_call(gateway, action, target, messages):
    """Adapt explicit typed Pi proposals into (target, action, scope, params).

    Pi is a planning engine, not authority; every action still enters the exact digest gate.
    """
    if not isinstance(action, str) or not isinstance(target, str):
        raise APIError(502, "invalid_tool_plan")
    if action == "build.project":
        from gateway.build_profiles import normalize

        return normalize(gateway, target, messages)
    if action == "mcp.call":
        from gateway.mcp_stdio import McpError, McpRegistry

        try:
            latest = next((m["content"] for m in reversed(messages) if m.get("role") == "user"), "")
            scope, params = McpRegistry.from_environment().prepare(target, latest)
            return "connector", "mcp.call", scope, params
        except McpError as exc:
            raise APIError(exc.status, exc.code) from None
    if action == "file.hash":
        return validate_call("gateway_hash", {"name": target})
    if action == "workspace.list":
        return _validate_pi_workspace_list(gateway, target, messages)
    # Connector reads are exact and separately owner-reviewed.
    if not hasattr(gateway, "connector_registry"):
        raise APIError(503, "connector_not_configured")
    if __package__:
        from .connectors.native import normalize_pi_proposal
    else:
        from connectors.native import normalize_pi_proposal
    kind, scope, params = normalize_pi_proposal(gateway, action, target, messages)
    return "connector", kind, scope, params


def _validate_pi_workspace_list(gateway, target, messages):
    # The Root alias is declared to the model; it denotes the selected
    # owner's workspace, not the host root directory.
    root_alias = target in ("workspace", "root")
    users = [m["content"] for m in messages if m.get("role") == "user"]
    if not any(
        target in m or (root_alias and any(s in m for s in ("工作区", "根目录")))
        for m in users
    ):
        raise APIError(502, "unprovided_workspace")
    connect = getattr(gateway, "connect_client", None)
    if connect is not None:
        if __package__:
            from .connect_v2 import validate_direct
        else:
            from connect_v2 import validate_direct
        if "workspace.list" not in connect.capabilities():
            raise APIError(503, "connect_capability_unavailable")
        params = {"path": "." if root_alias else target}
        scope = validate_direct("workspace.list", params, connect.workspace(), connect.camera_package())
        return "companion", "workspace.list", scope, params
    if not root_alias:
        raise APIError(502, "invalid_tool_plan")
    return validate_call("pc_list_text_files", {})


def verify_explicit_user_inputs(action, params, message, messages, *, is_scoped):
    """Ensure coordinates and filenames in proposed actions were explicitly provided by the user."""
    if action in ("windows.client_click", "android.app_tap"):
        explicit = any(
            re.search(r"\bx\s*=\s*" + str(params["x"]) + r"\b", m["content"], re.I)
            and re.search(r"\by\s*=\s*" + str(params["y"]) + r"\b", m["content"], re.I)
            for m in messages
            if m["role"] == "user"
        )
        if not explicit:
            raise APIError(502, "unprovided_coordinates")
    if "name" in params:
        if is_scoped:
            pattern = r"(?<![A-Za-z0-9_.-])" + re.escape(params["name"]) + r"(?![A-Za-z0-9_.-])"
            found = bool(re.search(pattern, message))
        else:
            found = any(params["name"] in m["content"] for m in messages if m["role"] == "user")
        if not found:
            raise APIError(502, "unprovided_filename")


def _execute_companion_handoff(gateway, proposal, companion, on_companion_ref=None):
    """Submit exactly one proposal to the paired companion; requires separate local operator approval."""
    kind = proposal.action
    params = json.loads(proposal.params_json)
    if kind == "build.project":
        from gateway.build_profiles import approved_handoff

        kind, params = approved_handoff(gateway, proposal)
    try:
        ref, _ = companion.propose(kind, params)
    except Exception:
        raise APIError(502, "companion_proposal_failed") from None
    if on_companion_ref is not None:
        on_companion_ref(ref)
    register = getattr(gateway, "register_companion", None)
    if not callable(register):
        raise APIError(503, "companion_registration_offline")
    try:
        summary = (
            "Build " + json.loads(proposal.params_json)["profile"]
            if proposal.action == "build.project"
            else proposal.action
        )
        tid = checked_id(register(ref, summary, companion))
    except Exception:
        # Peer proposal exists; do not retry or claim remote cancellation.
        raise APIError(502, "companion_registration_unconfirmed") from None
    return tid, "awaiting_operator"


def _execute_connector(gateway, proposal):
    """Submit an owner-approved connector or MCP action."""
    if __package__:
        from .connectors.native import submit_approved_connector
    else:
        from connectors.native import submit_approved_connector
    tid = checked_id(submit_approved_connector(gateway, proposal))
    return tid, "submitted"


def _execute_gateway_task(gateway, proposal):
    """Submit an owner-approved local gateway task (generate/hash/image)."""
    params = json.loads(proposal.params_json)
    payload = {
        "request_id": f"plan-{proposal.session_epoch}-{proposal.id}-{proposal.digest[:24]}",
        "kind": proposal.action,
        "name": params["name"],
    }
    if proposal.action == "generate":
        payload["steps"] = params["steps"]
    response = gateway.submit(payload)
    tid = checked_id(response["task_id"])
    return tid, "submitted"


def execute_approved_proposal(gateway, proposal, companion, dispatch_target, on_companion_ref=None):
    """Dispatch an approved proposal to its target backend and return (task_id, next_state)."""
    if dispatch_target == "companion":
        return _execute_companion_handoff(gateway, proposal, companion, on_companion_ref)
    if dispatch_target == "connector":
        return _execute_connector(gateway, proposal)
    if dispatch_target == "gateway":
        return _execute_gateway_task(gateway, proposal)
    raise APIError(502, "submit_failed")

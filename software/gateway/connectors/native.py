"""Bridge typed Pi connector proposals to the existing owner approval gate."""
import hashlib
import hmac
import json
import os
import re

from .registry import ACTIONS, ConnectorRegistry, ConnectorError, SCOPES, MAX_OUTPUT_BYTES
if __package__ and "." in __package__:
    from ..rio_gateway import APIError, checked_id, STATES
else:
    from rio_gateway import APIError, checked_id, STATES

_LABELS = {
    "github.repos": "Read GitHub repos",
    "github.repo_search": "Read GitHub repo search",
    "github.issues": "Read GitHub issues",
    "github.issue_search": "Read GitHub issue search",
    "gmail.search": "Read Gmail summaries",
    "gmail.message_metadata": "Read Gmail headers",
    "gmail.message": "Read Gmail plain-text body",
    "calendar.events": "Read next 30d primary calendar",
    "drive.files": "Read Drive file metadata",
}


def _registry(gateway):
    # The standard stack install owns credential setup; explicitly supplied env
    # fallback permits standalone gateways and tests without exposing a listener.
    current = getattr(gateway, "connector_registry", None)
    if current is None:
        try:
            current = ConnectorRegistry.from_environment()
        except ConnectorError as e:
            raise APIError(e.status, e.code) from None
        gateway.connector_registry = current
    return current


def normalize_pi_proposal(gateway, action, target, messages):
    """Validate the Pi-suggested action and literal user target; no network."""
    if not isinstance(action, str) or action not in ACTIONS:
        raise APIError(400, "connector_action_denied")
    registry = _registry(gateway)
    try:
        args = registry.normalize(action, {"target": target})
        status = registry.status()[ACTIONS[action][0]]
        if not status["configured"]:
            raise ConnectorError(503, "connector_not_configured")
        if status["connection_state"] == "reauthorize_required":
            raise ConnectorError(401, "connector_reauth_required")
    except ConnectorError as e:
        raise APIError(e.status, e.code) from None
    # A model cannot invent a new query/target from arbitrary tool content:
    # it must be present literally in an actual user-role conversation message.
    # Exact matching is intentionally stricter than natural-language inference.
    if not isinstance(messages, list):
        raise APIError(400, "connector_target_must_be_explicit")
    last_user = next(
        (m["content"] for m in reversed(messages)
         if isinstance(m, dict) and m.get("role") == "user" and isinstance(m.get("content"), str)),
        None,
    )
    if last_user is None:
        raise APIError(400, "connector_target_must_be_explicit")
    if target.isascii() and re.search(r"[A-Za-z0-9]", target):
        matched = bool(re.search(r"(?<![A-Za-z0-9_.-])" + re.escape(target) + r"(?![A-Za-z0-9_.-])", last_user))
    else:
        matched = target in last_user
    if not matched:
        raise APIError(400, "connector_target_must_be_explicit")
    scope = _LABELS[action] + ": " + target
    # MCU displays the scope in 95 UTF-8 bytes. Never truncate or hide target.
    if len(scope.encode("utf-8")) > 95:
        raise APIError(400, "connector_scope_display_limit")
    return action, scope, args


def _validate_approval(gateway, proposal):
    """Reject direct calls that don't originate in Planner.decide's submitting state."""
    planner = gateway.planner
    if getattr(proposal, "target", None) != "connector" or proposal.session_epoch != gateway.epoch:
        raise APIError(403, "connector_approval_required")
    with planner.lock:
        if planner.proposals.get(proposal.id) is not proposal or planner.states.get(proposal.id) != "submitting":
            raise APIError(403, "connector_approval_required")
        # Match the planner's immutable digest over the exact displayed operation.
        params = json.loads(proposal.params_json)
        frozen = {"id": proposal.id, "session_epoch":proposal.session_epoch,
                  "target":proposal.target,"action":proposal.action,
                  "scope":proposal.scope,"params":params,"expires_at":proposal.expires_at}
        expected = hashlib.sha256(json.dumps(frozen,sort_keys=True,separators=(",",":")).encode()).hexdigest()
        if not hmac.compare_digest(expected, proposal.digest):
            raise APIError(409, "connector_approval_mismatch")
    return params


def _worker(gateway, registry, tid, action, params, taskdir):
    # A queued cancellation prevents the request. Once a bounded HTTPS GET has
    # been sent, cancellation suppresses result publication but cannot recall it.
    mcp=action=="mcp.call";mcp_result_received=False
    part = taskdir / (".mcp-result.part" if mcp else ".connector-result.part")
    final = taskdir / ("mcp-result.json" if mcp else "connector-result.json")
    try:
        if not gateway._ready(tid):
            return
        with gateway.cv:
            task = gateway.tasks[tid]
            if task["state"] not in STATES or gateway.closing:
                return
            task.update(state="running",progress=10,subtitle="Approved MCP request" if mcp else "Approved read-only request")
            gateway.bump()
        if mcp:
            def cancelled():
                with gateway.cv:return gateway.tasks.get(tid,{}).get("state") not in STATES
            def claim_call():
                with gateway.cv:
                    task=gateway.tasks.get(tid)
                    if not task or task["state"] not in STATES or gateway.closing:return False
                    task["mcp_call_started"]=True
                    return True
            result=registry.invoke(params,cancelled,on_call=claim_call)
            mcp_result_received=True
            if not cancelled():gateway.mcp_verified_stamp=registry.config_stamp
        else:result=registry.dispatch(action, params)
        raw = json.dumps(result, ensure_ascii=False, sort_keys=True, separators=(",",":")).encode("utf-8")
        if len(raw) > MAX_OUTPUT_BYTES:
            raise ConnectorError(413,"connector_output_limit")
        if not gateway._ready(tid):
            return
        with gateway.cv:
            task = gateway.tasks[tid]
            if task["state"] not in STATES:
                return
            # The path is fixed, never model-provided. Atomic publication only
            # while holding the state lock; no partial artifact on failure.
            fd = os.open(part, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
            with os.fdopen(fd, "wb") as out:
                out.write(raw)
            part.replace(final)
            gateway.attachments[tid] = {"id":tid, "task_id":tid, "is_image":False,
                                        "name":final.name,"size":len(raw),"sha256":hashlib.sha256(raw).hexdigest(),
                                        "mime":"application/json"}
            task.update(state="completed",progress=100,subtitle="MCP result ready" if mcp else "Read-only result ready",files=1)
            gateway.bump()
    except Exception as exc:
        # Provider errors, endpoints, tokens, payloads and queries never appear
        # in UI error text / logs.
        with gateway.cv:
            task = gateway.tasks[tid]
            if task["state"] in STATES:
                message = {"connector_reauth_required":"Connector reauthorization required",
                           "connector_scope_denied_or_rate_limit":"Connector scope denied or rate limit",
                           "connector_rate_limit":"Connector rate limit",
                           "mcp_configuration_changed":"MCP configuration changed",
                           "mcp_tool_schema_changed":"MCP tool schema changed",
                           "mcp_sdk_not_installed":"MCP SDK not installed",
                           "mcp_timeout":"MCP request timed out"}.get(getattr(exc,"code",None),"MCP request failed" if mcp else "Connector read failed")
                if mcp and (getattr(exc,"outcome_unconfirmed",False) or mcp_result_received):
                    task.update(state="failed",progress=0,subtitle="MCP result unconfirmed; check locally",outcome_unconfirmed=True)
                else:
                    if mcp and not task.get("mcp_call_started"):message+=" before tool call"
                    task.update(state="failed",progress=0,subtitle=message)
                gateway.bump()
    finally:
        try: part.unlink(missing_ok=True)
        except OSError: pass


def submit_approved_connector(gateway, proposal):
    """Internal only: called once by Planner.decide after matching owner digest."""
    params = _validate_approval(gateway, proposal)
    action = proposal.action
    if action=="mcp.call":
        from gateway.mcp_stdio import McpRegistry,McpError
        try:
            registry=McpRegistry.from_environment()
            tool,_=registry.resolve(params)
            if proposal.scope!=registry.review_scope(tool,params["target"]):raise McpError("mcp_approval_mismatch",409)
        except McpError as e:raise APIError(e.status,e.code) from None
    else:
        registry = _registry(gateway)
        try:
            params = registry.normalize(action, params)
            status = registry.status()[ACTIONS[action][0]]
            if not status["configured"]:
                raise ConnectorError(503,"connector_not_configured")
            if status["connection_state"] == "reauthorize_required":
                raise ConnectorError(401,"connector_reauth_required")
        except ConnectorError as e:
            raise APIError(e.status,e.code) from None
    # Gateway's bounded persistent ledger protects repeated submit against replay
    # even after terminal task eviction. No implicit retries of remote reads.
    data = {"request_id":"connector-"+str(proposal.session_epoch)+"-"+str(proposal.id)+"-"+proposal.digest[:24],
            "action":action,"params":params,"proposal_digest":proposal.digest}
    def start():
        gateway._make_task_room()
        tid = checked_id(gateway.next_id)
        gateway.next_id += 1
        taskdir = gateway.run / str(tid)
        try: taskdir.mkdir(mode=0o700)
        except OSError: raise APIError(503,"task_workspace_unavailable") from None
        gateway.tasks[tid] = {"id":tid,"kind":"document","state":"queued","progress":0,
                         "title":"MCP: "+params["target"].split(":",1)[0] if action=="mcp.call" else "Connector: "+action,"subtitle":"Approved MCP queued" if action=="mcp.call" else "Approved read queued","shots":0,"files":0}
        if action=="mcp.call":gateway.tasks[tid]["mcp_call_started"]=False
        gateway.bump()
        gateway._start_worker(tid,_worker,gateway,registry,tid,action,params,taskdir)
        return {"ok":True,"task_id":tid}
    return checked_id(gateway._idempotent("connector",data,start)["task_id"])


def install(server, registry=None):
    """Install authenticated discovery on existing listener; no direct execution HTTP API."""
    server.gateway.connector_registry = registry if registry is not None else _registry(server.gateway)
    base = server.RequestHandlerClass
    class Handler(base):
        def route(self, method):
            if self.path != "/v1/connectors/status":
                return super().route(method)
            try:
                gw = self.server.gateway
                if not gw.auth(self.headers.get("Authorization")):
                    raise APIError(401,"unauthorized")
                if self.headers.get("X-RIO-Session") != str(gw.epoch):
                    raise APIError(409,"session_mismatch")
                if self.headers.get("Origin"):
                    raise APIError(403,"browser_origin_not_allowed")
                if method != "GET":
                    raise APIError(405,"method_not_allowed")
                r = gw.connector_registry
                self.send_json(200,{"ok":True,"read_only":True,"requires_exact_approval":True,
                                    "services":r.status(),"actions":r.schemas()})
            except APIError as e:
                self.send_json(e.status,{"ok":False,"error":e.code})
    server.RequestHandlerClass = Handler
    return server

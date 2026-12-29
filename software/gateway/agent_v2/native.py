"""Short exact draft entry point for the existing /v1/plan and native approval screen.

Only predeclared user request grammar, not implicit model-selected actions.
A native proposal fits the existing action[40] + scope[96], and the full
prompt and filename are visible. The native UI already suppresses Approve
if text cannot be rendered completely. No hidden memory/file/search/tool input.
"""
import copy, hashlib, hmac, json, re, unicodedata
from pathlib import Path
from ..agent_planner import Proposal, MAX_PROPOSALS
from ..rio_gateway import APIError, checked_name, checked_id, REQUEST
from .engine import validate_plan, OUT_SUFFIX

ACTION="DeepSeek draft file"
PREFIX=re.compile(r"^(?:(?:draft|write|create)\s+|(?:生成|撰写|编写|写)\s*(?:一份|一个)?\s*)",re.IGNORECASE)
SPEC=re.compile(r"^([A-Za-z0-9][A-Za-z0-9_.-]{0,39})(?:\s*(?:报告|文档|代码))?(?:\s*[:：]\s*(.+))?$")
SUFFIX=re.compile(r"\.(?:docx|md|txt|py|c|h|cpp|js|ts|json|csv|html|css|sh|ps1)(?:\b|报告|文档|代码|:|：)",re.IGNORECASE)

def parse(text):
    if not isinstance(text,str):return None
    msg=text.strip()
    prefix=PREFIX.match(msg)
    if not prefix:return None
    body=msg[prefix.end():]
    match=SPEC.fullmatch(body)
    if not match:
        if SUFFIX.search(body):raise APIError(400,"native_draft_requires_exact_filename_and_short_prompt")
        return None
    name=match.group(1)
    if Path(name).suffix.lower() not in OUT_SUFFIX:return None
    checked_name(name)
    prompt=match.group(2) if match.group(2) is not None else msg
    scope="File: "+name+" | Prompt: "+prompt
    if any(unicodedata.category(c) in ("Cc","Cf","Cs","Zl","Zp") for c in scope):
        raise APIError(400,"native_draft_text_not_displayable")
    if len(ACTION.encode("utf-8"))>39 or len(scope.encode("utf-8"))>95:
        raise APIError(409,"native_draft_display_limit")
    return name,prompt,scope

def install_native(planner,engine):
    """Wrap installed Planner (including ConnectPlanner) and retain all other v1 actions."""
    if hasattr(planner,"agent_v2_native"):raise ValueError("native agent adapter already installed")
    previous_plan=planner.plan;previous_decide=planner.decide
    previous_requires_provider=planner.requires_provider
    def native_plan(data):
        selected=parse(data.get("message")) if type(data) is dict else None
        if selected is None:return previous_plan(data)
        if set(data)-{"request_id","session_epoch","message","conversation_id"}:raise APIError(400,"bad_fields")
        planner._epoch(data.get("session_epoch"))
        cid=data.get("conversation_id","default");rid=data.get("request_id")
        if not isinstance(cid,str) or not REQUEST.fullmatch(cid):raise APIError(400,"bad_message")
        if re.fullmatch(r"personal-[a-f0-9]{48}",cid) or isinstance(rid,str) and re.fullmatch(r"personal-[a-f0-9]{48}",rid):
            raise APIError(400,"reserved_personal_scope")
        name,prompt,scope=selected
        # The only two approved execution steps are an exact DeepSeek compose
        # with no referenced data, and a single local artifact output.
        plan=validate_plan({"title":name,"steps":[{"op":"compose","prompt":prompt,"inputs":[]},{"op":"emit","input":0,"name":name}]})
        rid=data.get("request_id")
        signature=json.dumps(["native-agent-draft",data],sort_keys=True,ensure_ascii=True)
        with planner.lock:
            replay=planner._request(rid,signature)
            if replay is not None:
                replay["proposal"]=planner._current(replay["proposal"]["id"]);return replay
            try:
                if not engine.model.available:raise APIError(503,"model_not_configured")
                if planner.busy or any(planner._current(pid)["state"]=="pending" for pid in planner.proposals):
                    raise APIError(409,"approval_pending")
                planner._make_proposal_room()
                pid=planner.next_id;checked_id(pid);planner.next_id+=1
                expiry=int(planner.wall()+planner.ttl)
                params={"name":name,"prompt":prompt,"plan":plan}
                exact={"id":pid,"session_epoch":planner.gateway.epoch,"target":"gateway","action":ACTION,
                    "scope":scope,"params":params,"expires_at":expiry}
                digest=hashlib.sha256(json.dumps(exact,sort_keys=True,separators=(",",":"),ensure_ascii=True).encode()).hexdigest()
                p=Proposal(pid,planner.gateway.epoch,"gateway",ACTION,scope,
                    json.dumps(params,sort_keys=True,separators=(",",":"),ensure_ascii=True),expiry,planner.clock()+planner.ttl,digest)
                planner.proposals[pid]=p;planner.states[pid]="pending";planner.plan_ids[pid]=rid;planner.plan_conversations[pid]=cid
                reply={"ok":True,"text":"Review the exact DeepSeek prompt and file name.","proposal":planner._current(pid)}
                planner.requests[rid]=(signature,copy.deepcopy(reply))
            except APIError:
                planner.requests.pop(rid,None);raise
        planner._notify();return reply
    def native_decide(proposal_id,data):
        with planner.lock:
            p=planner.proposals.get(proposal_id);ours=bool(p and p.action==ACTION)
        if not ours:return previous_decide(proposal_id,data)
        if type(data) is not dict or set(data)!={"request_id","session_epoch","digest","decision"}:raise APIError(400,"bad_fields")
        planner._epoch(data["session_epoch"]);checked_id(proposal_id)
        rid=data["request_id"];decision=data["decision"];digest=data["digest"]
        if decision not in ("approve","reject","cancel") or not isinstance(digest,str) or not re.fullmatch(r"[a-f0-9]{64}",digest):raise APIError(400,"bad_decision")
        if not hmac.compare_digest(digest,p.digest):raise APIError(409,"digest_mismatch")
        signature=json.dumps(["native-agent-decision",proposal_id,data],sort_keys=True)
        with planner.lock:
            replay=planner._request(rid,signature)
            if replay is not None:return {"ok":True,"proposal":planner._current(proposal_id)}
            if planner._current(proposal_id)["state"]!="pending":
                planner.requests.pop(rid,None);raise APIError(409,"proposal_not_pending")
            planner.states[proposal_id]="submitting" if decision=="approve" else "rejected" if decision=="reject" else "cancelled"
            planner._retire_plan_notice_locked(planner.plan_ids.get(proposal_id))
        try:
            if decision=="approve":
                params=json.loads(p.params_json)
                # Recompute display string and validate exact immutable plan; no adapted
                # hidden arguments can be executed if display contracts diverge.
                if p.scope!="File: "+params["name"]+" | Prompt: "+params["prompt"]:
                    raise APIError(409,"scope_mismatch")
                expected={"title":params["name"],"steps":[{"op":"compose","prompt":params["prompt"],"inputs":[]},{"op":"emit","input":0,"name":params["name"]}]}
                if params["plan"]!=expected:raise APIError(409,"plan_mismatch")
                tid=engine.start_approved(expected,"v1:"+str(proposal_id))
                with planner.lock:
                    planner.tasks[proposal_id]=tid;planner.states[proposal_id]="submitted"
            with planner.lock:
                reply={"ok":True,"proposal":planner._current(proposal_id)}
                planner.requests[rid]=(signature,copy.deepcopy(reply))
                return reply
        except (APIError,OSError,TypeError,KeyError,ValueError) as failure:
            exc=failure if isinstance(failure,APIError) else APIError(502,"submit_failed")
            with planner.lock:
                planner.states[proposal_id]="failed";planner.requests[rid]=(signature,exc)
            raise exc
        finally:planner._notify()
    planner.requires_provider=lambda message: parse(message) is None and previous_requires_provider(message)
    planner.plan=native_plan;planner.decide=native_decide;planner.agent_v2_native=True

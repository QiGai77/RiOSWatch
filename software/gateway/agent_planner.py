"""DeepSeek tool selection with immutable, explicit-owner approval. No tool execution by model."""
import copy
from collections import OrderedDict
import hashlib
import hmac
import json
import re
import threading
import time
from dataclasses import dataclass
if __package__:
    from .rio_gateway import APIError, REQUEST, checked_name, checked_id, context_size, bounded_context, bounded_history, publish_json_archive, replace_verified_json_settings, valid_voice_transcript
    from .lifecycle import RequestLedger
    from .fast_path import match_fast_path, execute_fast_path
else:
    from rio_gateway import APIError, REQUEST, checked_name, checked_id, context_size, bounded_context, bounded_history, publish_json_archive, replace_verified_json_settings, valid_voice_transcript
    from lifecycle import RequestLedger
    from fast_path import match_fast_path, execute_fast_path

MAX_PROPOSALS=64
MAX_PLANS=128
READ_ONLY_ACTIONS=frozenset({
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
SYSTEM=("You are RiOS, a short-response assistant. Select at most one tool only when the "
        "user explicitly requests that operation. Tools merely propose; all actions require separate "
        "owner approval. Do not claim a task executed or access to private files or devices. "
        "If required inputs are absent, ask a short question. Never invent file names, run commands, "
        "request credentials, or use an unlisted operation.")

def schema(properties):
    return {"type":"object","properties":properties,"required":list(properties),"additionalProperties":False}
NAME_SCHEMA={"type":"string","description":"An explicitly user-specified safe basename, max 40 ASCII characters"}
STEPS_SCHEMA={"type":"integer","description":"Number of generated blocks, 1 to 20"}
# Explicit non-destructive capabilities only; no arbitrary PC/phone inputs, no shell.
CAPABILITIES={
    "gateway_generate":("gateway","generate","Generate a test file",schema({"name":NAME_SCHEMA,"steps":STEPS_SCHEMA})),
    "gateway_hash":("gateway","hash","Compute SHA-256 of an explicitly staged inbox file",schema({"name":NAME_SCHEMA})),
    "gateway_image":("gateway","image","Import an explicitly staged PNG image",schema({"name":NAME_SCHEMA})),
    "pc_list_text_files":("companion","pc.list_text_files","Propose listing the companion's operator-selected text directory",schema({})),
    "pc_read_text":("companion","pc.read_text","Propose reading one named text file in that directory",schema({"name":NAME_SCHEMA})),
    "windows_client_click":("companion","windows.client_click","Propose one click inside an explicitly configured visible foreground Windows window; user must explicitly supply x and y",schema({"x":{"type":"integer"},"y":{"type":"integer"}})),
    "android_app_tap":("companion","android.app_tap","Propose one tap within the operator-configured foreground Android app; explicit x and y required",schema({"x":{"type":"integer"},"y":{"type":"integer"}})),
    "android_usb_status":("companion","android.usb_status","Check the explicitly paired authorized USB Android device state only",schema({})),
    "pc_capture_rios_frame":("companion","pc.capture_rios_frame","Propose capture of RiOS demo framebuffer only; not desktop screenshot",schema({})),
}

def tool_schemas():
    return [{"type":"function","function":{"name":n,"description":v[2],"parameters":copy.deepcopy(v[3])}}
            for n,v in CAPABILITIES.items()]

def unique_dict(pairs):
    out={}
    for k,v in pairs:
        if k in out: raise ValueError("duplicate JSON key")
        out[k]=v
    return out

def parse_json_strict(text):
    if not isinstance(text,str) or len(text)>2048:
        raise APIError(502,"invalid_tool_plan")
    try:
        return json.loads(text,object_pairs_hook=unique_dict,
                parse_constant=lambda _: (_ for _ in ()).throw(ValueError("invalid constant")))
    except (ValueError,TypeError):
        raise APIError(502,"invalid_tool_plan") from None

def validate_call(name,args):
    if not isinstance(name,str) or name not in CAPABILITIES or not isinstance(args,dict):
        raise APIError(502,"invalid_tool_plan")
    target,action,desc,spec=CAPABILITIES[name]
    if set(args)!=set(spec["required"]):
        raise APIError(502,"invalid_tool_plan")
    if "name" in args:
        try: checked_name(args["name"])
        except APIError: raise APIError(502,"invalid_tool_plan") from None
    if action in ("windows.client_click","android.app_tap") and any(type(args[k]) is not int or not 0<=args[k]<=32767 for k in ("x","y")):
        raise APIError(502,"invalid_tool_plan")
    if "steps" in args and (type(args["steps"]) is not int or not 1<=args["steps"]<=20):
        raise APIError(502,"invalid_tool_plan")
    if action=="image" and not args["name"].lower().endswith(".png"):
        raise APIError(502,"invalid_tool_plan")
    if action=="pc.read_text" and not args["name"].lower().endswith((".txt",".md",".json",".csv",".log")):
        raise APIError(502,"invalid_tool_plan")
    if target=="gateway":
        n=args["name"]
        scope={"generate":f"Gateway output: {n}; {args.get('steps',0)} blocks",
               "hash":f"Gateway inbox: {n}; SHA-256",
               "image":f"Gateway inbox: {n}; PNG import"}[action]
    else:
        scope={"windows.client_click":f"Configured visible foreground Windows window; click x={args.get('x',0)},y={args.get('y',0)}",
               "android.app_tap":f"Configured foreground Android app; tap x={args.get('x',0)},y={args.get('y',0)}",
               "android.usb_status":"Explicitly paired authorized Android USB device; status only",
               "pc.list_text_files":"Companion operator-selected text directory; list basenames",
               "pc.read_text":f"Companion operator-selected directory: {args.get('name','')}; read text",
               "pc.capture_rios_frame":"Companion RiOS demo framebuffer; not desktop capture"}[action]
    if len(action.encode())>39 or len(scope.encode())>95:
        raise APIError(409,"proposal_display_limit")
    return target,action,scope,dict(args)

class DeepSeekPlanProvider:
    """Reuse actual configured DS transport and shared per-process call budget."""
    def __init__(self,provider):
        self.provider=provider
    @property
    def endpoint(self):
        return getattr(self.provider,"endpoint","") if callable(getattr(self.provider,"post",None)) else ""
    def choose(self,messages):
        self.last_usage=None
        if not self.endpoint: raise APIError(503,"provider_offline")
        body=json.dumps({"model":self.provider.model,"messages":[{"role":"system","content":SYSTEM}]+messages,
            "tools":tool_schemas(),"tool_choice":"auto","max_tokens":512,"stream":False,
            "thinking":{"type":"disabled"}},ensure_ascii=False).encode()
        try:
            raw=self.provider.post("/chat/completions",body,"application/json",256*1024,"application/json")
            result=json.loads(raw,object_pairs_hook=unique_dict)
            usage=result.get("usage",{}); total=usage.get("total_tokens") if isinstance(usage,dict) else None
            self.last_usage=total if type(total) is int and 0<=total<=10000000 else None
            choice=result["choices"][0]; message=choice["message"]
            if choice.get("finish_reason") not in ("stop","tool_calls"):
                raise APIError(502,"invalid_tool_plan")
            calls=message.get("tool_calls") or []
            if calls:
                if choice.get("finish_reason")!="tool_calls" or not isinstance(calls,list) or len(calls)!=1:
                    raise APIError(502,"invalid_tool_plan")
                call=calls[0]
                if call.get("type")!="function": raise APIError(502,"invalid_tool_plan")
                function=call["function"]
                return {"tool":function["name"],"args":parse_json_strict(function["arguments"])}
            if choice.get("finish_reason")!="stop":
                raise APIError(502,"invalid_tool_plan")
            return {"text":message["content"]}
        except (ValueError,KeyError,IndexError,TypeError,AttributeError):
            raise APIError(502,"invalid_tool_plan") from None

@dataclass(frozen=True)
class Proposal:
    id:int
    session_epoch:int
    target:str
    action:str
    scope:str
    params_json:str
    expires_at:int
    expires_mono:float
    digest:str

    def public(self,state,now,task_id=None):
        return {"id":self.id,"session_epoch":self.session_epoch,"target":self.target,"action":self.action,
            "scope":self.scope,"params":json.loads(self.params_json),"expires_at":self.expires_at,
            "expires_in_ms":max(0,int((self.expires_mono-now)*1000)),
            "digest":self.digest,"state":state,**({"task_id":task_id} if task_id else {})}

class Planner:
    def __init__(self,gateway,provider=None,ttl_seconds=90,clock=time.monotonic,wall=time.time,companion=None):
        self.gateway=gateway
        self.provider=provider if provider is not None else DeepSeekPlanProvider(gateway.provider)
        self.ttl=max(1,min(300,ttl_seconds))
        self.clock=clock;self.wall=wall
        self.lock=threading.RLock()
        self.profiles={}
        from gateway.watch_profile import load_preferences
        self.watch_preferences=load_preferences(gateway.profile_dir)
        if self.watch_preferences:gateway.watch_voice=self.watch_preferences["voice"]
        self.proposals={}
        self.states={}
        self.tasks={}
        self.requests=RequestLedger(gateway.run,"planner-replay",MAX_PLANS,APIError)
        self.histories=OrderedDict()
        self.plan_ids={}
        self.plan_conversations={}
        self.active_providers={}
        self.cancel_results=OrderedDict()
        self.cancel_pending=set()
        self.watch_model_cid=None
        self.max_parallel=4
        self.pi_runs=OrderedDict()
        self.async_plans=OrderedDict()
        self.async_requests=RequestLedger(gateway.run,"async-replay",MAX_PLANS,APIError)
        self.busy=set()
        self.next_id=1
        self.companion=companion
        self.companion_refs={}
        self._trust_path=self.gateway.run/"trust-policy.json"
        self.auto_approve_readonly=self._load_trust_policy()
        self.watch_provider_calls=0;self.watch_reported_tokens=0;self.watch_token_reports=0;self.watch_last_provider_ms=0;self.watch_local_calls=0

    def watch_ui_summary(self):
        with self.lock:
            provider=self.profiles.get(self.watch_model_cid,{}).get("provider",self.provider)
            model=getattr(provider,"model",None) or getattr(getattr(provider,"provider",None),"model","")
            return {"available":True,"provider_calls":self.watch_provider_calls,"local_calls":self.watch_local_calls,
                    "token_reports":self.watch_token_reports,"reported_tokens":self.watch_reported_tokens,
                    "last_provider_ms":self.watch_last_provider_ms,"readonly_auto_count":len(self.auto_approve_readonly),
                    "provider_ready":bool(getattr(provider,"endpoint","")),"model":str(model)[:63],
                    "voice":self.watch_preferences.get("voice","stella")}
    def _load_trust_policy(self):
        try:
            if self._trust_path.is_symlink() or not self._trust_path.is_file():
                return set()
            data=json.loads(self._trust_path.read_text(encoding="utf-8"))
            if isinstance(data,list):
                return {a for a in data if isinstance(a,str) and a in READ_ONLY_ACTIONS}
        except (OSError,ValueError):
            pass
        return set()

    def _save_trust_policy(self,actions):
        replace_verified_json_settings(self._trust_path,sorted(actions),".trust-")

    def trust_policy(self):
        with self.lock:
            return {"ok":True,"auto_approve_readonly":sorted(self.auto_approve_readonly),"allowed_readonly":sorted(READ_ONLY_ACTIONS)}

    def set_trust_policy(self,data):
        if type(data) is not dict or set(data)!={"actions","confirm"}:
            raise APIError(400,"bad_fields")
        if data["confirm"] is not True:
            raise APIError(403,"confirmation_required")
        actions=data["actions"]
        if not isinstance(actions,list) or any(not isinstance(a,str) or a not in READ_ONLY_ACTIONS for a in actions):
            raise APIError(400,"action_not_readonly")
        with self.lock:
            clean=set(actions)
            try:self._save_trust_policy(clean)
            except OSError:raise APIError(503,"trust_policy_storage_unavailable") from None
            self.auto_approve_readonly=clean
            return {"ok":True,"auto_approve_readonly":sorted(self.auto_approve_readonly),"allowed_readonly":sorted(READ_ONLY_ACTIONS)}

    def _validate_pi_call(self, action, target, messages):
        """Pi is a planning engine, not authority. Adapt only explicit typed
        reviews; every action still enters the existing exact digest gate."""
        if not isinstance(action,str) or not isinstance(target,str):
            raise APIError(502,"invalid_tool_plan")
        if action=="build.project":
            from gateway.build_profiles import normalize
            return normalize(self.gateway,target,messages)
        if action=="mcp.call":
            from gateway.mcp_stdio import McpRegistry,McpError
            try:
                latest=next((m["content"] for m in reversed(messages) if m.get("role")=="user"),"")
                scope,params=McpRegistry.from_environment().prepare(target,latest)
                return "connector","mcp.call",scope,params
            except McpError as e:raise APIError(e.status,e.code) from None
        if action=="file.hash":
            return validate_call("gateway_hash",{"name":target})
        if action=="workspace.list":
            # The Root alias is declared to the model; it denotes the selected
            # owner's workspace, not the host root directory.
            root_alias=target in ("workspace","root")
            users=[m["content"] for m in messages if m.get("role")=="user"]
            if not any(target in m or root_alias and any(s in m for s in ("工作区","根目录")) for m in users):
                raise APIError(502,"unprovided_workspace")
            connect=getattr(self.gateway,"connect_client",None)
            if connect is not None:
                if __package__:
                    from .connect_v2 import validate_direct
                else:
                    from connect_v2 import validate_direct
                if "workspace.list" not in connect.capabilities():
                    raise APIError(503,"connect_capability_unavailable")
                params={"path":"." if root_alias else target}
                scope=validate_direct("workspace.list",params,connect.workspace(),connect.camera_package())
                return "companion","workspace.list",scope,params
            if not root_alias:
                raise APIError(502,"invalid_tool_plan")
            return validate_call("pc_list_text_files",{})
        # Connector reads are also exact and separately owner-reviewed. No
        # connector schema is automatically granted merely by installing Pi.
        if not hasattr(self.gateway,"connector_registry"):
            raise APIError(503,"connector_not_configured")
        if __package__:
            from .connectors.native import normalize_pi_proposal
        else:
            from connectors.native import normalize_pi_proposal
        kind,scope,params=normalize_pi_proposal(self.gateway,action,target,messages)
        return "connector",kind,scope,params

    def _epoch(self,epoch):
        if type(epoch) is not int or epoch!=self.gateway.epoch:
            raise APIError(409,"session_mismatch")

    def _request(self,rid,signature):
        if not isinstance(rid,str) or not REQUEST.fullmatch(rid):
            raise APIError(400,"bad_request_id")
        prior=self.requests.lookup(rid,signature)
        if prior is not None:
            _,result=prior
            if result is None: raise APIError(409,"request_in_progress")
            if isinstance(result,APIError): raise APIError(result.status,result.code)
            return copy.deepcopy(result)
        self.requests[rid]=(signature,None)
        return None

    def _make_proposal_room(self):
        # Only pending/submitting records can still trigger work. Preserve recent
        # terminal status; old approvals cannot be resurrected (IDs never reused,
        # request fingerprints remain in the session ledger).
        if len(self.proposals)<MAX_PROPOSALS:return
        for pid in list(self.proposals):
            if self._current(pid)["state"] in ("pending","submitting"):continue
            archive=self._current(pid);archive["expires_in_ms"]=0
            folder=self.gateway.run/"planner-history"
            path=folder/f"{pid}.json"
            try:
                folder.mkdir(mode=0o700,exist_ok=True)
                publish_json_archive(path,archive)
            except OSError:raise APIError(503,"proposal_archive_failed") from None
            self.proposals.pop(pid);self.states.pop(pid);self.tasks.pop(pid,None)
            self.companion_refs.pop(pid,None);self.plan_ids.pop(pid,None);self.plan_conversations.pop(pid,None)
            if len(self.proposals)<MAX_PROPOSALS:return
        raise APIError(429,"proposal_limit")

    def cancel(self,data):
        if not isinstance(data,dict) or set(data)!={"request_id","session_epoch"}:
            raise APIError(400,"bad_fields")
        self._epoch(data["session_epoch"])
        rid=data["request_id"]
        if not isinstance(rid,str) or not REQUEST.fullmatch(rid) or re.fullmatch(r"personal-[a-f0-9]{48}",rid):raise APIError(400,"bad_request_id")
        changed=False
        with self.lock:
            if self.requests.cancelled(rid):
                result=self.cancel_results.get(rid)
                if result is None:raise APIError(409,"replay_expired")
                return copy.deepcopy(result)
            if len(self.cancel_pending)>=self.requests.capacity:
                raise APIError(429,"cancel_limit")
            running_pi=self.pi_runs.get(rid)
            if running_pi and running_pi["state"] in ("awaiting_approval","running"):
                running_pi["state"]="cancelled"
                self.requests.cancel(rid)
                for pid in running_pi["proposal_ids"]:
                    if pid in self.proposals and self._current(pid)["state"]=="pending":
                        self.states[pid]="cancelled";changed=True
                # Existing approved actions are intentionally not replayed or
                # implicitly undone by cancelling their orchestration.
            else:
                running_pi=None
            for pid,source in (() if running_pi else self.plan_ids.items()):
                if source==rid:
                    if self._current(pid)["state"]=="pending":
                        self.states[pid]="cancelled";changed=True
                        break
                    return {"ok":True,"status":"completed"}
            else:
                prior=None if running_pi else self.requests.peek(rid)
                if prior is not None:
                    # Never cancel unrelated decision requests or undo execution.
                    if not prior[0].startswith(('["plan",','["connect",','["native-agent-draft",','["profile",')):return {"ok":True,"status":"completed"}
                    if prior[1] is not None:return {"ok":True,"status":"completed"}
                elif not running_pi and self.requests.known(rid):
                    return {"ok":True,"status":"completed"}
            self.requests.cancel(rid)
            async_entry=self.async_plans.get(rid)
            if async_entry:
                async_entry.update(status="cancelled",error="plan_cancelled",result=None)
            # Serialize the local notice with the cancellation fence. A
            # previously published review notice may remain as read history,
            # but must not reappear as an unread approval after cancellation.
            self._retire_plan_notice_locked(rid)
            cancel_provider=getattr(self.active_providers.pop(rid,None),"cancel_request",None)
            if callable(cancel_provider):
                self._store_cancel_result_locked(rid,{"ok":True,"status":"cancelled","provider_cancel":"unconfirmed"},pending=True)
            else:
                self._store_cancel_result_locked(rid,{"ok":True,"status":"cancelled"})
        if changed:self._notify()
        result={"ok":True,"status":"cancelled"}
        if callable(cancel_provider):
            # The local fence is irrevocable even if the sidecar is offline.
            # Do not hold locks during transport or claim remote termination.
            try:
                if cancel_provider(rid) is False:result["provider_cancel"]="unconfirmed"
            except Exception:result["provider_cancel"]="unconfirmed"
            with self.lock:
                self._store_cancel_result_locked(rid,result)
        return result

    def _store_cancel_result_locked(self,rid,result,pending=False):
        self.cancel_pending.discard(rid)
        if pending:self.cancel_pending.add(rid)
        self.cancel_results[rid]=copy.deepcopy(result)
        self.cancel_results.move_to_end(rid)
        capacity=self.requests.capacity
        while len(self.cancel_results)>capacity:
            for old_rid in list(self.cancel_results):
                if old_rid not in self.cancel_pending:
                    del self.cancel_results[old_rid]
                    break
            else:
                raise RuntimeError("cancel_receipt_capacity_invariant")

    def _current(self,pid):
        p=self.proposals.get(pid)
        if not p:
            try:
                with (self.gateway.run/"planner-history"/f"{pid}.json").open(encoding="utf-8") as f:
                    return json.load(f)
            except FileNotFoundError:raise APIError(404,"proposal_not_found") from None
            except (OSError,ValueError):raise APIError(503,"proposal_archive_failed") from None
        if self.states[pid]=="pending" and self.clock()>=p.expires_mono:
            self.states[pid]="expired"
            source=self.plan_ids.get(pid)
            run=self.pi_runs.get(source)
            if run and run["state"]=="awaiting_approval":run["state"]="expired"
            self._retire_plan_notice_locked(source)
            cancel_provider=getattr(self.active_providers.pop(source,None),"cancel_request",None)
            if callable(cancel_provider):
                # Expiry is observed while planner (and sometimes gateway) locks
                # are held. Release the parked turn off-thread so a slow
                # sidecar cannot block the watch snapshot or another decision.
                def release():
                    try:cancel_provider(source)
                    except Exception:pass
                try:threading.Thread(target=release,daemon=True,name="rio-expired-review").start()
                except RuntimeError:pass
        view=p.public(self.states[pid],self.clock(),self.tasks.get(pid))
        run=self.pi_runs.get(self.plan_ids.get(pid))
        if run and pid in run["proposal_ids"]:
            view["agent_step"]=run["proposal_ids"].index(pid)+1
        if pid in self.companion_refs:
            ref=self.companion_refs[pid]
            view["companion_ref"]={"id":ref.id,"digest":ref.digest,"session":ref.session}
        return view

    def _notify(self):
        # Called only WITHOUT planner lock, avoiding inversion with Gateway.snapshot.
        with self.gateway.cv:
            self.gateway.bump()

    def snapshot(self):
        with self.lock:
            pending=[]
            for pid in list(self.proposals):
                item=self._current(pid)
                if item["state"]=="pending": pending.append(item)
                if len(pending)>=1: break
            return pending

    def get(self,proposal_id,epoch):
        self._epoch(epoch)
        checked_id(proposal_id)
        with self.lock:
            return {"ok":True,"proposal":self._current(proposal_id)}

    def companion_jobs(self):
        with self.lock:
            return [(pid,ref) for pid,ref in self.companion_refs.items()]

    def plan(self,data):
        if set(data)-{"request_id","session_epoch","message","conversation_id"}:
            raise APIError(400,"bad_fields")
        self._epoch(data.get("session_epoch"))
        message=data.get("message"); cid=data.get("conversation_id","default"); rid=data.get("request_id")
        if not isinstance(message,str) or not 1<=len(message)<=4096 or not isinstance(cid,str) or not REQUEST.fullmatch(cid):
            raise APIError(400,"bad_message")
        if re.fullmatch(r"personal-[a-f0-9]{48}",cid) or isinstance(rid,str) and re.fullmatch(r"personal-[a-f0-9]{48}",rid):
            raise APIError(400,"reserved_personal_scope")
        signature=json.dumps(["plan",data],sort_keys=True)
        fast_intent=match_fast_path(message)
        if fast_intent is not None:
            intent=fast_intent[0] if isinstance(fast_intent,tuple) else fast_intent
            def finish_fast():
                try:
                    fast=execute_fast_path(self.gateway,fast_intent,wall=self.wall)
                    reply={"ok":True,"text":fast["text"],"proposal":None,"fast_path":fast["intent"],"engine":"local"}
                except Exception as exc:
                    error=exc if isinstance(exc,APIError) else APIError(502,"fast_path_failed")
                    with self.lock:
                        self.requests.finish_reserved(rid,signature,error)
                    raise error from None
                with self.lock:
                    self.requests.finish_reserved(rid,signature,copy.deepcopy(reply))
                    if cid.startswith("watch-"):self.watch_local_calls=min(2147483647,self.watch_local_calls+1)
                return reply
            if intent in ("quick_reminder","stop_task","stop_all_tasks"):
                # These commands commit local mutations. Serialize with
                # cancellation and result recording, using the same lock
                # order as Gateway.snapshot (gateway condition -> planner).
                # A cancel before this section fences execution; a cancel
                # after it observes a completed command, never false success.
                with self.gateway.cv,self.lock:
                    replay=self._request(rid,signature)
                    if replay is not None:return replay
                    return finish_fast()
            with self.lock:
                replay=self._request(rid,signature)
                if replay is not None:return replay
            return finish_fast()
        with self.lock:
            profile=self.profiles.get(cid,{}).copy()
            if cid.startswith("watch-") and self.watch_preferences and not profile.get("style"):
                from gateway.watch_profile import preference_style
                profile["style"]=preference_style(self.watch_preferences)
            provider=profile.get("provider",self.provider)
            replay=self._request(rid,signature)
            if replay is not None:
                if replay.get("proposal"):
                    replay["proposal"]=self._current(replay["proposal"]["id"])
                return replay
            if not provider.endpoint:
                # Only a new operation requires an available model. No external
                # call was started, so an explicit retry may proceed when online.
                self.requests.pop(rid,None)
                raise APIError(503,"provider_offline")
            if any(self.plan_conversations.get(pid)==cid and self._current(pid)["state"] in ("pending","submitting") for pid in self.proposals):
                self.requests.pop(rid,None)
                raise APIError(409,"approval_pending")
            if any(run.get("conversation_id")==cid and run["state"] in ("awaiting_approval","running") for run in self.pi_runs.values()):
                self.requests.pop(rid,None)
                raise APIError(409,"conversation_busy")
            # Pending approvals and verified follow-up work also hold a slot.
            # Expire stale gates before counting the global owner-wide bound.
            for old_pid in self.proposals:self._current(old_pid)
            if cid in self.busy or len(self.busy)>=self.max_parallel or len(self.active_providers)>=self.max_parallel:
                self.requests.pop(rid,None)
                raise APIError(409,"conversation_busy")
            self.busy.add(cid)
            self.active_providers[rid]=provider
            if cid not in self.histories and len(self.histories)>=16:
                for old in list(self.histories):
                    if old not in self.busy:
                        self.histories.pop(old);break
            self.histories.setdefault(cid,[])
            self.histories.move_to_end(cid)
            messages=bounded_context(self.histories[cid],{"role":"user","content":message})
        create=False
        try:
            prepared=copy.deepcopy(messages)
            if profile.get("style"):
                prepared[-1]["content"] += "\n\n[Response preferences] "+profile["style"]
            choose_scoped=getattr(provider,"choose_scoped",None)
            watch_start=time.monotonic()
            if callable(choose_scoped):
                def cancelled():
                    with self.lock:return self.requests.cancelled(rid)
                scope=profile.get("generation")
                scoped_cid="scope-"+hashlib.sha256((cid+":"+scope).encode()).hexdigest() if scope else cid
                decision=choose_scoped(prepared,cid=scoped_cid,rid=rid,epoch=self.gateway.epoch,cancelled=cancelled)
            else:
                try:
                    decision=provider.choose(prepared)
                except Exception:
                    if "provider" not in profile:raise
                    raise APIError(502,"inference_failed") from None
            if cid.startswith("watch-"):
                with self.lock:
                    self.watch_provider_calls=min(2147483647,self.watch_provider_calls+1)
                    self.watch_last_provider_ms=min(600000,max(0,round((time.monotonic()-watch_start)*1000)))
                    total=getattr(provider,"last_usage",None)
                    if type(total) is int and 0<=total<=10000000:
                        self.watch_token_reports=min(2147483647,self.watch_token_reports+1)
                        self.watch_reported_tokens=min(2147483647,self.watch_reported_tokens+total)
            if not isinstance(decision,dict):
                raise APIError(502,"invalid_tool_plan")
            if set(decision)=={"tool","args"} or callable(choose_scoped) and set(decision)=={"pi_action","pi_target"}:
                if set(decision)=={"pi_action","pi_target"}:
                    target,action,scope,params=self._validate_pi_call(decision["pi_action"],decision["pi_target"],[{"role":"user","content":message}])
                else:
                    target,action,scope,params=validate_call(decision["tool"],decision["args"])
                if action in ("windows.client_click","android.app_tap"):
                    explicit=any(re.search(r"\bx\s*=\s*"+str(params["x"])+r"\b",m["content"],re.I) and re.search(r"\by\s*=\s*"+str(params["y"])+r"\b",m["content"],re.I) for m in messages if m["role"]=="user")
                    if not explicit:raise APIError(502,"unprovided_coordinates")
                if "name" in params and not (re.search(r"(?<![A-Za-z0-9_.-])"+re.escape(params["name"])+r"(?![A-Za-z0-9_.-])",message) if callable(choose_scoped) else any(params["name"] in m["content"] for m in messages if m["role"]=="user")):
                    raise APIError(502,"unprovided_filename")
                with self.lock:
                    if self.requests.cancelled(rid):raise APIError(409,"plan_cancelled")
                    self._make_proposal_room()
                    pid=self.next_id;checked_id(pid);self.next_id+=1
                    ttl=self.ttl
                    ttl_provider=getattr(provider,"ttl",None)
                    if callable(choose_scoped) and callable(ttl_provider):
                        remaining=ttl_provider(rid)
                        if remaining is not None:
                            if remaining<=0:raise APIError(409,"pi_approval_expired")
                            ttl=min(ttl,remaining)
                    expiration=int(self.wall()+ttl)
                    pm=json.dumps(params,sort_keys=True,separators=(",",":"),ensure_ascii=True)
                    exact={"id":pid,"session_epoch":self.gateway.epoch,"target":target,"action":action,
                           "scope":scope,"params":params,"expires_at":expiration}
                    digest=hashlib.sha256(json.dumps(exact,sort_keys=True,separators=(",",":")).encode()).hexdigest()
                    p=Proposal(pid,self.gateway.epoch,target,action,scope,pm,expiration,self.clock()+ttl,digest)
                    self.proposals[pid]=p;self.states[pid]="pending";self.plan_ids[pid]=rid;self.plan_conversations[pid]=cid
                    head=self.snapshot()[0]["id"]
                    visible=head==pid
                    reply={"ok":True,"text":"Owner approval required." if visible else "Approval queued; check Tasks.","proposal":self._current(pid) if visible else None}
                    if not visible:reply["approval_queued"]=True
                    create=True
                    if callable(getattr(provider,"settle_verified",None)):
                        if len(self.pi_runs)>=MAX_PROPOSALS:
                            for old in list(self.pi_runs):
                                if self.pi_runs[old]["state"] not in ("awaiting_approval","running"):
                                    del self.pi_runs[old];break
                        self.pi_runs[rid]={"message":message,"conversation_id":cid,"state":"awaiting_approval","proposal_ids":[pid],"task_ids":[],"outcomes":[],"text":""}
            elif set(decision)=={"text"} and isinstance(decision["text"],str) and 1<=len(decision["text"])<=8192:
                text=decision["text"]
                # rio_voice.cpp uses this exact voice conversation identity;
                # voice_json::Json.reply has a 4096-byte UTF-8 buffer and
                # rejects NUL or an all-ASCII-whitespace reply. Fail before
                # recording a response the watch cannot display or speak.
                if re.fullmatch(r"rio-[0-9a-f]{8}-[0-9a-f]{8}",cid) and (
                    not valid_voice_transcript(text) or not any(c not in " \r\n\t" for c in text)
                ):
                    raise APIError(502,"invalid_tool_plan")
                reply={"ok":True,"text":text,"proposal":None}
            else:
                raise APIError(502,"invalid_tool_plan")
            if "provider" in profile:
                reply.update(model_provider="compatible",engine="compatible")
            if callable(choose_scoped):
                model_provider=getattr(provider,"model_provider","deepseek")
                if model_provider not in ("deepseek","openai-codex","fixture","compatible"):
                    raise APIError(502,"invalid_model_provider")
                reply.update(model_provider=model_provider,engine="pi")
            with self.lock:
                if self.requests.cancelled(rid):raise APIError(409,"plan_cancelled")
                assistant=reply["text"] if not create else "Proposed "+scope+". Awaiting owner approval; not executed."
                self.histories[cid]=bounded_history(messages+[{"role":"assistant","content":assistant}])
                self.requests[rid]=(signature,copy.deepcopy(reply))
                auto=create and visible and action in READ_ONLY_ACTIONS and action in self.auto_approve_readonly
            if auto:
                decided=self.decide(pid,{"request_id":f"auto-{rid}","session_epoch":self.gateway.epoch,"digest":digest,"decision":"approve"})
                reply={**reply,"text":f"Auto-approved read-only: {scope}","proposal":decided["proposal"],"auto_approved":True}
                with self.lock:
                    self.requests[rid]=(signature,copy.deepcopy(reply))
                try:
                    self.gateway.watch.notifications.push({"id":f"auto-{pid}","app":"RiOS Agent","title":f"Auto-approved: {action}","body":""})
                except Exception:
                    pass
            return reply
        except (APIError,OSError,ValueError,TypeError,KeyError,ImportError) as e:
            error=e if isinstance(e,APIError) else APIError(502,"invalid_tool_plan")
            # If validation or cancellation failed, don't leave an orphaned Pi
            # review that could later be mistaken for a live gateway proposal.
            cancel_provider=getattr(provider,"cancel_request",None)
            if callable(cancel_provider):
                try:cancel_provider(rid)
                except Exception:pass
            with self.lock:
                if create and self.states.get(pid)=="pending":self.states[pid]="cancelled"
                if create and rid in self.pi_runs:self.pi_runs[rid]["state"]="cancelled"
                self.active_providers.pop(rid,None)
                self.requests[rid]=(signature,error)
            raise error
        finally:
            with self.lock:
                self.busy.discard(cid)
                if not create:self.active_providers.pop(rid,None)
            if create: self._notify()

    def _reserve_async_locked(self,rid,signature):
        existing=self.async_plans.get(rid)
        if existing is not None:
            if existing["signature"]!=signature:raise APIError(409,"request_conflict")
            return existing,False
        if len(self.async_plans)>=MAX_PLANS:
            for old in list(self.async_plans):
                entry=self.async_plans[old]
                if entry["status"]=="accepted":continue
                if entry["status"]=="completed":
                    # A delivered plan may still own an open approval or a
                    # durable Pi turn. Evict only terminal/unactionable replies.
                    run=self.pi_runs.get(old)
                    if run and run["state"] in ("awaiting_approval","running"):continue
                    if any(source==old and self._current(pid)["state"] in ("pending","submitting")
                           for pid,source in self.plan_ids.items()):continue
                del self.async_plans[old];break
            if len(self.async_plans)>=MAX_PLANS:raise APIError(429,"async_plan_limit")
        entry={"signature":signature,"request_id":rid,"status":"accepted","result":None,"error":None}
        # The fingerprint is final at acceptance; async_plans itself owns
        # the bounded live result. A worker never rewrites this identity.
        self.async_requests[rid]=(signature,True)
        self.async_plans[rid]=entry
        return entry,True

    @staticmethod
    def _plan_notice_id(rid):
        return "plan-"+rid if len(rid)<=24 else "plan-long-"+hashlib.sha256(rid.encode()).hexdigest()[:24]

    def _retire_plan_notice_locked(self,rid):
        """Historical approval receipts remain readable but no longer demand action."""
        if rid is not None:
            try:self.gateway.watch.notifications.acknowledge(self._plan_notice_id(rid))
            except Exception:pass

    def _plan_notice_is_live_locked(self,rid,result):
        # An owner can settle the gate after plan() publishes it but before the
        # asynchronous completion worker has acquired the planner lock.
        pids={pid for pid,source in self.plan_ids.items() if source==rid}
        if result.get("proposal"):pids.add(result["proposal"]["id"])
        if not pids:return not result.get("approval_queued")
        return any(self._current(pid)["state"]=="pending" for pid in pids)

    def _async_reply(self,entry):
        rid=entry["request_id"]
        if self.requests.cancelled(rid):
            return {"ok":True,"request_id":rid,"status":"cancelled","result":None,"error":"plan_cancelled"}
        result=copy.deepcopy(entry["result"])
        if isinstance(result,dict) and result.get("proposal"):
            result["proposal"]=self._current(result["proposal"]["id"])
        return {"ok":True,"request_id":rid,"status":entry["status"],
                "result":result,"error":entry["error"]}

    def requires_provider(self,message):
        """Whether the planner needs its configured inference provider for this turn."""
        return True

    def plan_async(self,data):
        if not isinstance(data,dict) or set(data)-{"request_id","session_epoch","message","conversation_id"}:
            raise APIError(400,"bad_fields")
        self._epoch(data.get("session_epoch"))
        message=data.get("message");cid=data.get("conversation_id","default");rid=data.get("request_id")
        if not isinstance(message,str) or not 1<=len(message)<=4096 or not isinstance(cid,str) or not REQUEST.fullmatch(cid) or not isinstance(rid,str) or not REQUEST.fullmatch(rid):
            raise APIError(400,"bad_message")
        if re.fullmatch(r"personal-[a-f0-9]{48}",cid) or re.fullmatch(r"personal-[a-f0-9]{48}",rid):raise APIError(400,"reserved_personal_scope")
        fast=match_fast_path(message) is not None
        signature=json.dumps(["plan_async",data],sort_keys=True)
        with self.lock:
            existing=self.async_plans.get(rid)
            if existing is not None:
                if existing["signature"]!=signature:raise APIError(409,"request_conflict")
                return self._async_reply(existing)
            # A bounded response cache is not the session's identity ledger.
            # Never rerun an evicted operation, even if the provider changed.
            try:prior=self.async_requests.lookup(rid,signature)
            except APIError as err:
                if err.code=="replay_expired" and self.requests.cancelled(rid):
                    return {"ok":True,"request_id":rid,"status":"cancelled","result":None,"error":"plan_cancelled"}
                raise
            if self.requests.cancelled(rid):
                return {"ok":True,"request_id":rid,"status":"cancelled","result":None,"error":"plan_cancelled"}
            if prior is not None:raise APIError(409,"replay_expired")
            if not fast and self.requires_provider(message):
                profile=self.profiles.get(cid,{}).copy()
                if not profile.get("provider",self.provider).endpoint:raise APIError(503,"provider_offline")
            entry,created=self._reserve_async_locked(rid,signature)
        def complete(notice):
            try:
                result=self.plan(data)
                with self.lock:
                    if self.requests.cancelled(rid) or entry["status"]=="cancelled":
                        entry["status"]="cancelled";entry["error"]="plan_cancelled";return
                    entry["status"]="completed";entry["result"]=copy.deepcopy(result)
                    if notice:
                        try:
                            if self._plan_notice_is_live_locked(rid,result):
                                title=(result.get("text") or "Agent reply ready")[:79]
                                self.gateway.watch.notifications.push({"id":self._plan_notice_id(rid),"app":"RiOS Agent","title":title,"body":""})
                        except Exception:pass
            except Exception as exc:
                code=exc.code if isinstance(exc,APIError) else "plan_failed"
                with self.lock:
                    cancelled=self.requests.cancelled(rid) or entry["status"]=="cancelled" or code=="plan_cancelled"
                    entry["status"]="cancelled" if cancelled else "failed";entry["error"]="plan_cancelled" if cancelled else code
                    if notice and not cancelled:
                        try:self.gateway.watch.notifications.push({"id":self._plan_notice_id(rid),"app":"RiOS Agent","title":f"Agent failed: {code}"[:79],"body":""})
                        except Exception:pass
                if not notice and not cancelled:raise
            finally:self._notify()
        if fast:
            complete(False)
            with self.lock:return self._async_reply(entry)
        threading.Thread(target=lambda:complete(True),daemon=True,name=f"rio-plan-{rid[:16]}").start()
        with self.lock:reply=self._async_reply(entry)
        if reply["status"]=="accepted":reply["text"]="Dispatched; result will arrive shortly."
        return reply

    def plan_async_status(self,rid,epoch):
        self._epoch(epoch)
        if not isinstance(rid,str) or not REQUEST.fullmatch(rid):raise APIError(400,"bad_request_id")
        with self.lock:
            entry=self.async_plans.get(rid)
            if not entry:
                if self.requests.cancelled(rid):
                    return {"ok":True,"request_id":rid,"status":"cancelled","result":None,"error":"plan_cancelled"}
                raise APIError(404,"async_plan_not_found")
            return self._async_reply(entry)

    def pi_run_status(self,rid,epoch):
        self._epoch(epoch)
        if not isinstance(rid,str) or not REQUEST.fullmatch(rid):raise APIError(400,"bad_request_id")
        with self.lock:
            run=self.pi_runs.get(rid)
            if not run:raise APIError(404,"pi_run_not_found")
            return {"ok":True,"run":{k:copy.deepcopy(v) for k,v in run.items() if k not in ("message","conversation_id")}}

    def _pi_next(self,rid,gate):
        with self.lock:
            run=self.pi_runs.get(rid)
            if not run or self.requests.cancelled(rid) or run["state"]!="running":raise APIError(409,"plan_cancelled")
            # Never use model text or previous conversations to expand scope.
            messages=[{"role":"user","content":run["message"]}]
            target,action,scope,params=self._validate_pi_call(gate["action"],gate["target"],messages)
            if "name" in params and not re.search(r"(?<![A-Za-z0-9_.-])"+re.escape(params["name"])+r"(?![A-Za-z0-9_.-])",run["message"]):raise APIError(502,"unprovided_filename")
            self._make_proposal_room()
            pid=self.next_id;checked_id(pid);self.next_id+=1
            ttl=min(self.ttl,max(0,int((gate["expires"]-self.wall()*1000)/1000)))
            if ttl<=0:raise APIError(409,"pi_approval_expired")
            expiry=int(self.wall()+ttl)
            exact={"id":pid,"session_epoch":self.gateway.epoch,"target":target,"action":action,
                   "scope":scope,"params":params,"expires_at":expiry}
            digest=hashlib.sha256(json.dumps(exact,sort_keys=True,separators=(",",":")).encode()).hexdigest()
            p=Proposal(pid,self.gateway.epoch,target,action,scope,json.dumps(params,sort_keys=True,separators=(",",":")),expiry,self.clock()+ttl,digest)
            self.proposals[pid]=p;self.states[pid]="pending";self.plan_ids[pid]=rid;self.plan_conversations[pid]=run["conversation_id"]
            run["proposal_ids"].append(pid);run["state"]="awaiting_approval"
            auto=self.snapshot()[0]["id"]==pid and action in READ_ONLY_ACTIONS and action in self.auto_approve_readonly
        self._notify()
        if auto:
            def auto_step2():
                try:
                    self.decide(pid,{"request_id":f"auto-{rid}-s2-{pid}","session_epoch":self.gateway.epoch,"digest":digest,"decision":"approve"})
                    try:
                        self.gateway.watch.notifications.push({"id":f"auto-{pid}","app":"RiOS Agent","title":f"Auto-approved: {action}","body":""})
                    except Exception:
                        pass
                except Exception:
                    pass
            threading.Thread(target=auto_step2,daemon=True,name=f"rio-auto-s2-{pid}").start()

    def _pi_outcome(self,tid):
        if tid is None:return {"state":"unconfirmed","artifact_verified":False}
        # Task workers already signal the gateway condition on every state
        # transition. Wait for a terminal state (bounded) rather than adding a
        # fixed polling delay to a fast local task.
        with self.gateway.cv:
            def ready():
                row=self.gateway.tasks.get(tid)
                return row is None or row["state"] not in ("queued","running","paused")
            self.gateway.cv.wait_for(ready,timeout=.18)
        t=self.gateway.task_record(tid)
        if t is None or t.get("outcome_unconfirmed"):return {"state":"unconfirmed","artifact_verified":False}
        state=t["state"]
        if state in ("queued","running","paused"):return None
        if state=="completed":
            try:
                # Re-read and validate the artifact using the existing scoped
                # attachment API; no bytes, hash, name or private data enter Pi.
                self.gateway.attachment(tid,tid)
                return {"state":"completed","artifact_verified":True}
            except (APIError,OSError):
                return {"state":"unconfirmed","artifact_verified":False}
        return {"state":state if state in ("failed","cancelled") else "unconfirmed","artifact_verified":False}

    def _pi_observed(self,rid,pid,tid,result):
        with self.lock:
            run=self.pi_runs.get(rid)
            if run and run["state"]!="cancelled":
                run["outcomes"].append({"proposal_id":pid,"task_id":tid,**copy.deepcopy(result)})
        self._notify()

    def _pi_ended(self,rid,state,text):
        with self.lock:
            run=self.pi_runs.get(rid)
            if not run or run["state"]=="cancelled":return
            run["state"]=state;run["text"]=text
            self.active_providers.pop(rid,None)
        self._notify()

    def decide(self,proposal_id,data):
        self._epoch(data.get("session_epoch"))
        checked_id(proposal_id)
        if set(data)!={"request_id","session_epoch","digest","decision"}:
            raise APIError(400,"bad_fields")
        rid=data.get("request_id"); digest=data.get("digest"); decision=data.get("decision")
        if not isinstance(digest,str) or not re.fullmatch("[0-9a-f]{64}",digest) or decision not in ("approve","reject","cancel"):
            raise APIError(400,"bad_decision")
        signature=json.dumps(["decision",proposal_id,data],sort_keys=True)
        execute=False
        handoff=False
        execute_connector=False
        source_rid=None
        accepted=False
        with self.lock:
            p=self.proposals.get(proposal_id)
            if not p: raise APIError(404,"proposal_not_found")
            if not hmac.compare_digest(digest,p.digest): raise APIError(409,"digest_mismatch")
            replay=self._request(rid,signature)
            if replay is not None: return {"ok":True,"proposal":self._current(proposal_id)}
            state=self._current(proposal_id)["state"]
            if state!="pending":
                self.requests.pop(rid,None)
                raise APIError(409,"proposal_not_pending")
            head=self.snapshot()
            if not head or head[0]["id"]!=proposal_id:
                self.requests.pop(rid,None)
                raise APIError(409,"approval_queued")
            source_rid=self.plan_ids.get(proposal_id)
            if decision in ("reject","cancel"):
                self.states[proposal_id]="rejected" if decision=="reject" else "cancelled"
            elif p.target=="connector":
                if p.action!="mcp.call" and not hasattr(self.gateway,"connector_registry"):
                    self.requests.pop(rid,None)
                    raise APIError(503,"connector_not_configured")
                self.states[proposal_id]="submitting"
                execute_connector=True
            elif p.target=="companion":
                if self.companion is None:
                    self.requests.pop(rid,None)
                    raise APIError(503,"companion_offline")
                self.states[proposal_id]="submitting"
                handoff=True
            else:
                self.states[proposal_id]="submitting"
                execute=True
            self._retire_plan_notice_locked(source_rid)
        try:
            if handoff:
                # Exactly one proposal submission, no remote approval/execution. The paired
                # companion separately verifies exact target/ref and requires local operator.
                kind,params=p.action,json.loads(p.params_json)
                if kind=="build.project":
                    from gateway.build_profiles import approved_handoff
                    kind,params=approved_handoff(self.gateway,p)
                try:
                    ref,peer=self.companion.propose(kind,params)
                except Exception:
                    raise APIError(502,"companion_proposal_failed") from None
                with self.lock:
                    self.companion_refs[proposal_id]=ref
                register=getattr(self.gateway,"register_companion",None)
                if not callable(register):
                    raise APIError(503,"companion_registration_offline")
                try:
                    summary="Build "+json.loads(p.params_json)["profile"] if p.action=="build.project" else p.action
                    tid=checked_id(register(ref,summary,self.companion))
                except Exception:
                    # Peer proposal exists; do not retry or claim remote cancellation.
                    raise APIError(502,"companion_registration_unconfirmed") from None
                with self.lock:
                    self.tasks[proposal_id]=tid
                    self.states[proposal_id]="awaiting_operator"
            if execute_connector:
                if __package__:
                    from .connectors.native import submit_approved_connector
                else:
                    from connectors.native import submit_approved_connector
                tid=checked_id(submit_approved_connector(self.gateway,p))
                with self.lock:
                    self.tasks[proposal_id]=tid
                    self.states[proposal_id]="submitted"
            if execute:
                params=json.loads(p.params_json)
                payload={"request_id":"plan-"+str(p.session_epoch)+"-"+str(p.id)+"-"+p.digest[:24],
                         "kind":p.action,"name":params["name"]}
                if p.action=="generate": payload["steps"]=params["steps"]
                response=self.gateway.submit(payload)
                tid=checked_id(response["task_id"])
                with self.lock:
                    self.tasks[proposal_id]=tid
                    self.states[proposal_id]="submitted"
            with self.lock:
                reply={"ok":True,"proposal":self._current(proposal_id)}
                self.requests[rid]=(signature,copy.deepcopy(reply))
                accepted=decision=="approve"
                return reply
        except (APIError,OSError,KeyError,ValueError,TypeError,ImportError) as e:
            err=e if isinstance(e,APIError) else APIError(502,"submit_failed")
            with self.lock:
                self.states[proposal_id]="failed"
                self.requests[rid]=(signature,err)
            raise err
        finally:
            self._notify()
            source_provider=self.active_providers.get(source_rid,self.provider)
            settled=getattr(source_provider,"settle_verified",None)
            finish_provider=getattr(source_provider,"finish_request",None)
            if source_rid and callable(settled):
                with self.lock:
                    run=self.pi_runs.get(source_rid)
                    tid=self.tasks.get(proposal_id)
                    live=run and run["state"]!="cancelled"
                    if live:
                        run["state"]="running"
                        if tid is not None:run["task_ids"].append(tid)
                if live:
                    declined_state=("rejected" if decision=="reject" else "cancelled" if decision=="cancel" else "failed")
                    settled(source_rid,allow=accepted,declined_state=declined_state,outcome=lambda:self._pi_outcome(tid),
                            next_review=lambda gate:self._pi_next(source_rid,gate),
                            observed=lambda result:self._pi_observed(source_rid,proposal_id,tid,result),
                            ended=lambda state,text:self._pi_ended(source_rid,state,text))
            elif source_rid and callable(finish_provider):
                finish_provider(source_rid,allow=accepted)
            if source_rid and not callable(settled):
                with self.lock:self.active_providers.pop(source_rid,None)

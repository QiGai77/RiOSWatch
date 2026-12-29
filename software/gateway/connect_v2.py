"""Owner-operated RiOS Connect integration with the existing native gateway.

Runs beside an explicitly paired foreground companion. Native clients reuse
/v1/plan, /v1/snapshot, /v1/proposals/ID/decision, /v1/actions and task attachments.
No model-selected arbitrary device operations and no automatic remote approval.
"""
from __future__ import annotations
import argparse, copy, getpass, hashlib, hmac, io, ipaddress, json, os, re, ssl, sys, threading, time, types
from pathlib import Path
if __package__ in (None,""):
    sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
from gateway.rio_gateway import (checked_id, Gateway, Handler, RiOSServer, RiOSTLSServer, APIError, MAX_FILE, MAX_BODY, validate_png,
    provider_from_environment, REQUEST, STATES, publish_verified_artifact, discard_owned_artifact)
from gateway.agent_planner import Planner, Proposal, MAX_PROPOSALS, unique_dict
from companion.connect.gateway_client import ConnectClient, ConnectRef, CompanionClientError

DIRECT={
    "电脑截图":("windows.screenshot",{}), "截取电脑屏幕":("windows.screenshot",{}),
    "手机截图":("android.screenshot",{}), "截取手机屏幕":("android.screenshot",{}),
    "检查手机连接":("android.status",{}), "手机连接状态":("android.status",{}),
    "查看工作区":("workspace.list",{"path":"."}), "列出工作区文件":("workspace.list",{"path":"."}),
    "computer screenshot":("windows.screenshot",{}),"phone screenshot":("android.screenshot",{}),
    "android status":("android.status",{}),"list workspace":("workspace.list",{"path":"."}),
    "手机相机截图":("android.camera_screenshot",{}),"查看手机相机":("android.camera_screenshot",{})
}
CONNECT_KINDS={"workspace.list","workspace.read","workspace.export","workspace.write","terminal.run",
    "windows.screenshot","windows.click","android.status","android.screenshot","android.tap","android.swipe","android.camera_screenshot","android.camera_shutter"}
FILE_SUFFIXES={".pdf",".docx",".pptx",".xlsx",".txt",".md",".csv",".tsv",".json",".png",".jpg",".jpeg",".webp",
    ".svg",".py",".c",".cpp",".h",".hpp",".js",".ts",".html",".css",".kicad_sch",".kicad_pcb",".dxf",".step",".stp",".log"}
HEX64=re.compile(r"[a-f0-9]{64}\Z")
def canon(obj):
    return json.dumps(obj,ensure_ascii=False,separators=(",",":"),sort_keys=True,allow_nan=False)

def problem(condition,code="bad_connect_parameters",status=400):
    if not condition:raise APIError(status,code)

def plain(s,n):
    try:
        return isinstance(s,str) and 0<len(s.encode("utf-8"))<=n and not any(ord(c)<32 or 0x202a<=ord(c)<=0x202e or 0x2066<=ord(c)<=0x2069 for c in s)
    except UnicodeError:return False

def integer(n,lo,hi):
    return type(n) is int and lo<=n<=hi

def path_check(value):
    # The actual companion independently validates paths, file status and owner scope.
    problem(plain(value,100) and not value.startswith(("/","\\")) and ":" not in value and not any(c in value for c in '<>|?*"'))
    parts=value.replace("\\","/").split("/")
    problem(not any(p==".." or (p!="." and p.startswith(".")) or p.endswith((" ",".")) and p!="." for p in parts))
    return value

def validate_direct(kind,p,workspace,camera_package=None):
    problem(isinstance(kind,str) and kind in CONNECT_KINDS and isinstance(p,dict),"bad_connect_kind")
    def keys(*names):problem(set(p)==set(names))
    if kind in ("workspace.list","workspace.read","workspace.export"):
        keys("path");target=path_check(p["path"])
        if kind=="workspace.export":problem(Path(target).suffix.lower() in FILE_SUFFIXES,"export_type_blocked")
        scope=kind.split(".")[1]+" "+target
    elif kind=="workspace.write":
        keys("path","text","expected_sha256");path_check(p["path"])
        problem(plain(p["text"],100) and (p["expected_sha256"] is None or isinstance(p["expected_sha256"],str) and HEX64.fullmatch(p["expected_sha256"])))
        # A small write is fully displayed rather than hiding text or expected hash.
        # Larger edits stay in the local companion UI, with full review before approval.
        scope="write "+canon(p)
    elif kind=="terminal.run":
        keys("argv","cwd","timeout");path_check(p["cwd"])
        problem(isinstance(p["argv"],list) and 1<=len(p["argv"])<=12 and all(plain(a,96) for a in p["argv"]) and integer(p["timeout"],1,120))
        # Never interpret a command string or choose an executable. Every argv,
        # working directory and timeout must be visible in the bounded scope.
        scope="cwd="+p["cwd"]+" "+str(p["timeout"])+"s "+canon(p["argv"])
    elif kind in ("windows.screenshot","android.status","android.screenshot","android.camera_screenshot"):
        keys();scope=kind.replace("."," ")+"; local approval"
    else:
        swipe=kind=="android.swipe"
        keys("screenshot_id","x","y",*(("x2","y2","duration_ms") if swipe else ()))
        problem(isinstance(p["screenshot_id"],str) and re.fullmatch(r"[a-f0-9]{12}",p["screenshot_id"]))
        problem(all(integer(p[k],0,8191) for k in (("x","y","x2","y2") if swipe else ("x","y"))))
        if swipe:problem(integer(p["duration_ms"],100,2000))
        scope=("swipe "+str(p["x"])+","+str(p["y"])+"->"+str(p["x2"])+","+str(p["y2"])+" "+str(p["duration_ms"])+"ms" if swipe else kind.split(".")[1]+" "+str(p["x"])+","+str(p["y"]))+" frame "+p["screenshot_id"]
    # Workspace name identifies the paired local owner scope. Fail closed rather
    # than rendering an action whose arguments are truncated on a native watch.
    if kind in ("android.camera_screenshot","android.camera_shutter"):
        problem(isinstance(camera_package,str) and plain(camera_package,128),"camera_not_configured",503)
        scope=scope+" @"+camera_package
    if kind.startswith("workspace.") or kind=="terminal.run":
        problem(plain(workspace,60),"bad_workspace_name")
        scope="@"+workspace+" "+scope
    problem(plain(scope,95),"connect_proposal_display_limit",409)
    return scope

class ConnectPlanner(Planner):
    _connect_revoked=False

    def request_connect(self,data):
        problem(isinstance(data,dict) and set(data)=={"request_id","session_epoch","kind","params"},"bad_fields")
        self._epoch(data["session_epoch"])
        kind,params=data["kind"],data["params"]
        rid=data["request_id"]
        problem(not isinstance(rid,str) or not re.fullmatch(r"personal-[a-f0-9]{48}",rid),"reserved_personal_scope")
        signature=canon(["connect",data])
        with self.lock:
            # Delivery retries and request conflicts are local operations, not
            # dependent on a second successful round trip to the companion.
            replay=self._request(rid,signature)
            if replay is not None:
                replay["proposal"]=self._current(replay["proposal"]["id"])
                return replay
        try:
            problem(isinstance(self.companion,ConnectClient) and not self.companion._disconnected and not self._connect_revoked,"connect_offline",503)
            try:self.companion.status_info()
            except CompanionClientError:raise APIError(503,"connect_offline") from None
            scope=validate_direct(kind,params,self.companion.workspace(),self.companion.camera_package())
            problem(kind in self.companion.capabilities(),"connect_capability_unavailable",503)
            with self.lock:
                problem(not self.requests.cancelled(rid),"plan_cancelled",409)
                problem(not self._connect_revoked and not self.companion._disconnected,"connect_offline",503)
                if self.busy or any(self._current(pid)["state"]=="pending" for pid in self.proposals):
                    raise APIError(409,"approval_pending")
                self._make_proposal_room()
                pid=self.next_id;checked_id(pid);self.next_id+=1
                ttl=int(self.wall()+self.ttl)
                fields={"id":pid,"session_epoch":self.gateway.epoch,"target":"companion","action":kind,
                        "scope":scope,"params":params,"expires_at":ttl}
                digest=hashlib.sha256(json.dumps(fields,sort_keys=True,separators=(",",":"),ensure_ascii=True).encode()).hexdigest()
                self.proposals[pid]=Proposal(pid,self.gateway.epoch,"companion",kind,scope,
                    json.dumps(params,sort_keys=True,separators=(",",":"),ensure_ascii=True),ttl,self.clock()+self.ttl,digest)
                self.states[pid]="pending";self.plan_ids[pid]=rid
                reply={"ok":True,"text":"Review this action, then approve separately on the paired device.","proposal":self._current(pid)}
                self.requests[rid]=(signature,copy.deepcopy(reply))
        except APIError:
            with self.lock:
                # Cancellation wins over a concurrent offline/validation error.
                if self.requests.cancelled(rid):raise APIError(409,"plan_cancelled") from None
                self.requests.pop(rid,None)
            raise
        self._notify()
        return reply

    @staticmethod
    def _direct_kind_params(message):
        msg=message.strip()
        kind_params=DIRECT.get(msg.lower().rstrip("。.!！"))
        if msg.startswith("connect "):
            try:
                obj=json.loads(msg[8:],object_pairs_hook=unique_dict,parse_constant=lambda _: (_ for _ in ()).throw(ValueError()))
                if not isinstance(obj,dict) or set(obj)!={"kind","params"}:raise ValueError
                kind_params=(obj["kind"],obj["params"])
            except (ValueError,TypeError):
                raise APIError(400,"bad_connect_command") from None
        return kind_params

    def requires_provider(self,message):
        return self._direct_kind_params(message) is None and super().requires_provider(message)

    def plan(self,data):
        # Voice transport already sends the recognized user turn to /v1/plan.
        # Exact phrases do not need a model and never fabricate a target.
        if isinstance(data,dict) and isinstance(data.get("message"),str):
            kind_params=self._direct_kind_params(data["message"])
            if kind_params:
                problem(set(data)<= {"message","request_id","session_epoch","conversation_id"},"bad_fields")
                cid=data.get("conversation_id","default")
                problem(isinstance(cid,str) and REQUEST.fullmatch(cid),"bad_message")
                problem(not re.fullmatch(r"personal-[a-f0-9]{48}",cid),"reserved_personal_scope")
                return self.request_connect({"request_id":data.get("request_id"),"session_epoch":data.get("session_epoch"),
                    "kind":kind_params[0],"params":kind_params[1]})
        return super().plan(data)

    def cancel_pending_connect(self):
        changed=False
        cancel_ids=[]
        with self.lock:
            # Close the local admission gate before revocation goes over the wire.
            self._connect_revoked=True
            for pid,p in self.proposals.items():
                if (p.action in CONNECT_KINDS or p.action=="build.project") and self.states[pid]=="pending":
                    self.states[pid]="cancelled";changed=True
                    source=self.plan_ids.get(pid)
                    if source:
                        self.requests.cancel(source)
                        self._retire_plan_notice_locked(source)
                        cancel_ids.append(source)
        if changed:self._notify()
        cancel_provider=getattr(self.provider,"cancel_request",None)
        if callable(cancel_provider):
            for source in cancel_ids:cancel_provider(source)

def file_name(name,fallback):
    if isinstance(name,str) and re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9_.-]{0,39}",name):
        return name
    if isinstance(name,str) and Path(name).suffix.lower() in FILE_SUFFIXES:
        return "export"+Path(name).suffix.lower()
    return fallback

def actual_screen(raw,meta):
    """Verify source PNG first; normalize an oversized capture for native preview.
    Never substitute a synthetic picture. Source dimensions and hash remain metadata.
    """
    from PIL import Image
    with Image.open(io.BytesIO(raw)) as source:
        if source.format!="PNG" or getattr(source,"n_frames",1)!=1 or not 1<=source.width<=8192 or not 1<=source.height<=8192 or source.width*source.height>24_000_000:
            raise ValueError("invalid screenshot dimensions")
        if (source.width,source.height)!=(meta.get("width"),meta.get("height")):raise ValueError("screenshot metadata mismatch")
        if source.width<=2048 and source.height<=2048 and source.width*source.height<=4_000_000:
            validate_png(raw)
            return raw,False
        image=source.convert("RGB")
        image.thumbnail((1950,1950),Image.Resampling.LANCZOS)
        out=io.BytesIO();image.save(out,format="PNG")
        b=out.getvalue();validate_png(b);return b,True

class ConnectGateway(Gateway):
    def __init__(self,workspace,token,client,provider=None,step_delay=.12,planner_provider=None):
        if not isinstance(client,ConnectClient):raise ValueError("Explicit paired ConnectClient required")
        self.connect_client=client
        super().__init__(workspace,token,provider,step_delay,planner_provider,companion=client)
        self.planner=ConnectPlanner(self,provider=planner_provider,companion=client)

    def disconnect_connect(self):
        # Fence active workers and late registrations before the revocation
        # round trip. Never hold a local state lock across the network call.
        with self.cv:
            self.companion_revoked=True
            changed=False
            for tid,job in self.companion_jobs.items():
                task=self.tasks.get(tid)
                if task is not None and task["state"] in ("queued","running","paused") and not job["stop"]:
                    job["stop"]=True
                    task["subtitle"]="Stop requested; awaiting companion"
                    changed=True
            if changed:self.bump()
        self.planner.cancel_pending_connect()
        # Stop active jobs using the paired companion's session revoke. Keep
        # already delivered owner-authorized artifacts as normal local results.
        self.connect_client.disconnect()
        return {"ok":True,"connected":False}

    def _companion_worker(self,task_id,ref,client,taskdir):
        if not isinstance(ref,ConnectRef):
            return Gateway._companion_worker(self,task_id,ref,client,taskdir)
        execution_sent=False;execution_observed=False;verified_terminal=None;stop_sent=False;deadline=time.monotonic()+260
        def publish(state,subtitle,progress=-1,*,outcome_unconfirmed=False):
            return self._publish_companion_task(task_id,state,subtitle,progress,outcome_unconfirmed=outcome_unconfirmed)
        def interrupted(timeout=False):
            # A verified failure/cancellation remains authoritative even if
            # its optional full output cannot be fetched. A success without
            # a verified artifact cannot be presented as completed.
            if verified_terminal=="failed":
                publish("failed","Connect reported failure; output unavailable")
            elif verified_terminal=="cancelled":
                publish("cancelled","Connect cancelled; output unavailable")
            elif execution_sent or execution_observed or verified_terminal=="succeeded":
                publish("failed","Connect result unconfirmed; "+("status timeout" if timeout else "check locally"),outcome_unconfirmed=True)
            else:
                publish("failed","Connect "+("status timeout" if timeout else "unavailable")+" before execution; check locally")
        def terminal_subtitle(p):
            result=p.get("result")
            code=result.get("exit_code") if isinstance(result,dict) else None
            if p["status"]=="cancelled":return "Cancelled; output ready"
            if type(code) is int:return f"Exit {code}; output ready"
            return "Command failed; output ready" if p["status"]=="failed" else "Verified Connect result"
        def running_subtitle(p):
            n=p.get("output_bytes");age=p.get("last_output_age_ms")
            if type(n) is not int or not 0<=n<=2*1024*1024:return "Connect executing"
            if age is None:return "Running; no output yet"
            if type(age) is not int or not 0<=age<=86400000:return "Connect executing"
            # Only bounded metadata on the watch. Never stream raw command text into task cards.
            amount=f"{n} B" if n<1024 else f"{n//1024} KiB"
            return f"Output {amount}; {age//1000}s ago"+(" (capped)" if p.get("truncated") is True else "")
        def attach(p):
            result=p.get("result")
            kind=p["kind"];extra={};is_image=False
            if kind in ("windows.screenshot","android.screenshot","android.camera_screenshot"):
                b,meta=client.artifact(ref);raw,scaled=actual_screen(b,meta)
                name="screen-"+ref.id+".png";mime="image/png";is_image=True
                extra={"source_sha256":meta["sha256"],"source_width":meta["width"],"source_height":meta["height"],
                    "frame_id":ref.id,"scaled":scaled}
            elif kind=="workspace.export":
                raw,meta=client.artifact(ref);name=file_name(meta.get("name"),"export.bin");mime="application/octet-stream"
                if name.lower().endswith(".png"):
                    try:validate_png(raw);is_image=True;mime="image/png"
                    except APIError:pass  # Preserve exact selected bytes; don't advertise a bad preview.
                extra={"source_sha256":meta["sha256"]}
            elif kind=="workspace.read":
                if not isinstance(result,dict) or not isinstance(result.get("text"),str):raise ValueError("invalid read payload")
                raw=result["text"].encode("utf-8")
                if len(raw)!=result.get("bytes") or not hmac.compare_digest(hashlib.sha256(raw).hexdigest(),result.get("sha256","")):raise ValueError("read payload failed integrity check")
                name=file_name(Path(p["params"]["path"]).name,"result.txt");mime="text/plain"
            elif kind=="terminal.run":
                # Nonzero/timeout also delivers actual output, not a fabricated 'done'.
                if not isinstance(p.get("stdout"),str) or not isinstance(p.get("stderr"),str):raise ValueError("bad terminal output")
                data={"state":p["status"],"result":result,"stdout":p["stdout"],"stderr":p["stderr"],
                    "truncated":p.get("truncated"),"error":p.get("error")}
                raw=json.dumps(data,ensure_ascii=False,indent=2).encode("utf-8");name="terminal-result.json";mime="application/json"
            else:
                raw=json.dumps(result,ensure_ascii=False,indent=2).encode("utf-8");name="connect-result.json";mime="application/json"
            if len(raw)>MAX_FILE:raise APIError(413,"attachment_limit")
            with self.cv:
                if self.tasks[task_id]["state"] not in STATES:return
                info=publish_verified_artifact(taskdir/name,raw)
                attachment={"id":task_id,"task_id":task_id,"is_image":is_image,"name":name,
                    "size":len(raw),"sha256":hashlib.sha256(raw).hexdigest(),"mime":mime,**extra}
                success=p["status"]=="succeeded"
                terminal_state="completed" if success else "cancelled" if p["status"]=="cancelled" else "failed"
                subtitle=terminal_subtitle(p) if kind=="terminal.run" else "Verified Connect result"
                if not self._publish_companion_task(task_id,terminal_state,subtitle,100 if success else -1,attachment):
                    discard_owned_artifact(taskdir/name,info)
        try:
            while time.monotonic()<deadline:
                with self.cv:
                    if self.tasks[task_id]["state"] not in STATES or (self.closing and not execution_sent):return
                    wants_stop=self.companion_jobs[task_id]["stop"]
                if wants_stop and not stop_sent:
                    stop_sent=True;p=client.stop(ref)
                else:p=client.status(ref,summary=True)
                state=p["status"]
                execution_observed=execution_observed or state in ("running","succeeded")
                if state=="approved" and not execution_sent and not wants_stop:
                    # Linearize the local execution claim against a watch stop.
                    # Keep the companion network call outside the state lock.
                    with self.cv:
                        if self.closing:return
                        if self.companion_jobs[task_id]["stop"]:continue
                        execution_sent=True
                        if not publish("running","Local owner approved; executing"):return
                    p=client.execute(ref);state=p["status"]
                    execution_observed=execution_observed or state in ("running","succeeded")
                if state=="succeeded" or p["kind"]=="terminal.run" and (state=="failed" or state=="cancelled" and execution_sent):
                    with self.cv:
                        if self.tasks[task_id]["state"] not in STATES:return
                    verified_terminal=state
                    # A compact polling response never becomes a result artifact. Fetch the
                    # complete, independently authorized terminal snapshot once at completion.
                    if p["kind"]=="terminal.run" and "stdout" not in p:
                        p=client.status(ref)
                        if p["status"]!=state:
                            # Contradictory authenticated terminal snapshots
                            # cannot establish either outcome.
                            verified_terminal=None;execution_observed=True
                            raise ValueError("terminal state changed")
                    attach(p);return
                if state in ("cancelled","rejected","expired"):
                    publish("cancelled","Connect "+state);return
                if state=="failed":
                    publish("failed","Connect reported failure");return
                if state=="running":publish("running",running_subtitle(p) if p["kind"]=="terminal.run" else "Connect executing")
                elif state=="proposed":publish("queued","Awaiting local operator approval")
                with self.cv:self.cv.wait(timeout=.25)
            interrupted(timeout=True)
        except (CompanionClientError,APIError,OSError,ValueError,KeyError,TypeError,ImportError):
            interrupted()

def read_connect_body(handler):
    problem(not handler.headers.get("Transfer-Encoding") and handler.headers.get("Content-Type","").split(";")[0].lower()=="application/json","json_required",415)
    try:length=int(handler.headers.get("Content-Length",""))
    except ValueError:raise APIError(400,"bad_length") from None
    problem(0<length<=MAX_BODY,"body_limit",413)
    raw=handler.rfile.read(length);problem(len(raw)==length,"bad_length")
    try:obj=json.loads(raw,object_pairs_hook=unique_dict,parse_constant=lambda _: (_ for _ in ()).throw(ValueError()))
    except (ValueError,UnicodeError):raise APIError(400,"bad_json") from None
    problem(isinstance(obj,dict),"bad_json")
    return obj

class ConnectHandler(Handler):
    def route(self,method):
        if not self.path.startswith("/v1/connect/"):
            return super().route(method)
        g=self.server.gateway
        try:
            problem(g.auth(self.headers.get("Authorization")),"unauthorized",401)
            problem(self.headers.get("Origin") is None,"cross_origin_blocked",403)
            problem(self.headers.get("X-RIO-Session")==str(g.epoch),"session_mismatch",409)
            if self.path=="/v1/connect/status" and method=="GET":
                try:self.send_json(200,{"ok":True,**g.connect_client.status_info()})
                except CompanionClientError:self.send_json(200,{"ok":True,"connected":False,"capabilities":[]})
            elif self.path=="/v1/connect/proposals" and method=="POST":
                self.send_json(200,g.planner.request_connect(read_connect_body(self)))
            elif self.path=="/v1/connect/disconnect" and method=="POST":
                problem(read_connect_body(self)=={},"bad_fields")
                try:self.send_json(200,g.disconnect_connect())
                except CompanionClientError:raise APIError(502,"connect_revocation_unconfirmed") from None
            else:raise APIError(404,"not_found")
        except APIError as e:self.send_json(e.status,{"ok":False,"error":e.code})
        except (OSError,TimeoutError):self.close_connection=True

class ConnectServer(RiOSServer):
    def server_close(self):
        g=getattr(self,"gateway",None)
        if g:
            g.begin_shutdown()
            try:g.disconnect_connect()
            except CompanionClientError:pass
        super().server_close()

class ConnectTLSServer(RiOSTLSServer):
    def server_close(self):
        g=getattr(self,"gateway",None)
        if g:
            g.begin_shutdown()
            try:g.disconnect_connect()
            except CompanionClientError:pass
        super().server_close()

def serve_connect(workspace,token,client,port=8765,provider=None,planner_provider=None,step_delay=.12,
                  tls_bind=None,tls_cert=None,tls_key=None):
    if any((tls_bind,tls_cert,tls_key)):
        if not all((tls_bind,tls_cert,tls_key)):raise ValueError("All gateway TLS parameters required")
        addr=ipaddress.IPv4Address(tls_bind)
        if not addr.is_loopback and not any(addr in ipaddress.IPv4Network(n) for n in ("10.0.0.0/8","172.16.0.0/12","192.168.0.0/16")):
            raise ValueError("Explicit private IPv4 gateway listener only")
        if len(token)<32:raise ValueError("TLS gateway token needs at least 32 characters")
        ctx=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER);ctx.minimum_version=ssl.TLSVersion.TLSv1_2
        ctx.load_cert_chain(tls_cert,tls_key)
        s=ConnectTLSServer((str(addr),port),ConnectHandler,ctx)
    else:
        s=ConnectServer(("127.0.0.1",port),ConnectHandler)
    try:
        s.daemon_threads=True;s.gateway=ConnectGateway(workspace,token,client,provider,step_delay,planner_provider)
        return s
    except BaseException:
        s.server_close();raise

def install(server,client,planner_provider=None):
    """Attach Connect to a fresh existing native gateway (before serve_forever).

    Preserves Gateway identity and prior watch-services/backend instance, allowing
    independent modules to layer the RequestHandlerClass afterwards. Refuses to
    silently replace a live planner or switch the identity of an approved device.
    """
    g=server.gateway
    if not isinstance(client,ConnectClient) or getattr(g,"connect_client",None) is not None:
        raise ValueError("Fresh gateway and explicit paired ConnectClient required")
    with g.cv:
        if g.tasks or g.requests or g.planner.proposals or g.planner.requests or g.planner.busy:
            raise ValueError("Install Connect before serving any requests")
        old_provider=g.planner.provider if planner_provider is None else planner_provider
        if g.planner.companion is not None:
            raise ValueError("Existing legacy companion paired; do not replace")
        g.connect_client=client
        g.planner=ConnectPlanner(g,provider=old_provider,companion=client)
        g.disconnect_connect=types.MethodType(ConnectGateway.disconnect_connect,g)
        g._companion_worker=types.MethodType(ConnectGateway._companion_worker,g)
    previous=server.RequestHandlerClass
    class InstalledHandler(previous):
        def route(self,method):
            if self.path.startswith("/v1/connect/"):
                # ConnectHandler's implementation dispatches only matching paths;
                # all other existing and future module routes retain the previous handler.
                return ConnectHandler.route(self,method)
            return super().route(method)
    server.RequestHandlerClass=InstalledHandler
    old_close=server.server_close
    def close():
        g.begin_shutdown()
        try:g.disconnect_connect()
        except CompanionClientError:pass
        old_close()
    server.server_close=close
    return server

def main():
    p=argparse.ArgumentParser(description="RiOS native gateway with separately approved local Connect")
    p.add_argument("--workspace",required=True);p.add_argument("--port",type=int,default=8765)
    p.add_argument("--connect-url",required=True,help="explicit loopback or private LAN HTTPS endpoint")
    p.add_argument("--connect-ca");p.add_argument("--tls-bind");p.add_argument("--tls-cert");p.add_argument("--tls-key")
    a=p.parse_args()
    if not sys.stdin.isatty():
        p.error("Pairing requires a visible interactive owner console")
    code=getpass.getpass("One-time code from the Connect console: ")
    token=os.getenv("RIO_GATEWAY_TOKEN") or getpass.getpass("RiOS gateway bearer token: ")
    client=ConnectClient.pair(a.connect_url,code,"RiOS native gateway",a.connect_ca)
    del code
    try:
        with serve_connect(a.workspace,token,client,a.port,provider_from_environment(),tls_bind=a.tls_bind,
            tls_cert=a.tls_cert,tls_key=a.tls_key) as s:
            host,port=s.server_address
            print("RiOS gateway online:",("https" if a.tls_bind else "http")+f"://{host}:{port}",flush=True)
            print("Companion requires separate local approval. Ctrl+C disconnects this paired session.",flush=True)
            try:s.serve_forever()
            except KeyboardInterrupt:pass
    finally:
        try:client.disconnect()
        except CompanionClientError:pass
if __name__=="__main__":
    main()

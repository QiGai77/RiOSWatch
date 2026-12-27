"""RiOS Connect: explicitly authorized owner-local development and device bridge.

The service runs in the foreground, with one-use pairing, in-memory short-lived
sessions, exact local approval per operation, bounded I/O and no public listener.
It intentionally does not install ADB, enable debugging, elevate or persist.
"""
from __future__ import annotations
import argparse, base64, contextlib, hashlib, http.server, ipaddress, io, json, os, pathlib, re, secrets, signal, socket, ssl, stat, subprocess, sys, threading, time, urllib.parse
from dataclasses import dataclass, field

MAX_JSON=196608
MAX_TEXT=98304
MAX_OUTPUT=262144
MAX_IMAGE=8*1024*1024
MAX_EXPORT=8*1024*1024
EXPORT_EXTS={".pdf",".docx",".pptx",".xlsx",".txt",".md",".csv",".tsv",".json",".png",".jpg",".jpeg",".webp",".svg",".py",".c",".cpp",".h",".hpp",".js",".ts",".html",".css",".kicad_sch",".kicad_pcb",".dxf",".step",".stp",".log"}
SESSION_TTL=900
PENDING_TTL=120
JOB_LIMIT=64
TERMINAL={"succeeded","failed","rejected","cancelled","expired"}
class Error(Exception):
    def __init__(self,status,code):self.status=status;self.code=code
def require(value,code="invalid_request",status=400):
    if not value:raise Error(status,code)
def compact(x):return json.dumps(x,ensure_ascii=False,separators=(",",":"),sort_keys=True)
def sha(x):return hashlib.sha256(x).hexdigest()
def now():return time.monotonic()
def token():return secrets.token_urlsafe(32)
def text(v,n=256):return isinstance(v,str) and 0<len(v)<=n and not any(ord(c)<32 or 0x202a<=ord(c)<=0x202e or 0x2066<=ord(c)<=0x2069 for c in v)
def exact(p,k):require(isinstance(p,dict) and set(p)==set(k),"invalid_parameters")
def parse_json(b):
    def pairs(items):
        out={}
        for k,v in items:
            require(k not in out,"duplicate_json_key");out[k]=v
        return out
    try:return json.loads(b.decode("utf-8"),object_pairs_hook=pairs,parse_constant=lambda _ : (_ for _ in ()).throw(ValueError()))
    except Error:raise
    except Exception:raise Error(400,"invalid_json")
def is_int(x,lo,hi):return type(x) is int and lo<=x<=hi
def is_link(p):
    try:return p.is_symlink() or (os.name=="nt" and bool(p.lstat().st_file_attributes & 0x400))
    except FileNotFoundError:return False
def safe_rel(root,p,exists=True):
    require(isinstance(p,str) and len(p)<=512 and "\x00" not in p and not any(ord(c)<32 for c in p),"invalid_path")
    p=p.replace("\\","/")
    require(not p.startswith("/") and ":" not in p,"absolute_path")
    parts=[x for x in p.split("/") if x not in ("",".")]
    require(not any(x==".." or x.startswith(".") or x.endswith((" ",".")) or re.search(r'[<>|?*"]',x) or x.lower() in ("con","prn","aux","nul") or re.match(r"(?i)^(com|lpt)[1-9](?:\.|$)",x) for x in parts),"path_blocked")
    cur=root
    for p1 in parts:
        cur=cur/p1
        require(not is_link(cur),"symlink_blocked")
    try:resolved=cur.resolve(strict=exists)
    except (OSError,RuntimeError):raise Error(404,"not_found")
    require(resolved.is_relative_to(root),"path_escape")
    return resolved
def regular_read(p):
    require(p.is_file() and not is_link(p),"not_regular_file")
    require(p.stat().st_size<=MAX_TEXT,"file_too_large")
    with p.open("rb") as f:b=f.read(MAX_TEXT+1)
    require(len(b)<=MAX_TEXT,"file_too_large")
    try:s=b.decode("utf-8")
    except UnicodeDecodeError:raise Error(400,"not_utf8")
    return s,b
def validate_png(raw):
    import struct
    require(len(raw)<=MAX_IMAGE and len(raw)>=33 and raw[:8]==b"\x89PNG\r\n\x1a\n" and raw[12:16]==b"IHDR","invalid_screenshot")
    w,h=struct.unpack(">II",raw[16:24]);require(1<=w<=8192 and 1<=h<=8192 and w*h<=24000000,"invalid_image_size")
    return w,h

@dataclass
class Session:
    id:str;digest:str;label:str;expiry:float;dev_until:float=0.0
@dataclass
class Job:
    id:str;session:str;kind:str;params:dict;target:dict;digest:str;created:float
    state:str="pending";remote_approved:bool=False;result:dict|None=None;error:str|None=None
    started:float=0;end:float=0;cancel:threading.Event=field(default_factory=threading.Event)
    image:bytes|None=None;file:bytes|None=None;stdout:bytearray=field(default_factory=bytearray)
    stderr:bytearray=field(default_factory=bytearray);truncated:bool=False;last_output_at:float=0
    process:subprocess.Popen|None=None
    def public(self,include_output=True):
        # Exact immutable proposal, no local filesystem absolute path or operator token.
        out={"id":self.id,"kind":self.kind,"params":self.params,"target":self.target,"digest":self.digest,"state":self.state,
                "expires_in":max(0,int(self.created+PENDING_TTL-now())) if self.state in ("pending","approved") else 0,
                "result":self.result,"error":self.error,"output_bytes":len(self.stdout)+len(self.stderr),
                "last_output_age_ms":min(86400000,max(0,int(((self.end or now())-self.last_output_at)*1000))) if self.last_output_at else None,
                "truncated":self.truncated,"has_image":self.image is not None,"has_file":self.file is not None,
                "approval_origin":("remote_dev" if self.remote_approved else "local") if self.state=="approved" or self.started else None}
        if include_output:
            out.update(stdout=bytes(self.stdout).decode("utf-8","replace"),stderr=bytes(self.stderr).decode("utf-8","replace"))
        return out

class Bridge:
    def __init__(self,workspace,desktop=False,adb=None,serial=None,clock=now,camera_package=None):
        require(pathlib.Path(workspace).is_dir(),"workspace_missing")
        raw=pathlib.Path(workspace).absolute()
        require(not is_link(raw),"workspace_link")
        self.root=raw.resolve(strict=True);require(self.root!=pathlib.Path(self.root.anchor),"drive_root_blocked")
        require(self.root!=pathlib.Path.home().resolve(),"home_root_blocked")
        self.desktop=bool(desktop and os.name=="nt");self.adb=str(pathlib.Path(adb).resolve(strict=True)) if adb else None
        if self.adb:require(pathlib.Path(self.adb).is_file() and isinstance(serial,str) and bool(re.fullmatch(r"[A-Za-z0-9._:\-]{2,128}",serial)),"invalid_adb_serial")
        self.serial=serial if self.adb else None
        require(camera_package is None or self.adb and isinstance(camera_package,str) and len(camera_package)<=128 and bool(re.fullmatch(r"[A-Za-z][A-Za-z0-9_]*(?:\.[A-Za-z][A-Za-z0-9_]*)+",camera_package)),"invalid_camera_package")
        self.camera_package=camera_package
        self.clock=clock;self.lock=threading.RLock();self.pairing=None;self.sessions={};self.jobs={};self.screens={}
        self.closed=False
    def caps(self):
        a=["workspace.list","workspace.read","workspace.write","workspace.export","terminal.run"]
        if self.desktop:a+=["windows.screenshot","windows.click"]
        if self.adb:a+=["android.status","android.screenshot","android.tap","android.swipe"]
        if self.adb and self.camera_package:a+=["android.camera_screenshot","android.camera_shutter"]
        return a
    def expire(self):
        t=now()
        with self.lock:
            for j in self.jobs.values():
                if j.state in ("pending","approved") and (t>j.created+PENDING_TTL or j.remote_approved and (j.session not in self.sessions or self.sessions[j.session].dev_until<t)):j.state="expired";j.error="approval_expired"
            for s in list(self.sessions.values()):
                if t>s.expiry:self.revoke(s.id)
                elif s.dev_until and t>s.dev_until:
                    s.dev_until=0
                    for j in self.jobs.values():
                        if j.session==s.id and j.remote_approved and j.state=="running":j.cancel.set()
    def pair_code(self):
        with self.lock:
            code=secrets.token_hex(6).upper();self.pairing={"digest":sha(code.encode()),"expires":now()+90,"attempts":5}
            return code
    def pair(self,body):
        exact(body,["code","label"]);require(text(body["code"],24) and text(body["label"],48),"invalid_pair")
        with self.lock:
            self.expire();p=self.pairing
            require(p and p["expires"]>=now() and p["attempts"]>0,"pair_code_expired",403)
            p["attempts"]-=1
            require(secrets.compare_digest(sha(body["code"].strip().upper().encode()),p["digest"]),"pair_code_invalid",403)
            self.pairing=None
            require(len(self.sessions)<5,"session_limit",429)
            t=token();s=Session(secrets.token_hex(8),sha(t.encode()),body["label"],now()+SESSION_TTL);self.sessions[s.id]=s
            return {"session":s.id,"token":t,"expires_in":SESSION_TTL,"workspace":self.root.name,"host":socket.gethostname(),"capabilities":self.caps()}
    def auth(self,h):
        self.expire();require(h.startswith("Bearer ") and len(h)<=160,"unauthorized",401)
        d=sha(h[7:].encode())
        with self.lock:
            s=next((s for s in self.sessions.values() if secrets.compare_digest(s.digest,d)),None)
            require(s is not None,"unauthorized",401);return s
    def validate(self,s,k,p):
        require(k in self.caps(),"capability_disabled",403)
        target={"workspace":self.root.name}
        if k=="workspace.list":
            exact(p,["path"]);q=safe_rel(self.root,p["path"]);require(q.is_dir(),"not_directory")
        elif k=="workspace.read":
            exact(p,["path"]);q=safe_rel(self.root,p["path"]);require(q.is_file(),"not_regular_file")
        elif k=="workspace.export":
            exact(p,["path"]);q=safe_rel(self.root,p["path"]);require(q.is_file() and q.suffix.lower() in EXPORT_EXTS,"export_type_blocked")
            info=q.stat();require(0<info.st_size<=MAX_EXPORT,"file_too_large")
            # Only metadata before approval; bytes are not opened until execution.
            target.update({"name":q.name,"bytes":info.st_size,"mtime_ns":info.st_mtime_ns,"dev":info.st_dev,"ino":info.st_ino,
                           "warning":"Exports the exact selected file to the paired client; inspect contents/privacy before approval."})
        elif k=="workspace.write":
            exact(p,["path","text","expected_sha256"])
            q=safe_rel(self.root,p["path"],False);require(q!=self.root and q.parent.is_dir(),"invalid_parent")
            require(isinstance(p["text"],str) and len(p["text"].encode("utf-8"))<=MAX_TEXT,"file_too_large")
            require(p["expected_sha256"] is None or isinstance(p["expected_sha256"],str) and re.fullmatch(r"[0-9a-f]{64}",p["expected_sha256"]),"invalid_hash")
            if q.exists():require(q.is_file() and p["expected_sha256"] is not None,"existing_file_requires_hash",409)
        elif k=="terminal.run":
            exact(p,["argv","cwd","timeout"])
            require(isinstance(p["argv"],list) and 1<=len(p["argv"])<=32 and all(text(x,2048) for x in p["argv"]) and sum(len(x) for x in p["argv"])<=8192,"invalid_argv")
            require(is_int(p["timeout"],1,120),"invalid_timeout")
            q=safe_rel(self.root,p["cwd"]);require(q.is_dir(),"invalid_cwd")
            # Resolve the executable before approving. The PC operator reviews the actual
            # binary and all argv; no shell interpolation, no model-driven privilege escalation.
            import shutil
            exe=p["argv"][0]
            if os.path.isabs(exe):
                real=pathlib.Path(exe).resolve(strict=True)
            else:
                require("/" not in exe and "\\" not in exe,"executable_requires_absolute_or_path")
                found=shutil.which(exe);require(found is not None,"executable_not_found",404);real=pathlib.Path(found).resolve(strict=True)
            require(real.is_file(),"executable_not_found",404)
            if os.name=="nt":require(real.suffix.lower()==".exe","use_native_exe_not_batch")
            stat=real.stat();target.update({"executable":str(real),"executable_size":stat.st_size,"executable_mtime_ns":stat.st_mtime_ns,"cwd":str(q),"warning":"Runs as current OS user. CWD is not an OS sandbox; command may access other files."})
        elif k in ("windows.screenshot","android.status","android.screenshot","android.camera_screenshot"):exact(p,[])
        elif k in ("windows.click","android.tap","android.swipe","android.camera_shutter"):
            keys=["screenshot_id","x","y"] if k!="android.swipe" else ["screenshot_id","x","y","x2","y2","duration_ms"]
            exact(p,keys);f=self.screens.get((s.id,k.split(".")[0]))
            require(f and f["id"]==p["screenshot_id"] and now()-f["at"]<=120,"fresh_screenshot_required",409)
            require(is_int(p["x"],0,f["w"]-1) and is_int(p["y"],0,f["h"]-1),"coordinates_out_of_bounds")
            if k=="android.swipe":require(is_int(p["x2"],0,f["w"]-1) and is_int(p["y2"],0,f["h"]-1) and is_int(p["duration_ms"],100,2000),"invalid_swipe")
            if k=="android.camera_shutter":
                fg=f.get("foreground")
                require(isinstance(fg,dict) and fg.get("package")==self.camera_package and bool(fg.get("activity")),"camera_frame_required",409)
            target.update({"frame":f["id"],"width":f["w"],"height":f["h"],"foreground":f.get("foreground")})
        if k in ("android.camera_screenshot","android.camera_shutter"):target["camera_package"]=self.camera_package
        if k.startswith("android."):target.update({"serial":self.serial,"transport":"authorized ADB; no arbitrary Android shell"})
        if k.startswith("windows."):target.update({"display":"primary desktop; foreground must remain unchanged"})
        return target
    def propose(self,s,body):
        exact(body,["kind","params"]);k=body["kind"];p=body["params"]
        require(text(k,48) and isinstance(p,dict),"invalid_request")
        with self.lock:
            self.expire();require(s.id in self.sessions,"unauthorized",401)
            if len(self.jobs)>=JOB_LIMIT:
                for x in list(self.jobs.values()):
                    if x.state in TERMINAL: self.jobs.pop(x.id);break
            require(len(self.jobs)<JOB_LIMIT and sum(j.state not in TERMINAL for j in self.jobs.values())<8,"queue_full",429)
            target=self.validate(s,k,p);jid=secrets.token_hex(6)
            payload={"id":jid,"session":s.id,"kind":k,"params":p,"target":target}
            j=Job(jid,s.id,k,p,target,sha(compact(payload).encode()),now())
            self.jobs[jid]=j
            print("\n[RiOS] PENDING "+j.id+" "+k+" from "+s.label+" — type pending to inspect.",flush=True)
            return j.public()
    def get(self,s,jid):
        self.expire()
        with self.lock:
            j=self.jobs.get(jid);require(j is not None and j.session==s.id,"not_found",404);return j
    def decide(self,jid,digest,approve):
        with self.lock:
            self.expire();j=self.jobs.get(jid);require(j and j.state=="pending","not_pending",409)
            require(secrets.compare_digest(j.digest,digest),"digest_mismatch",409)
            j.state="approved" if approve else "rejected"
            if not approve:j.end=now()
            return j.public()
    def dev_lease(self,sid,minutes):
        with self.lock:
            self.expire();s=self.sessions.get(sid);require(s is not None,"unknown_session",404)
            require(is_int(minutes,0,15),"invalid_lease")
            s.dev_until=min(s.expiry,now()+minutes*60) if minutes else 0
            if not minutes:
                for j in self.jobs.values():
                    if j.session==sid and j.kind in ("terminal.run","workspace.list","workspace.read","workspace.write") and j.state not in TERMINAL:self.stop(j.id,s)
            return max(0,int(s.dev_until-now()))
    def confirm_remote(self,s,jid,digest):
        with self.lock:
            j=self.get(s,jid)
            require(s.dev_until>now(),"developer_session_not_enabled",403)
            require(j.kind in ("terminal.run","workspace.list","workspace.read","workspace.write"),"local_device_approval_required",403)
            require(j.state=="pending","not_pending",409)
            require(secrets.compare_digest(j.digest,digest),"digest_mismatch",409)
            print("[RiOS] REMOTE OWNER CONFIRMED: "+compact({"id":j.id,"kind":j.kind,"target":j.target,"params":j.params}),flush=True)
            j.state="approved";j.remote_approved=True
            return j.public()
    def execute(self,s,jid,digest):
        with self.lock:
            j=self.get(s,jid);require(secrets.compare_digest(j.digest,digest),"digest_mismatch",409)
            if j.state in TERMINAL or j.state=="running":return j.public()
            require(j.state=="approved","operator_approval_required",403)
            require(not j.remote_approved or s.dev_until>now(),"developer_session_expired",403)
            require(sum(x.state=="running" for x in self.jobs.values())<3,"running_limit",429)
            j.state="running";j.started=now()
            threading.Thread(target=self.run_job,args=(j,),daemon=True).start()
            return j.public()
    def stop(self,jid,s=None):
        with self.lock:
            j=self.jobs.get(jid);require(j and (s is None or j.session==s.id),"not_found",404)
            if j.state in ("pending","approved"):j.state="cancelled";j.end=now()
            elif j.state=="running":j.cancel.set()
            return j.public()
    def revoke(self,sid):
        with self.lock:
            self.sessions.pop(sid,None)
            for k in list(self.screens):
                if k[0]==sid:self.screens.pop(k,None)
            for j in self.jobs.values():
                if j.session==sid:
                    if j.state not in TERMINAL:self.stop(j.id)
                    j.file=None;j.image=None
    def close(self):
        with self.lock:
            self.closed=True
            for s in list(self.sessions):self.revoke(s)
    def _capture(self,j,argv,timeout=15):
        # fixed argv from trusted configuration; use same bounded process engine.
        p=subprocess.Popen(argv,stdin=subprocess.DEVNULL,stdout=subprocess.PIPE,stderr=subprocess.PIPE,shell=False,
                           start_new_session=(os.name!="nt"),creationflags=subprocess.CREATE_NEW_PROCESS_GROUP if os.name=="nt" else 0)
        j.process=p
        out=bytearray();err=bytearray();overflow=threading.Event()
        def reader(f,b,limit):
            while True:
                block=f.read(8192)
                if not block:break
                if len(b)+len(block)>limit:overflow.set();break
                b.extend(block)
        a=threading.Thread(target=reader,args=(p.stdout,out,MAX_IMAGE),daemon=True);b=threading.Thread(target=reader,args=(p.stderr,err,MAX_OUTPUT),daemon=True);a.start();b.start()
        deadline=now()+timeout
        while p.poll() is None:
            if j.cancel.is_set() or overflow.is_set() or now()>deadline:
                self.terminate(p);break
            time.sleep(.04)
        p.wait(timeout=5);a.join(1);b.join(1)
        if not a.is_alive():p.stdout.close()
        if not b.is_alive():p.stderr.close()
        require(not j.cancel.is_set(),"cancelled",409);require(not overflow.is_set(),"output_limit");require(now()<=deadline,"timeout");require(p.returncode==0,"device_command_failed",502)
        return bytes(out)
    @staticmethod
    def terminate(p):
        if p.poll() is not None:return
        with contextlib.suppress(OSError,subprocess.SubprocessError):
            if os.name=="nt":
                subprocess.run(["taskkill","/PID",str(p.pid),"/T","/F"],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL,timeout=5,check=False)
            else:os.killpg(p.pid,signal.SIGTERM)
        try:p.wait(timeout=2)
        except subprocess.TimeoutExpired:
            with contextlib.suppress(OSError):
                if os.name!="nt":os.killpg(p.pid,signal.SIGKILL)
                else:p.kill()
    def _terminal(self,j):
        p=j.params;cwd=safe_rel(self.root,p["cwd"]);require(str(cwd)==j.target["cwd"],"cwd_changed",409)
        exe=pathlib.Path(j.target["executable"]);require(exe.is_file(),"executable_changed",409);stat=exe.stat();require(stat.st_size==j.target["executable_size"] and stat.st_mtime_ns==j.target["executable_mtime_ns"],"executable_changed",409)
        # Keep API keys, service tokens and arbitrary inherited environment out of subprocesses.
        allowed={"PATH","PATHEXT","SYSTEMROOT","WINDIR","COMSPEC","TEMP","TMP","TMPDIR","HOME","USERPROFILE","LANG","LC_ALL","TERM","NUMBER_OF_PROCESSORS","PROCESSOR_ARCHITECTURE","APPDATA","LOCALAPPDATA"}
        env={k:v for k,v in os.environ.items() if k.upper() in allowed}
        proc=subprocess.Popen([str(exe),*p["argv"][1:]],cwd=cwd,env=env,stdin=subprocess.DEVNULL,stdout=subprocess.PIPE,stderr=subprocess.PIPE,
                              shell=False,start_new_session=(os.name!="nt"),creationflags=subprocess.CREATE_NEW_PROCESS_GROUP if os.name=="nt" else 0)
        j.process=proc
        def reader(stream,dest):
            while True:
                b=stream.read1(4096)
                if not b:break
                with self.lock:
                    remaining=MAX_OUTPUT-len(dest);dest.extend(b[:remaining]);j.truncated|=len(b)>remaining;j.last_output_at=now()
        a=threading.Thread(target=reader,args=(proc.stdout,j.stdout),daemon=True);b=threading.Thread(target=reader,args=(proc.stderr,j.stderr),daemon=True);a.start();b.start()
        deadline=now()+p["timeout"];expired=False
        while proc.poll() is None:
            if j.remote_approved:
                with self.lock:
                    ss=self.sessions.get(j.session)
                    if not ss or ss.dev_until<=now():j.cancel.set()
            if j.cancel.is_set() or now()>deadline:
                expired=not j.cancel.is_set();self.terminate(proc);break
            time.sleep(.05)
        proc.wait(timeout=5);a.join(2);b.join(2)
        if not a.is_alive():proc.stdout.close()
        if not b.is_alive():proc.stderr.close()
        if expired:raise Error(408,"terminal_timeout")
        return {"exit_code":proc.returncode,"elapsed_ms":int((now()-j.started)*1000),"stdout_bytes":len(j.stdout),"stderr_bytes":len(j.stderr),"truncated":j.truncated}
    def adb_cmd(self,j,*args):
        require(self.adb and self.serial,"adb_disabled",403)
        return self._capture(j,[self.adb,"-s",self.serial,*args])
    def adb_ready(self,j):
        require(self.adb_cmd(j,"get-state").strip()==b"device","android_not_authorized",409)
    def _android_frame(self,j):
        self.adb_ready(j);raw=self.adb_cmd(j,"exec-out","screencap","-p")
        w,h=validate_png(raw);return raw,w,h
    def _android_foreground_activity(self,j):
        # The only additional fixed Android command used for the camera shutter.
        # Parse resumed-activity markers only; never return general app/activity lists.
        self.adb_ready(j);raw=self.adb_cmd(j,"shell","dumpsys","activity","activities")
        try:description=raw.decode("utf-8")
        except UnicodeDecodeError:raise Error(409,"android_foreground_unknown") from None
        observed=set()
        for line in description.splitlines():
            if re.search(r"\b(?:topResumedActivity|mTopResumedActivity|mResumedActivity)\s*[:=]",line):
                m=re.search(r"\bu\d+\s+([A-Za-z0-9_.]+)/([A-Za-z0-9_.$]+)",line)
                if m:
                    package,activity=m.groups()
                    if activity.startswith("."):activity=package+activity
                    observed.add((package,activity))
        require(len(observed)==1,"android_foreground_unknown",409)
        return observed.pop()
    def _camera_foreground(self,j,expected=None):
        package,activity=self._android_foreground_activity(j)
        require(self.camera_package and j.target.get("camera_package")==self.camera_package and package==self.camera_package and (expected is None or activity==expected),"camera_foreground_changed",409)
        return activity
    @staticmethod
    def _camera_anchor(raw,x,y):
        # A live viewfinder changes between screenshots. Require an exact stable
        # 40x40 local shutter-control pixel patch plus unchanged activity/size.
        # If the control is animated/translucent or moved, fail rather than guess.
        from PIL import Image
        with Image.open(io.BytesIO(raw)) as image:
            require(image.format=="PNG" and 20<=x<image.width-20 and 20<=y<image.height-20,"camera_anchor_bounds",409)
            return sha(image.crop((x-20,y-20,x+20,y+20)).convert("RGB").tobytes())
    @staticmethod
    def _foreground():
        import ctypes
        u=ctypes.windll.user32;u.GetForegroundWindow.restype=ctypes.c_void_p
        h=u.GetForegroundWindow();pid=ctypes.c_ulong();u.GetWindowThreadProcessId(ctypes.c_void_p(h),ctypes.byref(pid))
        require(h and pid.value,"foreground_unavailable",409)
        return [int(h),int(pid.value)]
    def _windows_frame(self):
        from PIL import ImageGrab
        before=self._foreground();im=ImageGrab.grab(all_screens=False);after=self._foreground()
        require(before==after,"foreground_changed",409)
        b=io.BytesIO();im.save(b,format="PNG");raw=b.getvalue();w,h=validate_png(raw)
        return raw,w,h,before
    def trim_artifacts(self,current):
        # Caller holds lock; at most 24 MiB of terminal attachment bytes across all live jobs.
        total=sum((len(x.image) if x.image else 0)+(len(x.file) if x.file else 0) for x in self.jobs.values())
        for old in sorted(self.jobs.values(),key=lambda x:x.created):
            if total <= 24*1024*1024:break
            if old is not current:
                total-=(len(old.image) if old.image else 0)+(len(old.file) if old.file else 0)
                old.image=None;old.file=None
    def store_frame(self,j,raw,w,h,foreground=None):
        require(not j.cancel.is_set(),"cancelled",409)
        with self.lock:
            require(j.session in self.sessions and not j.cancel.is_set(),"cancelled",409)
            j.image=raw
            self.trim_artifacts(j)
            self.screens[(j.session,j.kind.split(".")[0])]={"id":j.id,"at":now(),"w":w,"h":h,"foreground":foreground}
        return {"width":w,"height":h,"sha256":sha(raw),"bytes":len(raw)}
    def run_job(self,j):
        try:
            p=j.params;k=j.kind;require(not j.cancel.is_set(),"cancelled",409)
            if k=="workspace.list":
                q=safe_rel(self.root,p["path"]);entries=[]
                for f in sorted(q.iterdir(),key=lambda f:(not f.is_dir(),f.name.lower())):
                    if f.name.startswith(".") or is_link(f):continue
                    if f.is_dir() or f.is_file():entries.append({"name":f.name,"type":"directory" if f.is_dir() else "file","size":None if f.is_dir() else f.stat().st_size})
                    if len(entries)>=100:break
                r={"entries":entries}
            elif k=="workspace.read":
                q=safe_rel(self.root,p["path"]);s,b=regular_read(q);r={"text":s,"sha256":sha(b),"bytes":len(b)}
            elif k=="workspace.export":
                q=safe_rel(self.root,p["path"]);require(q.suffix.lower() in EXPORT_EXTS,"export_type_blocked")
                flags=os.O_RDONLY|getattr(os,"O_BINARY",0)|getattr(os,"O_NOFOLLOW",0)|getattr(os,"O_NONBLOCK",0)
                fd=os.open(q,flags)
                with os.fdopen(fd,"rb") as f:
                    def unchanged(st):return stat.S_ISREG(st.st_mode) and all(getattr(st,"st_"+x)==j.target[x] for x in ("mtime_ns","dev","ino")) and st.st_size==j.target["bytes"]
                    require(unchanged(os.fstat(f.fileno())),"file_changed",409);require(not j.cancel.is_set(),"cancelled",409)
                    raw=f.read(MAX_EXPORT+1);require(len(raw)==j.target["bytes"] and unchanged(os.fstat(f.fileno())),"file_changed",409)
                require(not j.cancel.is_set(),"cancelled",409)
                with self.lock:
                    require(not j.cancel.is_set() and j.session in self.sessions,"cancelled",409)
                    j.file=raw;self.trim_artifacts(j)
                r={"name":q.name,"bytes":len(raw),"sha256":sha(raw)}
            elif k=="workspace.write":
                q=safe_rel(self.root,p["path"],False);raw=p["text"].encode()
                if q.exists():
                    _,b=regular_read(q);require(p["expected_sha256"]==sha(b),"file_changed",409)
                else:require(p["expected_sha256"] is None,"file_changed",409)
                require(not j.cancel.is_set(),"cancelled",409)
                # Exclusive creation, or atomic same-dir replacement after hash check.
                if p["expected_sha256"] is None:
                    with q.open("xb") as f:f.write(raw)
                else:
                    temp=q.parent/(".rios-"+secrets.token_hex(8)+".tmp")
                    try:
                        with temp.open("xb") as f:f.write(raw)
                        _,b=regular_read(q);require(p["expected_sha256"]==sha(b),"file_changed",409);os.replace(temp,q)
                    finally:
                        with contextlib.suppress(FileNotFoundError):temp.unlink()
                r={"path":p["path"],"bytes":len(raw),"sha256":sha(raw)}
            elif k=="terminal.run":r=self._terminal(j)
            elif k=="android.status":self.adb_ready(j);r={"connected":True,"serial":self.serial}
            elif k=="android.screenshot":raw,w,h=self._android_frame(j);r=self.store_frame(j,raw,w,h)
            elif k=="android.camera_screenshot":
                activity=self._camera_foreground(j);raw,w,h=self._android_frame(j);self._camera_foreground(j,activity)
                r=self.store_frame(j,raw,w,h,{"package":self.camera_package,"activity":activity})
            elif k=="windows.screenshot":raw,w,h,fg=self._windows_frame();r=self.store_frame(j,raw,w,h,fg)
            elif k in ("android.tap","android.swipe","windows.click","android.camera_shutter"):
                # Never replay a coordinate blindly against a stale or changed frame.
                with self.lock:f=self.screens.get((j.session,k.split(".")[0]));require(f and f["id"]==p["screenshot_id"] and now()-f["at"]<=120,"fresh_screenshot_required",409)
                old=self.jobs.get(f["id"]);require(old and old.image,"fresh_screenshot_required",409)
                if k.startswith("android."):
                    if k=="android.camera_shutter":
                        fg=f.get("foreground")
                        require(isinstance(fg,dict) and fg.get("package")==self.camera_package and bool(fg.get("activity")),"camera_frame_required",409)
                        self._camera_foreground(j,fg["activity"])
                    raw,w,h=self._android_frame(j);require((w,h)==(f["w"],f["h"]),"screen_changed_refresh",409)
                    if k=="android.camera_shutter":
                        require(self._camera_anchor(raw,p["x"],p["y"])==self._camera_anchor(old.image,p["x"],p["y"]),"camera_control_changed",409)
                        self._camera_foreground(j,fg["activity"])
                    else:require(sha(raw)==sha(old.image),"screen_changed_refresh",409)
                    require(not j.cancel.is_set(),"cancelled",409)
                    if k in ("android.tap","android.camera_shutter"):self.adb_cmd(j,"shell","input","tap",str(p["x"]),str(p["y"]))
                    else:self.adb_cmd(j,"shell","input","swipe",str(p["x"]),str(p["y"]),str(p["x2"]),str(p["y2"]),str(p["duration_ms"]))
                else:
                    raw,w,h,fg=self._windows_frame();require((w,h)==(f["w"],f["h"]) and fg==f["foreground"] and sha(raw)==sha(old.image),"screen_changed_refresh",409)
                    import ctypes
                    u=ctypes.windll.user32;require(not j.cancel.is_set() and self._foreground()==fg,"foreground_changed",409)
                    require(u.SetCursorPos(p["x"],p["y"]),"cursor_failed",502);u.mouse_event(0x0002,0,0,0,0);u.mouse_event(0x0004,0,0,0,0)
                with self.lock:self.screens.pop((j.session,k.split(".")[0]),None)
                r={"dispatched":True,"note":"Input dispatched; verify a new screenshot. This is not proof of application success."}
                if k=="android.camera_shutter":r={"dispatched":True,"camera_package":self.camera_package,"note":"Shutter tap dispatched in owner-selected camera app. Photo capture/storage is not verified."}
            else:raise Error(400,"unknown_action")
            with self.lock:
                j.result=r;j.state="cancelled" if j.cancel.is_set() else "failed" if k=="terminal.run" and r["exit_code"]!=0 else "succeeded";j.end=now()
                if j.state=="failed":j.error="nonzero_exit_code"
        except Error as e:
            with self.lock:j.state="cancelled" if j.cancel.is_set() else "failed";j.error=e.code;j.end=now()
        except Exception as e:
            with self.lock:j.state="failed";j.error="execution_failed:"+type(e).__name__;j.end=now()
        finally:
            j.process=None
            print("[RiOS] "+j.id+" "+j.state,flush=True)

WEB=pathlib.Path(__file__).resolve().parent/"web"
class HTTP(http.server.BaseHTTPRequestHandler):
    server_version="RiOSConnect/0.1.0";sys_version=""
    def setup(self):
        self.request.settimeout(12);super().setup()
    def log_message(self,*a):pass
    def send(self,status,obj,content="application/json; charset=utf-8"):
        raw=obj if isinstance(obj,bytes) else compact(obj).encode("utf-8")
        self.send_response(status);self.send_header("Content-Type",content);self.send_header("Content-Length",str(len(raw)))
        self.send_header("Cache-Control","no-store");self.send_header("X-Content-Type-Options","nosniff");self.send_header("Referrer-Policy","no-referrer")
        self.send_header("X-Frame-Options","DENY");self.send_header("Content-Security-Policy","default-src 'self'; img-src 'self' blob: data:; script-src 'self'; style-src 'self'; connect-src 'self'; form-action 'self'; base-uri 'none'; frame-ancestors 'none'")
        self.end_headers();self.wfile.write(raw)
    def body(self):
        require(self.headers.get("Content-Type","").split(";")[0]=="application/json","json_required",415)
        require(not self.headers.get("Transfer-Encoding"),"chunked_not_supported")
        try:n=int(self.headers.get("Content-Length","-1"))
        except ValueError:raise Error(400,"invalid_length")
        require(0<n<=MAX_JSON,"body_limit",413);return parse_json(self.rfile.read(n))
    def handle_request(self,method):
        b=self.server.bridge
        try:
            require(self.headers.get("Host","").lower() in self.server.hosts,"invalid_host",403)
            origin=self.headers.get("Origin")
            require(not origin or origin==self.server.origin or origin in self.server.local_origins,"cross_origin_blocked",403)
            url=urllib.parse.urlsplit(self.path);require(not url.query and not url.fragment,"query_not_allowed");path=url.path
            if method=="GET" and path in ("/","/connect","/connect.js","/connect.css","/seed.png"):
                f=WEB/({" /":"index.html","/":"index.html","/connect":"index.html","/connect.js":"connect.js","/connect.css":"connect.css","/seed.png":"seed.png"}[path])
                mime={".html":"text/html; charset=utf-8",".css":"text/css; charset=utf-8",".js":"text/javascript; charset=utf-8",".png":"image/png"}[f.suffix]
                self.send(200,f.read_bytes(),mime);return
            if method=="GET" and path=="/v1/health":self.send(200,{"ok":True,"service":"RiOS Connect","protocol":1});return
            if method=="POST" and path=="/v1/pair":self.send(200,{"ok":True,**b.pair(self.body())});return
            s=b.auth(self.headers.get("Authorization",""))
            if path=="/v1/status" and method=="GET":
                self.send(200,{"ok":True,"session":s.id,"workspace":b.root.name,"host":socket.gethostname(),"expires_in":max(0,int(s.expiry-now())),"developer_seconds":max(0,int(s.dev_until-now())),"capabilities":b.caps(),"camera_package":b.camera_package,"job_summary":True});return
            if path=="/v1/jobs":
                if method=="GET":
                    with b.lock:self.send(200,{"ok":True,"jobs":[j.public() for j in b.jobs.values() if j.session==s.id]});return
                if method=="POST":self.send(201,{"ok":True,"job":b.propose(s,self.body())});return
            m=re.fullmatch(r"/v1/jobs/([a-f0-9]{12})(?:/(execute|confirm|stop|image|file|status))?",path)
            if m:
                jid,op=m.groups();j=b.get(s,jid)
                if method=="GET" and op in (None,"status"):
                    with b.lock:pub=j.public(include_output=op!="status")
                    self.send(200,{"ok":True,"job":pub});return
                if method=="GET" and op in ("image","file"):
                    with b.lock:
                        require(s.id in b.sessions,"unauthorized",401)
                        raw=j.image if op=="image" else j.file
                        require(j.state=="succeeded" and raw,"no_artifact",404)
                    self.send(200,raw,"image/png" if op=="image" else "application/octet-stream");return
                if method=="POST" and op=="confirm":
                    data=self.body();exact(data,["digest"]);require(text(data["digest"],64),"invalid_digest")
                    self.send(200,{"ok":True,"job":b.confirm_remote(s,jid,data["digest"])});return
                if method=="POST" and op=="execute":
                    data=self.body();exact(data,["digest"]);require(text(data["digest"],64),"invalid_digest")
                    self.send(200,{"ok":True,"job":b.execute(s,jid,data["digest"])});return
                if method=="POST" and op=="stop":exact(self.body(),[]);self.send(200,{"ok":True,"job":b.stop(jid,s)});return
            if method=="POST" and path=="/v1/disconnect":exact(self.body(),[]);b.revoke(s.id);self.send(200,{"ok":True});return
            raise Error(404,"not_found")
        except Error as e:self.send(e.status,{"ok":False,"error":e.code})
        except (ConnectionResetError,BrokenPipeError):pass
        except Exception as e:
            with contextlib.suppress(Exception):self.send(500,{"ok":False,"error":"internal_error"})
    def do_GET(self):self.handle_request("GET")
    def do_POST(self):self.handle_request("POST")
    def do_OPTIONS(self):self.send(403,{"ok":False,"error":"cross_origin_blocked"})

def server(bridge,bind="127.0.0.1",port=8767,cert=None,key=None):
    addr=ipaddress.ip_address(bind);private=addr.version==4 and (addr.is_loopback or any(addr in ipaddress.ip_network(n) for n in ("10.0.0.0/8","172.16.0.0/12","192.168.0.0/16")))
    require(private and not addr.is_unspecified,"private_ipv4_required")
    require(addr.is_loopback or (cert and key),"lan_requires_tls")
    require(bool(cert)==bool(key),"incomplete_tls")
    s=http.server.ThreadingHTTPServer((bind,port),HTTP);s.daemon_threads=True;s.bridge=bridge
    port=s.server_port;scheme="https" if cert else "http";s.hosts={f"{bind}:{port}"};s.origin=f"{scheme}://{bind}:{port}";s.local_origins=set()
    if addr.is_loopback:
        s.hosts.add(f"localhost:{port}");s.local_origins.add(f"{scheme}://localhost:{port}")
    if cert:
        ctx=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER);ctx.minimum_version=ssl.TLSVersion.TLSv1_2;ctx.load_cert_chain(cert,key);s.socket=ctx.wrap_socket(s.socket,server_side=True)
    return s

def operator(bridge,s):
    print("\nRiOS Connect 1.0 — foreground owner console")
    print("Workspace:",bridge.root,"\nURL:",s.origin,"\nEnabled:",", ".join(bridge.caps()))
    print("Commands: pair | pending | approve ID DIGEST | reject ID DIGEST | stop ID | sessions | dev SESSION MINUTES | lock SESSION | revoke SESSION | exit")
    print("Do not approve commands you have not reviewed. Use a normal non-admin account.")
    while True:
        try:cmd=input("rios> ").strip().split()
        except (EOFError,KeyboardInterrupt):break
        if not cmd:continue
        try:
            bridge.expire()
            if cmd==["pair"]:print("One-time code (90 seconds):",bridge.pair_code())
            elif cmd==["pending"]:
                with bridge.lock:
                    for j in bridge.jobs.values():
                        if j.state in ("pending","approved","running"):
                            print(compact({"id":j.id,"state":j.state,"kind":j.kind,"params":j.params,"target":j.target,"digest":j.digest}))
            elif len(cmd)==3 and cmd[0] in ("approve","reject"):print(bridge.decide(cmd[1],cmd[2],cmd[0]=="approve")["state"])
            elif len(cmd)==2 and cmd[0]=="stop":print(bridge.stop(cmd[1])["state"])
            elif cmd==["sessions"]:
                with bridge.lock:
                    for ss in bridge.sessions.values():print(ss.id,ss.label,"expires in",max(0,int(ss.expiry-now())),"seconds")
            elif len(cmd)==3 and cmd[0]=="dev":
                # Explicit host-owner action, not available through HTTP.
                minutes=int(cmd[2])
                print("WARNING: Paired holder can run approved native commands as your OS user during the lease. CWD is not a security sandbox.")
                if input("Type ENABLE-DEVELOPMENT to grant this session: ").strip()=="ENABLE-DEVELOPMENT":
                    print("Development lease:",bridge.dev_lease(cmd[1],minutes),"seconds")
                else:print("Not enabled.")
            elif len(cmd)==2 and cmd[0]=="lock":
                bridge.dev_lease(cmd[1],0);print("Development locked; running development tasks requested to stop.")
            elif len(cmd)==2 and cmd[0]=="revoke":bridge.revoke(cmd[1]);print("Revoked.")
            elif cmd==["exit"]:break
            else:print("Unknown command.")
        except Error as e:print("Rejected:",e.code)
        except ValueError:print("Invalid duration.")
    bridge.close();s.shutdown()
def main():
    p=argparse.ArgumentParser();p.add_argument("--workspace",required=True);p.add_argument("--bind",default="127.0.0.1");p.add_argument("--port",type=int,default=8767);p.add_argument("--cert");p.add_argument("--key");p.add_argument("--desktop",action="store_true");p.add_argument("--adb");p.add_argument("--serial");p.add_argument("--camera-package",help="Explicit owner-selected Android camera package; no automatic discovery/launch")
    a=p.parse_args();require(bool(a.adb)==bool(a.serial),"adb_requires_serial")
    if a.desktop:require(os.name=="nt","windows_desktop_only")
    if a.desktop or a.camera_package:
        try:import PIL
        except ImportError:raise Error(400,"capture_requires_pillow")
    if os.name=="nt":
        # Consistent physical coordinates for capture and input; no elevation.
        import ctypes
        with contextlib.suppress(Exception):ctypes.windll.shcore.SetProcessDpiAwareness(2)
        require(not ctypes.windll.shell32.IsUserAnAdmin(),"do_not_run_as_admin",403)
    elif hasattr(os,"geteuid"):require(os.geteuid()!=0,"do_not_run_as_root",403)
    b=Bridge(a.workspace,a.desktop,a.adb,a.serial,camera_package=a.camera_package);s=server(b,a.bind,a.port,a.cert,a.key)
    thread=threading.Thread(target=s.serve_forever,daemon=True);thread.start()
    def expiry_watchdog():
        while not b.closed:
            b.expire();time.sleep(.5)
    threading.Thread(target=expiry_watchdog,daemon=True).start()
    try:operator(b,s)
    finally:s.server_close()
if __name__=="__main__":
    try:main()
    except Error as e:print("RiOS Connect:",e.code,file=sys.stderr);sys.exit(2)

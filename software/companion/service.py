#!/usr/bin/env python3
"""RiOS local companion HTTP v1; all actions require exact local operator approval."""
from __future__ import annotations
import argparse, hashlib, hmac, json, os, re, secrets, stat, sys, threading, time
from dataclasses import dataclass, field
from http.server import ThreadingHTTPServer, BaseHTTPRequestHandler
from pathlib import Path
from urllib.request import Request,ProxyHandler,HTTPRedirectHandler,build_opener
from urllib.error import HTTPError
from adapters import Adapters, ActionError, Cancelled, LocalFiles, FrameCapture, AdbStatus, AdbAppTap, WindowsWindow

TOKEN_TTL=300
PAIR_TTL=90
ACTION_TTL=60
MAX_BODY=32768
FINAL={"succeeded","failed","rejected","cancelled","expired"}
ID_RE=re.compile(r"^[a-f0-9]{32}$")
TOKEN_RE=re.compile(r"^[A-Za-z0-9_-]{43}$")

class ApiError(Exception):
    def __init__(self,code,msg):self.code=code;super().__init__(msg)
def token():return secrets.token_urlsafe(32)
def ident():return secrets.token_hex(16)
def sha(s):return hashlib.sha256(s.encode()).hexdigest()
def canonical(v):return json.dumps(v,sort_keys=True,separators=(",",":"),ensure_ascii=False,allow_nan=False)
def fields(v,keys):
    if type(v) is not dict or set(v)!=set(keys):raise ApiError(400,"Invalid fields")
def reject_duplicates(pairs):
    out={}
    for k,v in pairs:
        if k in out:raise ValueError("Duplicate JSON key")
        out[k]=v
    return out
def no_nan(v):raise ValueError("Nonfinite JSON number")

@dataclass
class Session:
    id:str; label:str; expires:float; revoked:bool=False
@dataclass
class Proposal:
    id:str;owner:str;action:dict;digest:str;target:str;expires:float
    state:str="proposed"; result:dict|None=None; error:str|None=None
    cancellation:threading.Event=field(default_factory=threading.Event)
    def public(self,now):
        return {"id":self.id,"session":self.owner,"action":json.loads(canonical(self.action)),"target":self.target,
                "digest":self.digest,"status":self.state,"expires_in":max(0,int(self.expires-now)),
                "stop_requested":self.cancellation.is_set(),"result":self.result,"error":self.error}

class Companion:
    def __init__(self,adapters,admin,now=time.monotonic):
        self.adapters=adapters;self.admin_hash=sha(admin);self.now=now;self.lock=threading.RLock()
        self.sessions={};self.proposals={};self.pair_hash=None;self.pair_until=0;self.pair_tries=0
    def prune(self):
        n=self.now()
        for s in self.sessions.values():
            if n>=s.expires or s.revoked:
                for p in self.proposals.values():
                    if p.owner==s.id:
                        if p.state=="running":p.cancellation.set()
                        elif p.state in ("proposed","approved"):p.state="expired"
        for p in self.proposals.values():
            if n>=p.expires and p.state in ("proposed","approved"):p.state="expired"
    def admin(self,secret):
        if not secret or not hmac.compare_digest(sha(secret),self.admin_hash):raise ApiError(401,"Operator authentication required")
    def session(self,secret):
        with self.lock:
            self.prune();s=self.sessions.get(sha(secret)) if secret else None
            if not s or s.revoked or self.now()>=s.expires:raise ApiError(401,"Pairing session missing, revoked, or expired")
            return s
    def code(self):
        with self.lock:
            code=secrets.token_hex(6).upper();self.pair_hash=sha(code);self.pair_until=self.now()+PAIR_TTL;self.pair_tries=5
            return {"pairing_code":code,"expires_in":PAIR_TTL,"attempt_limit":5}
    def pair(self,code,label):
        if type(code) is not str or len(code)!=12 or type(label) is not str or not 1<=len(label)<=60 or any(ord(c)<32 for c in label):
            raise ApiError(400,"Invalid pairing request")
        with self.lock:
            self.prune()
            if not self.pair_hash or self.now()>=self.pair_until or self.pair_tries<=0:raise ApiError(403,"Pair code unavailable")
            self.pair_tries-=1
            if not hmac.compare_digest(sha(code),self.pair_hash):raise ApiError(403,"Pair code invalid")
            # Single-use challenge. No long-lived refresh token or pairing database.
            self.pair_hash=None
            if sum(not s.revoked and self.now()<s.expires for s in self.sessions.values())>=8 or len(self.sessions)>=256:
                raise ApiError(429,"Session capacity reached; operator restart required")
            t=token();s=Session(ident(),label,self.now()+TOKEN_TTL);self.sessions[sha(t)]=s
            return {"session":s.id,"token":t,"expires_in":TOKEN_TTL}
    def _find(self,pid,s=None):
        if not ID_RE.fullmatch(pid):raise ApiError(404,"Proposal not found")
        p=self.proposals.get(pid)
        if not p or (s and p.owner!=s.id):raise ApiError(404,"Proposal not found")
        return p
    def _exact(self,p,digest):
        if type(digest) is not str or not hmac.compare_digest(p.digest,digest):raise ApiError(409,"Proposal digest mismatch")
    def propose(self,s,kind,params):
        if type(kind) is not str:raise ApiError(400,"Invalid action")
        try: normalized=self.adapters.validate(kind,params); target=self.adapters.target(kind)
        except ActionError as e:raise ApiError(400,str(e))
        with self.lock:
            self.prune()
            if s.revoked or self.now()>=s.expires:raise ApiError(401,"Session expired")
            if len(self.proposals)>=512 or sum(p.owner==s.id and p.state not in FINAL for p in self.proposals.values())>=12:
                raise ApiError(429,"Proposal capacity reached")
            pid=ident(); act={"kind":kind,"params":normalized}; payload={"id":pid,"session":s.id,"action":act,"target":target}
            p=Proposal(pid,s.id,act,sha(canonical(payload)),target,min(s.expires,self.now()+ACTION_TTL));self.proposals[pid]=p
            return p.public(self.now())
    def list(self,s=None):
        with self.lock:
            self.prune()
            return [p.public(self.now()) for p in self.proposals.values() if s is None or p.owner==s.id]
    def status(self,pid,s=None):
        with self.lock:self.prune();return self._find(pid,s).public(self.now())
    def approve(self,pid,digest,approved):
        with self.lock:
            self.prune();p=self._find(pid);self._exact(p,digest)
            if p.state!="proposed":raise ApiError(409,"Proposal is not pending")
            p.state="approved" if approved else "rejected";return p.public(self.now())
    def stop(self,pid,s=None):
        with self.lock:
            self.prune();p=self._find(pid,s)
            if p.state in ("proposed","approved"):p.cancellation.set();p.state="cancelled"
            elif p.state=="running":p.cancellation.set()
            return p.public(self.now())
    def revoke(self,sid):
        with self.lock:
            for s in self.sessions.values():
                if s.id==sid:
                    s.revoked=True;self.prune();return {"revoked":sid}
            raise ApiError(404,"Session not found")
    def execute(self,s,pid,digest):
        with self.lock:
            self.prune();p=self._find(pid,s);self._exact(p,digest)
            if s.revoked or self.now()>=s.expires:raise ApiError(401,"Session expired")
            if p.state=="running" or p.state in FINAL:return p.public(self.now())
            if p.state!="approved":raise ApiError(409,"Explicit local approval required")
            p.state="running"
        # State was atomically consumed before invoking the one adapter. Concurrent retry never repeats it.
        try:
            result=self.adapters.execute(p.action["kind"],p.action["params"],p.id,p.cancellation)
            state="succeeded";error=None
        except Cancelled as e:state="cancelled";result=None;error=str(e)
        except ActionError as e:state="failed";result=None;error=str(e)
        except Exception:state="failed";result=None;error="Adapter error; inspect local service"
        with self.lock:
            p.result=result;p.error=error;p.state=state
            return p.public(self.now())
    def artifact(self,s,pid):
        with self.lock:
            self.prune();p=self._find(pid,s)
            if p.state!="succeeded" or p.action["kind"]!="pc.capture_rios_frame" or not p.result or "artifact" not in p.result:
                raise ApiError(404,"Artifact not available")
            expected=p.result["artifact"]
        try:return self.adapters.frames.artifact(pid,expected)
        except ActionError as e:raise ApiError(409,str(e))

class Server(ThreadingHTTPServer):
    daemon_threads=True
    allow_reuse_address=False
    def __init__(self,host_port,companion):self.companion=companion;super().__init__(host_port,Handler)
class Handler(BaseHTTPRequestHandler):
    server_version="RiOS-Companion/0.1.0"
    sys_version=""
    def log_message(self,*args):pass
    def setup(self):
        super().setup();self.connection.settimeout(12)
    def _token(self):
        h=self.headers.get("Authorization","")
        if not h.startswith("Bearer ") or not TOKEN_RE.fullmatch(h[7:]):return None
        return h[7:]
    def _json(self):
        if self.headers.get("Transfer-Encoding"):raise ApiError(400,"Chunked requests not supported")
        if self.headers.get("Content-Type","").split(";",1)[0].strip().lower()!="application/json":raise ApiError(415,"JSON required")
        try:n=int(self.headers.get("Content-Length",""))
        except ValueError:raise ApiError(400,"Content-Length required")
        if not 0<n<=MAX_BODY:raise ApiError(413,"Invalid body length")
        try:v=json.loads(self.rfile.read(n).decode("utf-8"),object_pairs_hook=reject_duplicates,parse_constant=no_nan)
        except (UnicodeError,ValueError):raise ApiError(400,"Invalid JSON")
        if type(v) is not dict:raise ApiError(400,"JSON object required")
        return v
    def _send(self,code,body):
        if isinstance(body,bytes):b=body;ctype="image/png"
        else:b=canonical(body).encode();ctype="application/json; charset=utf-8"
        self.send_response(code);self.send_header("Content-Type",ctype);self.send_header("Content-Length",str(len(b)))
        self.send_header("Cache-Control","no-store");self.send_header("X-Content-Type-Options","nosniff");self.send_header("Connection","close")
        self.end_headers();self.wfile.write(b);self.close_connection=True
    def _route(self,method):
        a=self.server.companion; path=self.path
        # No query parameters, redirects, CORS, web cookies, or browser-origin control.
        if "?" in path or "#" in path or self.headers.get("Origin"):raise ApiError(400,"Unsupported request")
        if method=="GET" and path=="/health":return {"ok":True,"protocol":1}
        if method=="POST" and path=="/v1/pair":
            b=self._json();fields(b,["code","label"]);return a.pair(b["code"],b["label"])
        if path.startswith("/v1/operator/"):
            a.admin(self._token()); op=path.removeprefix("/v1/operator/")
            if method=="POST" and op=="pair-code":fields(self._json(),[]);return a.code()
            if method=="GET" and op=="proposals":return {"proposals":a.list()}
            if method=="POST" and op=="revoke":
                b=self._json();fields(b,["session"]);return a.revoke(b["session"])
            m=re.fullmatch(r"proposals/([a-f0-9]{32})/(approve|reject|stop)",op)
            if method=="POST" and m:
                p,k=m.groups();b=self._json()
                if k=="stop":fields(b,[]);return a.stop(p)
                fields(b,["digest"]);return a.approve(p,b["digest"],k=="approve")
            raise ApiError(404,"Endpoint not found")
        s=a.session(self._token())
        if method=="GET" and path=="/v1/capabilities":return {"capabilities":a.adapters.capabilities(),"approval_required":True}
        if path=="/v1/proposals":
            if method=="GET": return {"proposals":a.list(s)}
            if method=="POST":
                b=self._json();fields(b,["kind","params"]);return a.propose(s,b["kind"],b["params"])
        m=re.fullmatch(r"/v1/proposals/([a-f0-9]{32})(?:/(execute|stop|artifact))?",path)
        if m:
            p,k=m.groups()
            if method=="GET" and k is None:return a.status(p,s)
            if method=="GET" and k=="artifact":return a.artifact(s,p)
            if method=="POST" and k=="execute":
                b=self._json();fields(b,["digest"]);return a.execute(s,p,b["digest"])
            if method=="POST" and k=="stop":fields(self._json(),[]);return a.stop(p,s)
        raise ApiError(404,"Endpoint not found")
    def _do(self,method):
        try:self._send(200,self._route(method))
        except ApiError as e:self._send(e.code,{"error":str(e)})
        except (BrokenPipeError,ConnectionResetError,TimeoutError):pass
        except Exception:self._send(500,{"error":"Request failed"})
    def do_GET(self):self._do("GET")
    def do_POST(self):self._do("POST")

def make_admin_file(path,secret):
    p=Path(path).absolute()
    if p.parent.resolve()!=p.parent:raise ActionError("Use a non-symlink operator token location")
    flags=os.O_WRONLY|os.O_CREAT|os.O_EXCL|getattr(os,"O_NOFOLLOW",0)
    with os.fdopen(os.open(p,flags,0o600),"w") as f:f.write(secret+"\n")
    return p
def load_admin(path):
    p=Path(path)
    st=p.lstat()
    if not stat.S_ISREG(st.st_mode) or p.is_symlink() or (os.name=="posix" and st.st_mode&0o077):
        raise ActionError("Unsafe operator token file")
    s=p.read_text().strip()
    if not TOKEN_RE.fullmatch(s):raise ActionError("Invalid operator token file")
    return s
class NoRedirect(HTTPRedirectHandler):
    def redirect_request(self,req,fp,code,msg,headers,newurl):return None
def request(port,secret,path,body=None):
    url=f"http://127.0.0.1:{port}{path}"
    headers={"Authorization":"Bearer "+secret} if secret else {}
    data=None if body is None else canonical(body).encode()
    if data is not None:headers["Content-Type"]="application/json"
    req=Request(url,data=data,headers=headers)
    opener=build_opener(ProxyHandler({}),NoRedirect())
    try:
        with opener.open(req,timeout=15) as r:return json.loads(r.read())
    except HTTPError as e:
        try:err=json.loads(e.read()).get("error","request failed")
        except (ValueError,UnicodeError,AttributeError):err="request failed"
        raise ActionError(f"HTTP {e.code}: {err}")
def serve(args):
    files=LocalFiles(args.allow_dir) if args.allow_dir else None
    frames=FrameCapture(args.frame_exe,args.artifact_dir) if args.frame_exe and args.artifact_dir else None
    if bool(args.frame_exe)!=bool(args.artifact_dir):raise ActionError("Frame executable and separate artifact directory both required")
    app_args=(args.adb_app_package,args.adb_display_width,args.adb_display_height)
    if any(x is not None for x in app_args):
        if not args.adb_exe or not args.adb_serial or any(x is None for x in app_args):
            raise ActionError("Android tap requires explicit USB serial, package and both display dimensions")
        adb=AdbAppTap(args.adb_exe,args.adb_serial,*app_args)
    else:
        adb=AdbStatus(args.adb_exe,args.adb_serial) if args.adb_exe and args.adb_serial else None
    if bool(args.adb_exe)!=bool(args.adb_serial):raise ActionError("ADB executable and explicit authorized serial both required")
    window=WindowsWindow(args.windows_hwnd,args.windows_pid,args.windows_title) if args.windows_hwnd and args.windows_pid and args.windows_title else None
    if any((args.windows_hwnd,args.windows_pid,args.windows_title)) and not window:raise ActionError("All window identity fields required")
    admin_path=Path(args.admin_file).absolute()
    for allowed in (files.root if files else None,frames.root if frames else None):
        if allowed and (admin_path.is_relative_to(allowed) or allowed.is_relative_to(admin_path)):raise ActionError("Operator token file must be outside adapter directories")
    if files and frames and (files.root.is_relative_to(frames.root) or frames.root.is_relative_to(files.root)):
        raise ActionError("File and generated artifact directories must be separate")
    a=Adapters(files,frames,adb,window);secret=token()
    server=Server(("127.0.0.1",args.port),Companion(a,secret))
    try:
        make_admin_file(admin_path,secret)
        print(canonical({"listening":"127.0.0.1","port":server.server_port,"status":"ready","capabilities":list(a.capabilities())}),flush=True)
        server.serve_forever()
    except KeyboardInterrupt:pass
    finally:
        server.server_close()
        if files:files.close()
        # Do not remove operator-selected files; remove only our exclusive token if it still belongs to us.
        try:
            if load_admin(admin_path)==secret:admin_path.unlink()
        except (OSError,ActionError):pass
def main():
    parser=argparse.ArgumentParser(description="RiOS loopback companion")
    sub=parser.add_subparsers(dest="cmd",required=True)
    s=sub.add_parser("serve");s.add_argument("--port",type=int,default=8766);s.add_argument("--admin-file",required=True)
    s.add_argument("--allow-dir");s.add_argument("--frame-exe");s.add_argument("--artifact-dir")
    s.add_argument("--adb-exe");s.add_argument("--adb-serial");s.add_argument("--adb-app-package");s.add_argument("--adb-display-width",type=int);s.add_argument("--adb-display-height",type=int)
    s.add_argument("--windows-hwnd",type=lambda x:int(x,0));s.add_argument("--windows-pid",type=int);s.add_argument("--windows-title")
    for cmd in ("pair-code","pending","approve","reject","stop","revoke"):
        p=sub.add_parser(cmd);p.add_argument("--port",type=int,default=8766);p.add_argument("--admin-file",required=True)
        if cmd in ("approve","reject","stop"):p.add_argument("id")
        if cmd in ("approve","reject"):p.add_argument("digest")
        if cmd=="revoke":p.add_argument("session")
    args=parser.parse_args()
    try:
        if args.cmd=="serve":serve(args);return
        secret=load_admin(args.admin_file); base="/v1/operator/"
        if args.cmd=="pair-code":r=request(args.port,secret,base+"pair-code",{})
        elif args.cmd=="pending":r=request(args.port,secret,base+"proposals")
        elif args.cmd=="revoke":r=request(args.port,secret,base+"revoke",{"session":args.session})
        else:r=request(args.port,secret,base+"proposals/"+args.id+"/"+args.cmd,{} if args.cmd=="stop" else {"digest":args.digest})
        print(json.dumps(r,ensure_ascii=False,indent=2))
    except (ActionError,OSError,ValueError) as e:print(str(e),file=sys.stderr);sys.exit(1)
if __name__=="__main__":main()

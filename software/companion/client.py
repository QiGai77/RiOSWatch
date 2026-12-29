"""A bounded, explicit gateway-to-companion bridge; it has no operator credential or approval method."""
from __future__ import annotations
from dataclasses import dataclass
import hashlib,hmac,json,os,re
from urllib.request import Request,build_opener,ProxyHandler,HTTPRedirectHandler
from urllib.error import HTTPError,URLError
from http.client import HTTPException

class CompanionClientError(Exception):pass
class NoRedirect(HTTPRedirectHandler):
    def redirect_request(self,*args,**kwargs):return None
ID=re.compile(r"^[a-f0-9]{32}$")
DIGEST=re.compile(r"^[a-f0-9]{64}$")
TOKEN=re.compile(r"^[A-Za-z0-9_-]{43}$")
STATES={"proposed","approved","running","succeeded","failed","rejected","cancelled","expired"}
TERMINAL={"succeeded","failed","rejected","cancelled","expired"}
MAX_JSON=256*1024
MAX_ART=3*1024*1024
def canon(o):return json.dumps(o,ensure_ascii=False,sort_keys=True,separators=(",",":"),allow_nan=False)
@dataclass(frozen=True)
class ProposalRef:
    id:str
    digest:str
    session:str

class CompanionClient:
    def __init__(self,port,token,session=None):
        if type(port) is not int or not 1<=port<=65535 or type(token) is not str or not TOKEN.fullmatch(token):
            raise CompanionClientError("Explicit paired companion port/token required")
        if session is not None and (type(session) is not str or not ID.fullmatch(session)):raise CompanionClientError("Invalid companion session")
        self._port=port;self._token=token;self._session=session
        self._opener=build_opener(ProxyHandler({}),NoRedirect())
    @classmethod
    def from_env(cls):
        """Disabled unless explicitly configured; no gateway/AI key or implicit secret fallback."""
        if os.environ.get("RIO_COMPANION_ENABLED")!="1":return None
        try:p=int(os.environ["RIO_COMPANION_PORT"]);t=os.environ["RIO_COMPANION_TOKEN"];s=os.environ["RIO_COMPANION_SESSION"]
        except (KeyError,ValueError) as e:raise CompanionClientError("Enabled companion needs port, paired token and session") from e
        return cls(p,t,s)
    @classmethod
    def pair(cls,port,code,label):
        if type(port) is not int or not 1<=port<=65535:raise CompanionClientError("Invalid loopback port")
        if type(code) is not str or not re.fullmatch(r"[A-F0-9]{12}",code) or type(label) is not str or not 1<=len(label)<=60:
            raise CompanionClientError("Explicit pair code and label required")
        opener=build_opener(ProxyHandler({}),NoRedirect())
        r=cls._transport(opener,port,None,"/v1/pair",{"code":code,"label":label})
        if type(r) is not dict or not isinstance(r.get("token"),str) or not isinstance(r.get("session"),str):raise CompanionClientError("Invalid pair response")
        return cls(port,r["token"],r["session"])
    @staticmethod
    def _transport(opener,port,secret,path,body=None,binary=False):
        headers={}
        if secret:headers["Authorization"]="Bearer "+secret
        payload=None
        if body is not None:
            try:payload=canon(body).encode("utf-8")
            except (ValueError,TypeError):raise CompanionClientError("Invalid request JSON")
            if len(payload)>32768:raise CompanionClientError("Companion request too large")
            headers["Content-Type"]="application/json"
        req=Request(f"http://127.0.0.1:{port}{path}",data=payload,headers=headers)
        try:
            with opener.open(req,timeout=15) as r:
                limit=MAX_ART if binary else MAX_JSON
                content_type=r.headers.get_content_type()
                if content_type!=("image/png" if binary else "application/json"):raise CompanionClientError("Unexpected content type")
                data=r.read(limit+1)
                if len(data)>limit:raise CompanionClientError("Companion response too large")
                if isinstance(getattr(r,"length",None),int) and r.length>0:raise CompanionClientError("Truncated peer response")
                if binary:return data
                v=json.loads(data.decode("utf-8"))
                if type(v) is not dict:raise CompanionClientError("Invalid companion response")
                return v
        except HTTPError as e:
            e.close()
            # Do not echo unverified peer data or credentials; no automatic retry.
            raise CompanionClientError(f"Companion HTTP {e.code}") from e
        except (HTTPException,URLError,TimeoutError,OSError,UnicodeError,ValueError) as e:raise CompanionClientError("Companion unavailable or response invalid") from e
    def _call(self,path,body=None,binary=False):return self._transport(self._opener,self._port,self._token,path,body,binary)
    def _verify(self,p,ref=None):
        try:
            if type(p) is not dict or not ID.fullmatch(p["id"]) or not ID.fullmatch(p["session"]) or not DIGEST.fullmatch(p["digest"]) or p["status"] not in STATES:
                raise ValueError
            if self._session is None:self._session=p["session"]
            if p["session"]!=self._session:raise ValueError
            payload={k:p[k] for k in ("id","session","action","target")}
            actual=hashlib.sha256(canon(payload).encode()).hexdigest()
            if not hmac.compare_digest(actual,p["digest"]):raise ValueError
            if ref and (p["id"],p["digest"],p["session"])!=(ref.id,ref.digest,ref.session):raise ValueError
        except (KeyError,TypeError,ValueError):raise CompanionClientError("Companion proposal identity/digest mismatch")
        return p
    def capabilities(self):return self._call("/v1/capabilities")
    def propose(self,kind,params):
        p=self._verify(self._call("/v1/proposals",{"kind":kind,"params":params}))
        if p["action"]!={"kind":kind,"params":params}:raise CompanionClientError("Companion changed proposed action")
        return ProposalRef(p["id"],p["digest"],p["session"]),p
    def status(self,ref):
        self._check_ref(ref);return self._verify(self._call("/v1/proposals/"+ref.id),ref)
    def _check_ref(self,ref):
        if not isinstance(ref,ProposalRef) or not ID.fullmatch(ref.id) or not DIGEST.fullmatch(ref.digest) or ref.session!=self._session:
            raise CompanionClientError("Exact paired proposal reference required")
    def execute(self,ref):
        p=self.status(ref)
        if p["status"]=="running" or p["status"] in TERMINAL:return p
        if p["status"]!="approved":raise CompanionClientError("Local operator approval is required; watch cannot grant it")
        return self._verify(self._call("/v1/proposals/"+ref.id+"/execute",{"digest":ref.digest}),ref)
    def stop(self,ref):
        # Recheck immutable exact identity. No remote approval or global stop exposed.
        self.status(ref)
        return self._verify(self._call("/v1/proposals/"+ref.id+"/stop",{}),ref)
    def artifact(self,ref):
        p=self.status(ref)
        if p["status"]!="succeeded" or p["action"]["kind"]!="pc.capture_rios_frame":
            raise CompanionClientError("No verified framebuffer artifact")
        meta=(p.get("result") or {}).get("artifact")
        if type(meta) is not dict or type(meta.get("bytes")) is not int or not 0<meta["bytes"]<=MAX_ART or not isinstance(meta.get("sha256"),str):
            raise CompanionClientError("Invalid artifact metadata")
        b=self._call("/v1/proposals/"+ref.id+"/artifact",binary=True)
        if len(b)!=meta["bytes"] or not hmac.compare_digest(hashlib.sha256(b).hexdigest(),meta["sha256"]):
            raise CompanionClientError("Artifact verification failed")
        return b,meta
    @staticmethod
    def watch_state(p):
        """Mapping only; caller allocates its own uint32 task ID and seq, never hashes IDs/truncates digest."""
        states={"proposed":"awaiting_approval","approved":"queued","running":"running","succeeded":"completed",
                "failed":"failed","rejected":"cancelled","cancelled":"cancelled","expired":"cancelled"}
        try:return states[p["status"]]
        except (KeyError,TypeError):raise CompanionClientError("Unknown companion state")

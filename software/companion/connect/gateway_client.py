"""RiOS Connect protocol v1 client for the owner-operated RiOS gateway.

No HTTP operator credentials, remote-confirm, lease management, arbitrary host
discovery or implicit reconnect. The constructor accepts one explicitly paired
client from an owner-selected local endpoint and keeps its token in RAM only.
"""
from __future__ import annotations

import hashlib, hmac, ipaddress, json, re, ssl
from dataclasses import dataclass
from urllib.parse import urlsplit
from urllib.request import Request, build_opener, ProxyHandler, HTTPRedirectHandler, HTTPSHandler
from urllib.error import HTTPError, URLError
from http.client import HTTPException
from companion.client import CompanionClientError

JOB = re.compile(r"[a-f0-9]{12}\Z")
SESSION = re.compile(r"[a-f0-9]{16}\Z")
DIGEST = re.compile(r"[a-f0-9]{64}\Z")
TOKEN = re.compile(r"[A-Za-z0-9_-]{43}\Z")
TERMINAL = {"succeeded","failed","cancelled","expired","rejected"}
STATES = TERMINAL | {"pending","approved","running"}
MAX_ART = 8*1024*1024
MAX_JSON = 4*1024*1024

def canonical(obj):
    return json.dumps(obj,ensure_ascii=False,separators=(",",":"),sort_keys=True,allow_nan=False)

def unique(pairs):
    result={}
    for k,v in pairs:
        if k in result:
            raise ValueError("duplicate key")
        result[k]=v
    return result

def fail(msg):
    raise CompanionClientError(msg)

class NoRedirect(HTTPRedirectHandler):
    def redirect_request(self,*args,**kwargs):
        return None

def endpoint(url,ca=None):
    """No proxy, redirect, hostnames/DNS rebinding, public addresses or cleartext LAN."""
    try:
        parts=urlsplit(url)
        address=ipaddress.IPv4Address(parts.hostname)
        port=parts.port
    except (ValueError,TypeError):
        fail("Invalid explicit IPv4 companion endpoint")
    if parts.username or parts.password or parts.path not in ("","/") or parts.query or parts.fragment or not port:
        fail("Invalid companion endpoint")
    private=address.is_loopback or any(address in ipaddress.IPv4Network(n) for n in ("10.0.0.0/8","172.16.0.0/12","192.168.0.0/16"))
    if not private or parts.scheme not in ("http","https") or (parts.scheme!="https" and not address.is_loopback):
        fail("Loopback or private LAN TLS companion only")
    if parts.scheme=="https":
        if not ca:
            fail("Explicit companion CA required")
        try: ctx=ssl.create_default_context(cafile=ca)
        except (OSError,ssl.SSLError):fail("Companion CA unavailable")
        ctx.minimum_version=ssl.TLSVersion.TLSv1_2
        opener=build_opener(ProxyHandler({}),NoRedirect(),HTTPSHandler(context=ctx))
    else:
        if ca:fail("TLS CA requires HTTPS")
        opener=build_opener(ProxyHandler({}),NoRedirect())
    return f"{parts.scheme}://{address}:{port}",opener

@dataclass(frozen=True)
class ConnectRef:
    id:str
    digest:str
    session:str

class ConnectClient:
    def __init__(self,url,session,token,ca=None):
        if not isinstance(session,str) or not SESSION.fullmatch(session) or not isinstance(token,str) or not TOKEN.fullmatch(token):
            fail("Explicit Connect session/token required")
        self._base,self._opener=endpoint(url,ca)
        self._session=session
        self._token=token
        self._disconnected=False
        self._capabilities=set()
        self._workspace=""
        self._verify_status()

    @staticmethod
    def _transport(base,opener,secret,path,body=None,binary=None):
        # Paths originate from fixed application routes and validated IDs only.
        hdr={}
        if secret:hdr["Authorization"]="Bearer "+secret
        payload=None
        if body is not None:
            payload=canonical(body).encode("utf-8")
            if len(payload)>196608:fail("Connect request too large")
            hdr["Content-Type"]="application/json"
        req=Request(base+path,data=payload,headers=hdr)
        try:
            with opener.open(req,timeout=12) as r:
                mime=r.headers.get_content_type()
                if mime!=(binary or "application/json"):fail("Unexpected Connect content type")
                limit=MAX_ART if binary else MAX_JSON
                raw=r.read(limit+1)
                if len(raw)>limit:fail("Connect response too large")
                if isinstance(getattr(r,"length",None),int) and r.length>0:raise CompanionClientError("Truncated peer response")
                if binary:return raw
                obj=json.loads(raw.decode("utf-8"),object_pairs_hook=unique,parse_constant=lambda _: (_ for _ in ()).throw(ValueError()))
                if not isinstance(obj,dict) or obj.get("ok") is not True:fail("Invalid Connect response")
                return obj
        except HTTPError as e:
            e.close()
            raise CompanionClientError(f"Connect HTTP {e.code}") from None
        except (HTTPException,URLError,TimeoutError,OSError,UnicodeError,ValueError,TypeError) as e:
            raise CompanionClientError("Connect unavailable or invalid") from None

    @classmethod
    def pair(cls,url,code,label,ca=None):
        if not isinstance(code,str) or not re.fullmatch(r"[A-F0-9]{12}",code.strip().upper()) or not isinstance(label,str) or not 1<=len(label)<=48:
            fail("Explicit short-lived pair code and label required")
        base,opener=endpoint(url,ca)
        obj=cls._transport(base,opener,None,"/v1/pair",{"code":code.strip().upper(),"label":label})
        return cls(url,obj.get("session"),obj.get("token"),ca)

    def _call(self,path,body=None,binary=None):
        if self._disconnected:fail("Connect revoked")
        return self._transport(self._base,self._opener,self._token,path,body,binary)

    def _verify_status(self):
        obj=self._call("/v1/status")
        if obj.get("session")!=self._session:fail("Connect session mismatch")
        caps=obj.get("capabilities")
        if not isinstance(caps,list) or len(caps)>32 or any(not isinstance(c,str) or len(c)>48 for c in caps):fail("Connect capabilities invalid")
        self._capabilities=set(caps)
        self._workspace=obj.get("workspace","")
        self._job_summary=obj.get("job_summary") is True
        self._camera_package=obj.get("camera_package")
        if self._camera_package is not None and (not isinstance(self._camera_package,str) or not re.fullmatch(r"[A-Za-z][A-Za-z0-9_]*(?:\.[A-Za-z][A-Za-z0-9_]*)+",self._camera_package) or len(self._camera_package)>128):
            fail("Invalid paired camera package")
        return obj

    def capabilities(self):
        return set(self._capabilities)

    def workspace(self):
        return self._workspace

    def camera_package(self):
        return self._camera_package

    def status_info(self):
        obj=self._verify_status()
        # No bearer, session ID, local address, developer grant or host info.
        return {"connected":True,"capabilities":sorted(self._capabilities),"expires_in":obj.get("expires_in",0),
                "workspace":self._workspace,"camera_package":self._camera_package}

    def _check_ref(self,ref):
        if not isinstance(ref,ConnectRef) or not JOB.fullmatch(ref.id) or not DIGEST.fullmatch(ref.digest) or ref.session!=self._session:
            fail("Exact paired Connect reference required")

    def _verify_job(self,obj,ref=None):
        job=obj.get("job")
        try:
            if not isinstance(job,dict) or not JOB.fullmatch(job["id"]) or job["state"] not in STATES or not DIGEST.fullmatch(job["digest"]):raise ValueError
            if not isinstance(job["params"],dict) or not isinstance(job["target"],dict) or not isinstance(job["kind"],str):raise ValueError
            payload={k:job[k] for k in ("id","kind","params","target")}
            payload["session"]=self._session
            digest=hashlib.sha256(canonical(payload).encode()).hexdigest()
            if not hmac.compare_digest(digest,job["digest"]):raise ValueError
            if ref and (job["id"],job["digest"])!=(ref.id,ref.digest):raise ValueError
        except (KeyError,ValueError,TypeError):
            fail("Connect proposal identity or digest mismatch")
        # Compatibility with original native gateway state vocabulary.
        if job["state"] in ("approved","running","succeeded","failed") and job.get("approval_origin")!="local":
            fail("Gateway bridge requires independent local approval")
        out=dict(job)
        out["action"]={"kind":job["kind"],"params":job["params"]}
        out["status"]="proposed" if job["state"]=="pending" else job["state"]
        return out

    def propose(self,kind,params):
        if kind not in self._capabilities:fail("Connect capability not enabled")
        obj=self._verify_job(self._call("/v1/jobs",{"kind":kind,"params":params}))
        if canonical(obj["action"])!=canonical({"kind":kind,"params":params}):fail("Connect changed action")
        if kind in ("android.camera_screenshot","android.camera_shutter") and obj["target"].get("camera_package")!=self._camera_package:
            fail("Connect camera target changed")
        if obj["status"]!="proposed":fail("Connect proposal not pending")
        return ConnectRef(obj["id"],obj["digest"],self._session),obj

    def status(self,ref,summary=False):
        self._check_ref(ref)
        suffix="/status" if summary and self._job_summary else ""
        return self._verify_job(self._call("/v1/jobs/"+ref.id+suffix),ref)

    def execute(self,ref):
        p=self.status(ref)
        if p["status"]=="running" or p["status"] in TERMINAL:return p
        if p["status"]!="approved":fail("Independent local operator approval required")
        # No /confirm endpoint is exposed by this client: never remotely approve.
        return self._verify_job(self._call("/v1/jobs/"+ref.id+"/execute",{"digest":ref.digest}),ref)

    def stop(self,ref):
        self._check_ref(ref)
        self.status(ref)
        return self._verify_job(self._call("/v1/jobs/"+ref.id+"/stop",{}),ref)

    def artifact(self,ref):
        p=self.status(ref)
        kind=p["kind"]
        if p["status"]!="succeeded":fail("No approved artifact")
        if kind in ("android.screenshot","windows.screenshot","android.camera_screenshot"):
            endpoint_suffix,mime,flag="image","image/png","has_image"
        elif kind=="workspace.export":
            endpoint_suffix,mime,flag="file","application/octet-stream","has_file"
        else:
            fail("No Connect artifact")
        meta=p.get("result")
        if not p.get(flag) or not isinstance(meta,dict) or type(meta.get("bytes")) is not int or not 0<meta["bytes"]<=MAX_ART or not isinstance(meta.get("sha256"),str) or not DIGEST.fullmatch(meta["sha256"]):
            fail("Invalid Connect artifact metadata")
        raw=self._call("/v1/jobs/"+ref.id+"/"+endpoint_suffix,binary=mime)
        if len(raw)!=meta["bytes"] or not hmac.compare_digest(hashlib.sha256(raw).hexdigest(),meta["sha256"]):
            fail("Connect artifact integrity failure")
        return raw,meta

    def disconnect(self):
        # Do not retry or reuse a disconnected token, even if network failed.
        try:
            self._call("/v1/disconnect",{})
        finally:
            self._disconnected=True
            self._token=""
            self._capabilities=set()

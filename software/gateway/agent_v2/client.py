"""Owner-facing RiOS CLI: review exact workflows, approve/reject and retrieve results."""
import argparse, ipaddress, hashlib, http.client, json, os, re, secrets, ssl, stat, sys, urllib.parse, urllib.request, urllib.error
from pathlib import Path
from ..rio_gateway import NoRedirect

class Client:
    def __init__(self,url,token,ca=None):
        parsed=urllib.parse.urlsplit(url)
        if (parsed.scheme not in ("http","https") or not parsed.hostname or parsed.username or parsed.password
            or parsed.path not in ("","/") or parsed.query or parsed.fragment
            or (parsed.scheme=="http" and parsed.hostname not in ("127.0.0.1","localhost"))):
            raise ValueError("Use loopback HTTP or HTTPS with a trusted CA.")
        if parsed.hostname!="localhost":
            try: addr=ipaddress.IPv4Address(parsed.hostname)
            except ValueError:raise ValueError("Use an explicit loopback/private IPv4 address.") from None
            if not (addr.is_loopback or any(addr in ipaddress.IPv4Network(n) for n in ("10.0.0.0/8","172.16.0.0/12","192.168.0.0/16"))):
                raise ValueError("Refusing public gateway address.")
        self.url=url.rstrip("/");self.token=token;self.epoch=None
        self.opener=urllib.request.build_opener(NoRedirect(),urllib.request.ProxyHandler({}),urllib.request.HTTPSHandler(context=ssl.create_default_context(cafile=ca)))
        self.epoch=self.request("/v1/snapshot")["session_epoch"]
    def request(self,path,data=None,raw=False):
        if not path.startswith(("/v1/","/v2/agent/")):raise ValueError("bad path")
        headers={"Authorization":"Bearer "+self.token,"Accept":"application/octet-stream" if raw else "application/json"}
        if self.epoch is not None:headers["X-RIO-Session"]=str(self.epoch)
        if data is not None:headers["Content-Type"]="application/json"
        req=urllib.request.Request(self.url+path,None if data is None else json.dumps(data,ensure_ascii=False).encode(),headers=headers)
        try:
            with self.opener.open(req,timeout=60) as r:
                payload=r.read(8*1024*1024+1)
                if len(payload)>8*1024*1024:raise ValueError("response too large")
                # Bounded HTTPResponse.read may return a syntactically valid
                # prefix on early EOF without raising IncompleteRead.
                if type(getattr(r,"length",None)) is int and r.length>0:
                    raise ValueError("incomplete gateway response")
                if raw:return payload,r.headers
                obj=json.loads(payload)
                if not isinstance(obj,dict):raise ValueError("invalid gateway response")
                return obj
        except urllib.error.HTTPError as e:
            code=e.code
            try:
                with e:
                    details=json.loads(e.read(8192))
                    if not isinstance(details,dict):raise ValueError("invalid error response")
                    error=details.get("error","request failed")
                    if not isinstance(error,str) or not 1<=len(error)<=96 or not error.isprintable():
                        raise ValueError("invalid error response")
            except (ValueError,OSError,http.client.HTTPException):error="unreadable_response"
            raise ValueError(f"HTTP {code}: "+error) from None
        except http.client.HTTPException:
            # Do not replay a request that may already have reached the gateway.
            raise ValueError("incomplete or invalid gateway response") from None
    def post(self,path,**fields):
        return self.request(path,dict(request_id=secrets.token_hex(16),session_epoch=self.epoch,**fields))
    def model_plan(self,text,mem):
        return self.post("/v2/agent/propose",request=text,allow_model_planning=True,memory_ids=mem)
    def direct(self,workflow):return self.post("/v2/agent/propose",workflow=workflow)
    def decide(self,pid,digest,decision):return self.post("/v2/agent/approve",proposal_id=pid,digest=digest,decision=decision)
    def job(self,tid):return self.request("/v2/agent/jobs/"+str(tid))
    def pause(self,tid,action):return self.post("/v1/actions",task_id=tid,action=action)
    def download(self,tid,aid,dest):
        raw,headers=self.request(f"/v1/tasks/{tid}/attachments/{aid}",raw=True)
        if hashlib.sha256(raw).hexdigest()!=headers.get("X-SHA256"):raise ValueError("attachment hash mismatch")
        target=Path(dest);created=None
        try:
            with target.open("xb") as f:
                created=os.fstat(f.fileno())
                if f.write(raw)!=len(raw):raise OSError("incomplete download write")
        except BaseException:
            # Exclusive creation never replaces an existing file. Remove only
            # our own failed output, not a destination replaced by someone
            # else while this write/close was in progress.
            if created is not None:
                try:
                    current=target.lstat()
                    if created.st_ino and stat.S_ISREG(current.st_mode) and (current.st_dev,current.st_ino)==(created.st_dev,created.st_ino):
                        target.unlink()
                except OSError:pass
            raise
        return {"ok":True,"file":str(dest),"sha256":headers["X-SHA256"],"size":len(raw)}

def show(d): print(json.dumps(d,ensure_ascii=False,indent=2))
def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--url",default="http://127.0.0.1:8765");p.add_argument("--ca");s=p.add_subparsers(dest="cmd",required=True)
    for cmd in ("capabilities","snapshot","memory-list"):s.add_parser(cmd)
    q=s.add_parser("memory-put");q.add_argument("id");q.add_argument("text");q.add_argument("--revision")
    q=s.add_parser("memory-delete");q.add_argument("id");q.add_argument("--revision")
    q=s.add_parser("propose");q.add_argument("json_file")
    q=s.add_parser("plan-model",help="Explicitly send your prompt + chosen memory to DeepSeek; may incur charges.");q.add_argument("request");q.add_argument("--memory",action="append",default=[])
    q=s.add_parser("review");q.add_argument("proposal")
    for cmd in ("approve","reject"):
        q=s.add_parser(cmd);q.add_argument("proposal");q.add_argument("digest")
    for cmd in ("status","pause","resume","cancel","retry"):
        q=s.add_parser(cmd);q.add_argument("job",type=int)
    q=s.add_parser("download");q.add_argument("job",type=int);q.add_argument("attachment",type=int);q.add_argument("dest")
    # Existing Connect v2 uses its original proposal channel and independent operator approval.
    q=s.add_parser("connect-request",help="Submit explicitly selected exact operation to an installed Connect v2 planner.");q.add_argument("json_file")
    q=s.add_parser("connect-review");q.add_argument("proposal",type=int)
    for cmd in ("connect-approve","connect-reject"):
        q=s.add_parser(cmd);q.add_argument("proposal",type=int);q.add_argument("digest")
    a=p.parse_args()
    token=os.getenv("RIO_GATEWAY_TOKEN","")
    if not token:p.error("set RIO_GATEWAY_TOKEN in your local process environment")
    try:
        c=Client(a.url,token,a.ca)
        if a.cmd=="capabilities":d=c.request("/v2/agent/capabilities")
        elif a.cmd=="snapshot":d=c.request("/v1/snapshot")
        elif a.cmd=="memory-list":d=c.request("/v2/agent/memory")
        elif a.cmd in ("memory-put","memory-delete"):
            revision=a.revision
            if revision is None:
                old=c.request("/v1/personal/memory/get",{"id":a.id})["record"]
                if old is not None:
                    show(old)
                    action="UPDATE" if a.cmd=="memory-put" else "DELETE"
                    if input("Type "+action+" to confirm this exact note version: ")!=action:
                        print("No change.");return 0
                    revision=old["revision"]
                elif a.cmd=="memory-delete":
                    print("No matching note.");return 0
            fields={"session_epoch":c.epoch,"id":a.id,"confirm":True,"expected_revision":revision}
            if a.cmd=="memory-put":d=c.request("/v2/agent/memory",{**fields,"text":a.text})
            else:d=c.request("/v2/agent/memory/delete",fields)
        elif a.cmd=="propose":d=c.direct(json.loads(Path(a.json_file).read_text(encoding="utf-8")))
        elif a.cmd=="plan-model":d=c.model_plan(a.request,a.memory)
        elif a.cmd=="review":d=c.request("/v2/agent/proposals/"+a.proposal)
        elif a.cmd in ("approve","reject"):d=c.decide(a.proposal,a.digest,a.cmd)
        elif a.cmd=="status":d=c.job(a.job)
        elif a.cmd in ("pause","resume","cancel"):d=c.pause(a.job,a.cmd)
        elif a.cmd=="retry":d=c.post("/v2/agent/retry",job_id=a.job)
        elif a.cmd=="download":d=c.download(a.job,a.attachment,a.dest)
        elif a.cmd=="connect-request":
            v=json.loads(Path(a.json_file).read_text(encoding="utf-8"))
            if type(v) is not dict or set(v)!={"kind","params"}:raise ValueError("expected exact kind + params JSON")
            d=c.post("/v1/connect/proposals",**v)
        elif a.cmd=="connect-review":d=c.request("/v1/proposals/"+str(a.proposal))
        elif a.cmd in ("connect-approve","connect-reject"):
            d=c.post("/v1/proposals/"+str(a.proposal)+"/decision",digest=a.digest,decision=a.cmd.split("-")[1])
        show(d)
    except (OSError,EOFError,ValueError,KeyError,TypeError) as e:
        print(str(e),file=sys.stderr);return 1
    return 0
if __name__=="__main__":raise SystemExit(main())

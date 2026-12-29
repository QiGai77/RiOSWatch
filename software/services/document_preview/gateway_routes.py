"""Scoped document routes for existing RiOS gateway authentication/TLS.
The handler must authenticate bearer and exact X-RIO-Session before calling.
"""
import hashlib,os,re,tempfile,threading
from urllib.parse import urlsplit,parse_qs
from .preview import Explorer,PreviewStore,PreviewError,ResourceOpenCache

def display(s):
    # Native label bounded by bytes; full identity stays opaque, never uses display string as path.
    b=s.encode("utf-8")
    return s if len(b)<=95 else b[:92].decode("utf-8","ignore")+"…"

class DocumentRoutes:
    def __init__(self,gateway,root=None):
        self.gateway=gateway;self.epoch=gateway.epoch;self.lock=threading.RLock()
        self.explorer=Explorer(root,self.epoch) if root else None
        self.resources=PreviewStore(self.epoch);self.tasks=PreviewStore(self.epoch)
        self.opens=ResourceOpenCache(self.explorer,self.resources) if self.explorer else None
    def close(self):
        try:self.resources.close();self.tasks.close()
        finally:
            if self.opens:self.opens.explorer.close()
            if self.explorer:self.explorer.close()
    def _authorized_explorer(self):
        # A disabled/replaced resource scope may still have cached previews.
        # Those opaque IDs cannot independently authorize access.
        if not self.explorer or not self.opens or self.opens.explorer is not self.explorer:
            raise PreviewError("explorer_not_configured",503)
        return self.explorer
    def manifest(self,store,tid,aid):
        m=store.manifest(self.epoch,tid,aid);m["display_name"]=display(m["name"]);return m
    def resource_open(self,data):
        self._authorized_explorer()
        m=self.opens.open(data);m["display_name"]=display(m["name"])
        return m
    def task_manifest(self,tid,aid):
        # Authoritative gateway attachment verifies exact ownership and SHA before every request.
        meta,raw=self.gateway.attachment(tid,aid)
        if (tid,aid) not in self.tasks.rows:
            with tempfile.TemporaryFile() as f:
                f.write(raw);f.flush();f.seek(0)
                self.tasks.register(self.epoch,tid,aid,os.dup(f.fileno()),meta["name"])
        m=self.manifest(self.tasks,tid,aid)
        if m["sha256"]!=hashlib.sha256(raw).hexdigest():raise PreviewError("attachment_integrity",409)
        return m
    def handle(self,method,path,data=None):
        u=urlsplit(path);p=u.path
        try:q=parse_qs(u.query,strict_parsing=True,keep_blank_values=True,max_num_fields=8) if u.query else {}
        except ValueError:raise PreviewError("bad_query") from None
        if any(len(v)!=1 for v in q.values()):raise PreviewError("bad_query")
        def num(k,d):
            v=q.get(k,[str(d)])[0]
            if not re.fullmatch("[0-9]{1,6}",v):raise PreviewError("bad_query")
            return int(v)
        with self.lock:
            if method=="GET" and p=="/v1/documents/root" and not q:
                explorer=self._authorized_explorer()
                return {"session_epoch":self.epoch,"root_id":explorer.root_id},None
            if method=="GET" and (m:=re.fullmatch(r"/v1/documents/directory/([a-f0-9]{32})",p)):
                explorer=self._authorized_explorer()
                if set(q)-{"page","limit"}:raise PreviewError("bad_query")
                r=explorer.list(self.epoch,m[1],num("page",0),num("limit",4));r["session_epoch"]=self.epoch
                for entry in r["entries"]:entry["display_name"]=display(entry["name"])
                return r,None
            if method=="POST" and p=="/v1/documents/open" and not q:return self.resource_open(data),None
            if method=="GET" and (m:=re.fullmatch(r"/v1/documents/(task|resource)/([0-9]{1,10})/([0-9]{1,10})/(manifest|page|summary)",p)):
                kind,tid,aid,op=m[1],int(m[2]),int(m[3]),m[4]
                if not 0<tid<=0xffffffff or not 0<aid<=0xffffffff:raise PreviewError("invalid_id")
                if kind=="resource":self._authorized_explorer()
                store=self.tasks if kind=="task" else self.resources
                manifest=self.task_manifest(tid,aid) if kind=="task" else self.manifest(store,tid,aid)
                if op=="manifest":
                    if q:raise PreviewError("bad_query")
                    return manifest,None
                if op=="summary":
                    if q:raise PreviewError("bad_query")
                    return store.summary(self.epoch,tid,aid),None
                if set(q)-{"page","zoom","x","y","size","format"}:raise PreviewError("bad_query")
                return store.render(self.epoch,tid,aid,num("page",0),num("zoom",1),num("x",0),num("y",0),num("size",240),q.get("format",["rgb565"])[0])
            raise PreviewError("not_found",404)

def install(server,root=None):
    """Compose with Connect/Agent route wrappers. Existing owner TLS/auth unchanged."""
    gateway=server.gateway
    routes=DocumentRoutes(gateway,root)
    previous=server.RequestHandlerClass
    class DocumentsHandler(previous):
        def route(self,method):
            if not self.path.startswith("/v1/documents/"):
                return super().route(method)
            if not gateway.auth(self.headers.get("Authorization")):
                return self.send_json(401,{"ok":False,"error":"unauthorized"})
            if self.headers.get("X-RIO-Session")!=str(gateway.epoch):
                return self.send_json(409,{"ok":False,"error":"session_mismatch"})
            try:
                value,headers=routes.handle(method,self.path,self.data() if method=="POST" else None)
                if headers:self.send_payload(200,value,headers["Content-Type"],{k:v for k,v in headers.items() if k.startswith("X-")})
                else:self.send_json(200,value)
            except PreviewError as e:self.send_json(e.status,{"ok":False,"error":e.code})
            except Exception as e:
                # Existing Gateway API errors from authoritative attachment/data read.
                status=getattr(e,"status",500);code=getattr(e,"code","preview_failed")
                self.send_json(status if type(status)is int else 500,{"ok":False,"error":code if isinstance(code,str) else "preview_failed"})
    server.RequestHandlerClass=DocumentsHandler
    close=server.server_close
    def close_documents():
        try:
            with routes.lock:routes.close()
        finally:close()
    server.server_close=close_documents
    return routes

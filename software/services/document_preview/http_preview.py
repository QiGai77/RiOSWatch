"""Optional local authenticated HTTP adapter; production gateway can call PreviewStore/Explorer directly."""
import argparse,hmac,json,os,re,secrets,threading
from http.server import BaseHTTPRequestHandler,ThreadingHTTPServer
from urllib.parse import parse_qs,urlsplit
from preview import Explorer,PreviewStore,PreviewError,ResourceOpenCache

class LocalSession:
    def __init__(self,root,token):
        if not isinstance(token,str) or not re.fullmatch(r"[!-~]{24,256}",token):raise ValueError("strong RIO_PREVIEW_TOKEN required")
        self.token=token;self.epoch=secrets.randbelow(0xffffffff)+1
        self.explorer=Explorer(root,self.epoch);self.store=PreviewStore(self.epoch);self.lock=threading.Lock()
        self.opens=ResourceOpenCache(self.explorer,self.store)
    def open(self,d):
        manifest=self.opens.open(d)
        manifest["scope"]="explorer_preview";return manifest
    def close(self):
        try:self.store.close()
        finally:self.explorer.close()

class Handler(BaseHTTPRequestHandler):
    def log_message(self,*args):pass
    def setup(self):
        super().setup();self.connection.settimeout(10)
    def reply(self,status,body,headers=None):
        if not isinstance(body,bytes):
            body=json.dumps(body,ensure_ascii=False,separators=(",",":")).encode();headers={"Content-Type":"application/json"}
        self.send_response(status)
        for k,v in (headers or {}).items():
            if k.lower() not in ("content-length","cache-control"):self.send_header(k,v)
        self.send_header("Content-Length",str(len(body)));self.send_header("Cache-Control","no-store")
        self.send_header("X-Content-Type-Options","nosniff");self.end_headers();self.wfile.write(body)
    def data(self):
        if self.headers.get("Transfer-Encoding") or self.headers.get("Content-Type","").split(";")[0]!="application/json":raise PreviewError("json_required",415)
        try:n=int(self.headers.get("Content-Length",""))
        except ValueError:raise PreviewError("bad_length") from None
        if not 0<n<=2048:raise PreviewError("body_limit",413)
        b=self.rfile.read(n)
        if len(b)!=n:raise PreviewError("bad_length")
        try:return json.loads(b)
        except (ValueError,UnicodeError):raise PreviewError("bad_json") from None
    def route(self,method):
        s=self.server.session
        try:
            if not hmac.compare_digest(self.headers.get("Authorization","").encode(),("Bearer "+s.token).encode()):raise PreviewError("unauthorized",401)
            u=urlsplit(self.path);path=u.path
            if method=="GET" and path=="/v1/explorer/session" and not u.query:
                return self.reply(200,{"session_epoch":s.epoch,"root_id":s.explorer.root_id})
            if self.headers.get("X-RIO-Session")!=str(s.epoch):raise PreviewError("session_mismatch",409)
            q=parse_qs(u.query,strict_parsing=True,keep_blank_values=True,max_num_fields=8) if u.query else {}
            if any(len(v)!=1 for v in q.values()):raise PreviewError("bad_query")
            def number(key,default):
                raw=q.get(key,[str(default)])[0]
                if not re.fullmatch(r"[0-9]{1,7}",raw):raise PreviewError("bad_query")
                return int(raw)
            if method=="POST" and path=="/v1/explorer/open":
                if q:raise PreviewError("bad_query")
                payload=self.data()
                with s.lock:res=s.open(payload)
                self.reply(201,res);return
            with s.lock:
                if method=="GET" and (m:=re.fullmatch(r"/v1/explorer/([0-9a-f]{32})",path)):
                    if set(q)-{"page","limit"}:raise PreviewError("bad_query")
                    status,body,hdrs=200,s.explorer.list(s.epoch,m[1],number("page",0),number("limit",8)),None
                elif method=="GET" and (m:=re.fullmatch(r"/v1/tasks/([0-9]{1,10})/attachments/([0-9]{1,10})/document/summary",path)):
                    if q:raise PreviewError("bad_query")
                    status,body,hdrs=200,s.store.summary(s.epoch,int(m[1]),int(m[2])),None
                elif method=="GET" and (m:=re.fullmatch(r"/v1/tasks/([0-9]{1,10})/attachments/([0-9]{1,10})/document",path)):
                    task,aid=int(m[1]),int(m[2])
                    if not q:status,body,hdrs=200,s.store.manifest(s.epoch,task,aid),None
                    else:
                        if set(q)-{"page","zoom","x","y","size","format"}:raise PreviewError("bad_query")
                        body,hdrs=s.store.render(s.epoch,task,aid,number("page",0),number("zoom",1),number("x",0),number("y",0),number("size",320),q.get("format",["rgb565"])[0])
                        status=200
                else:raise PreviewError("not_found",404)
            self.reply(status,body,hdrs)
        except PreviewError as e:self.reply(e.status,{"ok":False,"error":e.code})
        except (ValueError,TypeError):self.reply(400,{"ok":False,"error":"bad_request"})
        except OSError:self.close_connection=True
        except Exception:self.reply(500,{"ok":False,"error":"preview_failed"})
    def do_GET(self):self.route("GET")
    def do_POST(self):self.route("POST")

def serve(root,token,port=8767):
    server=ThreadingHTTPServer(("127.0.0.1",port),Handler);server.daemon_threads=True;server.session=LocalSession(root,token)
    prior=server.server_close
    def close():
        try:
            with server.session.lock:server.session.close()
        finally:prior()
    server.server_close=close
    return server

def main():
    p=argparse.ArgumentParser();p.add_argument("--root",required=True);p.add_argument("--port",type=int,default=8767)
    a=p.parse_args()
    with serve(a.root,os.getenv("RIO_PREVIEW_TOKEN",""),a.port) as server:
        print("RiOS local preview listening on 127.0.0.1:"+str(server.server_address[1]),flush=True)
        try:server.serve_forever()
        finally:server.session.close()
if __name__=="__main__":main()

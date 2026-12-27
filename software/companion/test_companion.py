import hashlib,json,os,re,subprocess,sys,tempfile,threading,time,unittest,urllib.request,urllib.error
from pathlib import Path
from unittest.mock import patch
from adapters import AdbStatus,Adapters,ActionError,Cancelled,LocalFiles
from service import Companion,ApiError,token
from client import CompanionClient,CompanionClientError,ProposalRef

HERE=Path(__file__).resolve().parent
EXE=Path(os.environ.get("RIO_TEST_FRAME_EXE",HERE.parent/"build-host"/"rios_watch"))

class HttpTest(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory(prefix="rios-companion-")
        self.root=Path(self.tmp.name).resolve();self.files=self.root/"approved";self.files.mkdir()
        self.art=self.root/"artifacts";self.art.mkdir();self.admin_file=self.root/"operator.token"
        (self.files/"notes.txt").write_text("合规测试 — authorized text",encoding="utf8")
        (self.root/"outside.txt").write_text("outside sensitive dummy",encoding="utf8")
        try:(self.files/"escape.txt").symlink_to(self.root/"outside.txt")
        except OSError:pass
        (self.files/"too-big.txt").write_bytes(b"a"*65537)
        command=[sys.executable,"-B",str(HERE/"service.py"),"serve","--port","0","--admin-file",str(self.admin_file),"--allow-dir",str(self.files)]
        self.has_frame=EXE.is_file()
        if self.has_frame:command += ["--frame-exe",str(EXE.resolve()),"--artifact-dir",str(self.art)]
        self.proc=subprocess.Popen(command,stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
        line=self.proc.stdout.readline()
        if not line:self.fail(self.proc.stderr.read())
        self.port=json.loads(line)["port"];self.admin=self.admin_file.read_text().strip()
        self.assertEqual(json.loads(line)["listening"],"127.0.0.1")
    def tearDown(self):
        self.proc.terminate()
        try:self.proc.wait(timeout=5)
        except subprocess.TimeoutExpired:self.proc.kill();self.proc.wait()
        self.proc.stdout.close();self.proc.stderr.close();self.tmp.cleanup()
    def call(self,path,secret=None,body=None,code=200,raw=False,headers=None):
        h=dict(headers or {})
        if secret:h["Authorization"]="Bearer "+secret
        b=None if body is None else json.dumps(body).encode()
        if b is not None:h["Content-Type"]="application/json"
        req=urllib.request.Request(f"http://127.0.0.1:{self.port}{path}",data=b,headers=h)
        try:
            with urllib.request.urlopen(req,timeout=15) as r:
                self.assertEqual(r.status,code)
                data=r.read();return data if raw else json.loads(data)
        except urllib.error.HTTPError as e:
            self.assertEqual(e.code,code,e.read().decode());return None
    def paired(self,label="test watch"):
        p=self.call("/v1/operator/pair-code",self.admin,{})
        return self.call("/v1/pair",body={"code":p["pairing_code"],"label":label})
    def prop(self,t,kind,params):
        return self.call("/v1/proposals",t,{"kind":kind,"params":params})
    def approve(self,p,approved=True):
        return self.call("/v1/operator/proposals/"+p["id"]+("/approve" if approved else "/reject"),self.admin,{"digest":p["digest"]})
    def execute(self,t,p,code=200):
        return self.call("/v1/proposals/"+p["id"]+"/execute",t,{"digest":p["digest"]},code=code)
    def test_pair_auth_disabled_and_ownership(self):
        self.call("/v1/capabilities",code=401)
        code=self.call("/v1/operator/pair-code",self.admin,{})["pairing_code"]
        self.call("/v1/pair",body={"code":"0"*12,"label":"wrong"},code=403)
        s=self.call("/v1/pair",body={"code":code,"label":"watch"})
        t=s["token"]
        self.call("/v1/pair",body={"code":code,"label":"replay"},code=403)
        self.call("/v1/operator/pair-code",t,{},code=401)
        caps=self.call("/v1/capabilities",t)["capabilities"]
        self.assertIn("pc.read_text",caps);self.assertNotIn("android.usb_status",caps);self.assertNotIn("windows.client_click",caps)
        self.call("/v1/proposals",t,{"kind":"shell","params":{"cmd":"echo bad"}},code=400)
        self.call("/v1/proposals",t,{"kind":"pc.read_text","params":{"name":"../outside.txt"}},code=400)
        self.call("/v1/proposals",t,{"kind":"pc.read_text","params":{"name":"C:\\outside.txt"}},code=400)
        p=self.prop(t,"pc.read_text",{"name":"notes.txt"})
        other=self.paired("other")["token"]
        self.call("/v1/proposals/"+p["id"],other,code=404)
        self.call("/v1/proposals/"+p["id"]+"/execute",other,{"digest":p["digest"]},code=404)
        self.call("/v1/operator/proposals/"+p["id"]+"/approve",t,{"digest":p["digest"]},code=401)
        self.call("/v1/operator/revoke",self.admin,{"session":s["session"]})
        self.call("/v1/capabilities",t,code=401)
    def test_exact_approval_read_and_replay(self):
        t=self.paired()["token"]; p=self.prop(t,"pc.read_text",{"name":"notes.txt"})
        self.execute(t,p,409)
        self.call("/v1/operator/proposals/"+p["id"]+"/approve",self.admin,{"digest":"0"*64},code=409)
        self.assertEqual(self.approve(p)["status"],"approved")
        self.call("/v1/proposals/"+p["id"]+"/execute",t,{"digest":"f"*64},code=409)
        first=self.execute(t,p)
        self.assertEqual(first["status"],"succeeded");self.assertIn("authorized text",first["result"]["text"])
        (self.files/"notes.txt").write_text("modified after approved read")
        replay=self.execute(t,p);self.assertEqual(replay["result"],first["result"])
        listing=self.prop(t,"pc.list_text_files",{});self.approve(listing)
        names=[x["name"] for x in self.execute(t,listing)["result"]["files"]]
        self.assertNotIn("escape.txt",names);self.assertIn("notes.txt",names)
        for name in ("escape.txt","too-big.txt"):
            q=self.prop(t,"pc.read_text",{"name":name});self.approve(q);self.assertEqual(self.execute(t,q)["status"],"failed")
    def test_stop_and_rejection(self):
        t=self.paired()["token"]
        p=self.prop(t,"pc.read_text",{"name":"notes.txt"})
        self.assertEqual(self.approve(p,False)["status"],"rejected")
        self.assertEqual(self.execute(t,p)["status"],"rejected")
        q=self.prop(t,"pc.read_text",{"name":"notes.txt"});self.approve(q)
        self.assertEqual(self.call("/v1/proposals/"+q["id"]+"/stop",t,{})["status"],"cancelled")
        self.assertEqual(self.execute(t,q)["status"],"cancelled")
        other=self.prop(t,"pc.list_text_files",{});self.approve(other)
        self.assertEqual(self.execute(t,other)["status"],"succeeded")
    def test_actual_frame_artifact(self):
        if not self.has_frame:self.skipTest("Actual native LVGL host executable not available; build first")
        t=self.paired()["token"]; p=self.prop(t,"pc.capture_rios_frame",{})
        self.execute(t,p,409);self.assertFalse(list(self.art.iterdir()))
        self.approve(p); done=self.execute(t,p)
        self.assertEqual(done["status"],"succeeded",done)
        b=self.call("/v1/proposals/"+p["id"]+"/artifact",t,raw=True)
        self.assertTrue(b.startswith(b"\x89PNG\r\n\x1a\n"))
        self.assertEqual(hashlib.sha256(b).hexdigest(),done["result"]["artifact"]["sha256"])
        self.assertEqual(len(list(self.art.iterdir())),1)
        self.execute(t,p);self.assertEqual(len(list(self.art.iterdir())),1)
        other=self.paired("other")["token"];self.call("/v1/proposals/"+p["id"]+"/artifact",other,code=404)
    def test_gateway_client_requires_local_approval(self):
        challenge=self.call("/v1/operator/pair-code",self.admin,{})["pairing_code"]
        client=CompanionClient.pair(self.port,challenge,"gateway bridge")
        ref,p=client.propose("pc.read_text",{"name":"notes.txt"})
        self.assertEqual(client.watch_state(p),"awaiting_approval")
        with self.assertRaises(CompanionClientError):client.execute(ref)
        with self.assertRaises(CompanionClientError):client.status(ProposalRef(ref.id,"0"*64,ref.session))
        self.assertFalse(hasattr(client,"approve"))
        self.approve(p)
        result=client.execute(ref)
        self.assertEqual(client.watch_state(result),"completed")
        self.assertIn("authorized text",result["result"]["text"])
        self.assertEqual(client.execute(ref)["result"],result["result"])
        ref2,p2=client.propose("pc.list_text_files",{})
        self.assertEqual(client.stop(ref2)["status"],"cancelled")
        self.assertEqual(client.execute(ref2)["status"],"cancelled")
        if self.has_frame:
            frame,fp=client.propose("pc.capture_rios_frame",{})
            self.approve(fp);self.assertEqual(client.execute(frame)["status"],"succeeded")
            data,meta=client.artifact(frame);self.assertEqual(hashlib.sha256(data).hexdigest(),meta["sha256"])
        with patch.dict(os.environ,{"RIO_COMPANION_ENABLED":"0"}):self.assertIsNone(CompanionClient.from_env())
    def test_pair_limited_and_no_browser_origin(self):
        code=self.call("/v1/operator/pair-code",self.admin,{})["pairing_code"]
        for _ in range(5):self.call("/v1/pair",body={"code":"!"*12,"label":"bad"},code=403)
        self.call("/v1/pair",body={"code":code,"label":"expired attempts"},code=403)
        self.call("/health",headers={"Origin":"https://example.invalid"},code=400)
class PolicyTest(unittest.TestCase):
    def test_expiry_and_cancel_running(self):
        clock=[100.0]
        seen=threading.Event(); release=threading.Event(); calls=[]
        class Fake:
            def validate(self,k,p):return dict(p)
            def target(self,k):return "explicit test device"
            def execute(self,k,p,pid,event):
                calls.append(pid);seen.set()
                while not event.is_set():
                    if release.wait(.02):return {"ok":True}
                raise Cancelled("Stopped fake device")
        a=Companion(Fake(),token(),now=lambda:clock[0]);c=a.code();session=a.pair(c["pairing_code"],"test");s=a.session(session["token"])
        expired=a.propose(s,"mock.action",{});clock[0]+=61
        with self.assertRaises(ApiError):a.approve(expired["id"],expired["digest"],True)
        p=a.propose(s,"mock.action",{});a.approve(p["id"],p["digest"],True)
        result=[];th=threading.Thread(target=lambda:result.append(a.execute(s,p["id"],p["digest"])))
        th.start();self.assertTrue(seen.wait(2));self.assertEqual(a.execute(s,p["id"],p["digest"])["status"],"running")
        self.assertEqual(a.stop(p["id"],s)["stop_requested"],True);th.join(2)
        self.assertEqual(result[0]["status"],"cancelled");self.assertEqual(len(calls),1)
        clock[0]+=301
        with self.assertRaises(ApiError):a.session(session["token"])
    def test_adb_allowlist_fake_only(self):
        a=AdbStatus(Path(sys.executable).resolve(),"USB_TEST_001")
        with patch("adapters.subprocess.run") as run:
            run.return_value=subprocess.CompletedProcess([],0,stdout=b"device\n")
            self.assertEqual(a.status(threading.Event()),{"device_state":"device"})
            self.assertEqual(run.call_args.args[0],[str(a.exe),"-s","USB_TEST_001","get-state"])
            self.assertFalse(run.call_args.kwargs["shell"])
        with self.assertRaises(ActionError):AdbStatus(Path(sys.executable).resolve(),";shell bad")

    def test_operator_request_ignores_http_proxy_and_handles_non_json_error(self):
        import service as svc
        with patch.dict(os.environ,{"HTTP_PROXY":"http://127.0.0.1:9","http_proxy":"http://127.0.0.1:9"}):
            from http.server import BaseHTTPRequestHandler, HTTPServer
            class H(BaseHTTPRequestHandler):
                def log_message(self,*a):pass
                def do_GET(self):
                    if self.path=="/bad":
                        self.send_response(502);self.end_headers();self.wfile.write(b"not json")
                    else:
                        self.send_response(200);self.end_headers();self.wfile.write(b'{"ok":true}')
            srv=HTTPServer(("127.0.0.1",0),H)
            th=threading.Thread(target=srv.serve_forever,daemon=True);th.start()
            try:
                self.assertEqual(svc.request(srv.server_address[1],"secret","/ok"),{"ok":True})
                with self.assertRaises(ActionError) as ctx:
                    svc.request(srv.server_address[1],"secret","/bad")
                self.assertIn("HTTP 502",str(ctx.exception))
            finally:
                srv.shutdown();srv.server_close();th.join(2)
if __name__=="__main__":unittest.main(verbosity=2)

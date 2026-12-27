import contextlib, hashlib, http.client, json, os, pathlib, socket, ssl, sys, tempfile, threading, time, unittest
from bridge import Bridge,server,Error,sha,validate_png

class TestBridge(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory()
        self.root=pathlib.Path(self.tmp.name)
        (self.root/"samples").mkdir()
        (self.root/"samples"/"hello.txt").write_text("hello world",encoding="utf-8")
        self.bridge=Bridge(self.root)
        self.s=server(self.bridge,port=0)
        self.thread=threading.Thread(target=self.s.serve_forever,daemon=True);self.thread.start()
        self.base="127.0.0.1:"+str(self.s.server_port)
        self.auth=self.pair("Watch A")
    def tearDown(self):
        self.bridge.close();self.s.shutdown();self.s.server_close();self.tmp.cleanup()
    def req(self,path,data=None,auth=None,extra=None,raw=False):
        h={"Host":self.base};h.update(extra or {})
        if auth:h["Authorization"]="Bearer "+auth
        if data is not None:h["Content-Type"]="application/json"
        c=http.client.HTTPConnection("127.0.0.1",self.s.server_port,timeout=6)
        c.request("GET" if data is None else "POST",path,None if data is None else json.dumps(data,ensure_ascii=False).encode(),h)
        r=c.getresponse();b=r.read();code=r.status;c.close();return code,b if raw else json.loads(b)
    def pair(self,name):
        code=self.bridge.pair_code()
        status,p=self.req("/v1/pair",{"code":code,"label":name})
        self.assertEqual(status,200);return p["token"]
    def propose(self,k,p,auth=None):
        st,r=self.req("/v1/jobs",{"kind":k,"params":p},auth or self.auth)
        self.assertEqual(st,201,r);return r["job"]
    def runjob(self,j,auth=None):
        auth=auth or self.auth
        self.bridge.decide(j["id"],j["digest"],True)
        st,r=self.req("/v1/jobs/"+j["id"]+"/execute",{"digest":j["digest"]},auth)
        self.assertEqual(st,200,r)
        return self.wait(j,auth)
    def wait(self,j,auth=None):
        for _ in range(100):
            st,r=self.req("/v1/jobs/"+j["id"],auth=auth or self.auth);self.assertEqual(st,200)
            j2=r["job"]
            if j2["state"] not in ("pending","approved","running"):return j2
            time.sleep(.06)
        self.fail("job timeout")
    def test_terminal_actual_approval_and_replay(self):
        j=self.propose("terminal.run",{"argv":[sys.executable,"-c","from pathlib import Path; Path('made.txt').write_text('once'); print('RiOS actual process')"],"cwd":"samples","timeout":10})
        st,r=self.req("/v1/jobs/"+j["id"]+"/execute",{"digest":j["digest"]},self.auth)
        self.assertEqual(st,403);self.assertFalse((self.root/"samples"/"made.txt").exists())
        with self.assertRaises(Error):self.bridge.decide(j["id"],"0"*64,True)
        z=self.runjob(j);self.assertEqual(z["state"],"succeeded");self.assertEqual(z["result"]["exit_code"],0);self.assertIn("RiOS actual process",z["stdout"])
        f=self.root/"samples"/"made.txt";self.assertEqual(f.read_text(),"once");mtime=f.stat().st_mtime_ns
        self.req("/v1/jobs/"+j["id"]+"/execute",{"digest":j["digest"]},self.auth);self.assertEqual(f.stat().st_mtime_ns,mtime)
    def test_read_write_hash_and_traversal(self):
        st,r=self.req("/v1/jobs",{"kind":"workspace.read","params":{"path":"../etc/passwd"}},self.auth);self.assertEqual(st,400)
        j=self.propose("workspace.read",{"path":"samples/hello.txt"});r=self.runjob(j);self.assertEqual(r["result"]["text"],"hello world")
        j=self.propose("workspace.write",{"path":"samples/hello.txt","text":"updated","expected_sha256":r["result"]["sha256"]})
        (self.root/"samples"/"hello.txt").write_text("changed")
        z=self.runjob(j);self.assertEqual(z["error"],"file_changed");self.assertEqual((self.root/"samples"/"hello.txt").read_text(),"changed")
        j=self.propose("workspace.write",{"path":"samples/new.txt","text":"你好 RiOS","expected_sha256":None});self.assertEqual(self.runjob(j)["state"],"succeeded")
        self.assertEqual((self.root/"samples"/"new.txt").read_text(encoding="utf-8"),"你好 RiOS")
        j=self.propose("workspace.list",{"path":"samples"});self.assertEqual({x["name"] for x in self.runjob(j)["result"]["entries"]},{"hello.txt","new.txt"})
    def test_session_isolation_reject_and_revoke(self):
        other=self.pair("Watch B")
        j=self.propose("terminal.run",{"argv":[sys.executable,"-c","print('no')"],"cwd":".","timeout":5})
        self.assertEqual(self.req("/v1/jobs/"+j["id"],auth=other)[0],404)
        self.bridge.decide(j["id"],j["digest"],False)
        z=self.req("/v1/jobs/"+j["id"]+"/execute",{"digest":j["digest"]},self.auth)[1]["job"];self.assertEqual(z["state"],"rejected")
        self.assertEqual(self.req("/v1/disconnect",{},self.auth)[0],200);self.assertEqual(self.req("/v1/status",auth=self.auth)[0],401)
    def test_stop_and_timeout(self):
        j=self.propose("terminal.run",{"argv":[sys.executable,"-u","-c","import time; print('start');time.sleep(20)"],"cwd":".","timeout":30})
        self.bridge.decide(j["id"],j["digest"],True);self.req("/v1/jobs/"+j["id"]+"/execute",{"digest":j["digest"]},self.auth)
        time.sleep(.2);self.req("/v1/jobs/"+j["id"]+"/stop",{},self.auth)
        self.assertEqual(self.wait(j)["state"],"cancelled")
        j=self.propose("terminal.run",{"argv":[sys.executable,"-c","import time;time.sleep(3)"],"cwd":".","timeout":1});z=self.runjob(j);self.assertEqual(z["state"],"failed");self.assertEqual(z["error"],"terminal_timeout")
    def test_pair_code_one_use_cross_origin_host(self):
        code=self.bridge.pair_code()
        self.assertEqual(self.req("/v1/pair",{"code":code,"label":"Once"})[0],200)
        self.assertEqual(self.req("/v1/pair",{"code":code,"label":"Again"})[0],403)
        self.assertEqual(self.req("/v1/status",auth=self.auth,extra={"Origin":"https://evil.invalid"})[0],403)
        self.assertEqual(self.req("/v1/status",auth=self.auth,extra={"Host":"evil.invalid"})[0],403)
        self.assertEqual(self.req("/v1/jobs",{"kind":"android.screenshot","params":{}},self.auth)[0],403)
        self.assertEqual(self.req("/",raw=True)[0],200)
        self.assertEqual(self.req("/connect.js",raw=True)[0],200)
        with self.assertRaises(Error):server(self.bridge,"0.0.0.0",0)
        with self.assertRaises(Error):server(self.bridge,"192.168.1.4",0)
    def test_path_symlink_expiry_and_nonzero(self):
        try:(self.root/"escape").symlink_to(pathlib.Path(self.tmp.name).parent,target_is_directory=True)
        except OSError:pass
        else:self.assertEqual(self.req("/v1/jobs",{"kind":"workspace.list","params":{"path":"escape"}},self.auth)[0],400)
        j=self.propose("terminal.run",{"argv":[sys.executable,"-c","import sys;print('failure');sys.exit(7)"],"cwd":".","timeout":5});z=self.runjob(j);self.assertEqual(z["state"],"failed");self.assertEqual(z["result"]["exit_code"],7)
        j=self.propose("workspace.list",{"path":"."});self.bridge.jobs[j["id"]].created-=121
        self.assertEqual(self.req("/v1/jobs/"+j["id"],auth=self.auth)[1]["job"]["state"],"expired")
    def test_development_lease_explicit_remote_confirm(self):
        j=self.propose("terminal.run",{"argv":[sys.executable,"-c","print('remote developer')"],"cwd":".","timeout":5})
        endpoint="/v1/jobs/"+j["id"]
        self.assertEqual(self.req(endpoint+"/confirm",{"digest":j["digest"]},self.auth)[0],403)
        sid=self.req("/v1/status",auth=self.auth)[1]["session"]
        self.bridge.dev_lease(sid,5)
        self.assertEqual(self.req(endpoint+"/confirm",{"digest":"0"*64},self.auth)[0],409)
        self.assertEqual(self.req(endpoint+"/confirm",{"digest":j["digest"]},self.auth)[0],200)
        self.assertEqual(self.req(endpoint+"/execute",{"digest":j["digest"]},self.auth)[0],200)
        self.assertIn("remote developer",self.wait(j)["stdout"])
        j=self.propose("workspace.list",{"path":"."});self.req("/v1/jobs/"+j["id"]+"/confirm",{"digest":j["digest"]},self.auth)
        self.bridge.dev_lease(sid,0)
        z=self.req("/v1/jobs/"+j["id"]+"/execute",{"digest":j["digest"]},self.auth)[1]["job"]
        self.assertEqual(z["state"],"cancelled")
    def test_adb_fixed_executor_fixture(self):
        if os.name=="nt":self.skipTest("POSIX executable fixture")
        import struct,zlib
        sig=b"\x89PNG\r\n\x1a\n"
        def chunk(t,data):return struct.pack(">I",len(data))+t+data+struct.pack(">I",zlib.crc32(t+data)&0xffffffff)
        raw=sig+chunk(b"IHDR",struct.pack(">IIBBBBB",16,12,8,2,0,0,0))+chunk(b"IDAT",zlib.compress((b"\x00"+b"\xff\x00\x00"*16)*12))+chunk(b"IEND",b"")
        script=self.root/"fake-adb";log=self.root/"adblog"
        script.write_text("#!"+sys.executable+"\nimport sys, pathlib\na=sys.argv[1:]\nassert a[:2]==['-s','USB-123']\nif a[2:]==['get-state']:print('device')\nelif a[2:]==['exec-out','screencap','-p']:sys.stdout.buffer.write(bytes.fromhex("+repr(raw.hex())+"))\nelif a[2:]==['shell','input','tap','4','5']:pathlib.Path("+repr(str(log))+").write_text('tap')\nelse:sys.exit(99)\n")
        script.chmod(0o700);self.bridge.adb=str(script);self.bridge.serial="USB-123"
        j=self.propose("android.screenshot",{});z=self.runjob(j)
        self.assertEqual(z["state"],"succeeded");self.assertEqual(z["result"]["width"],16);self.assertEqual(self.req("/v1/jobs/"+j["id"]+"/image",auth=self.auth,raw=True)[1],raw)
        self.assertEqual(self.req("/v1/jobs",{"kind":"android.tap","params":{"screenshot_id":j["id"],"x":99,"y":5}},self.auth)[0],400)
        tap=self.propose("android.tap",{"screenshot_id":j["id"],"x":4,"y":5});self.assertFalse(log.exists())
        sid=self.req("/v1/status",auth=self.auth)[1]["session"];self.bridge.dev_lease(sid,5)
        self.assertEqual(self.req("/v1/jobs/"+tap["id"]+"/confirm",{"digest":tap["digest"]},self.auth)[0],403)
        self.assertEqual(self.runjob(tap)["state"],"succeeded");self.assertEqual(log.read_text(),"tap")
        self.assertEqual(self.req("/v1/jobs",{"kind":"android.tap","params":{"screenshot_id":j["id"],"x":4,"y":5}},self.auth)[0],409)
    def test_tls_verified_client(self):
        import shutil,subprocess
        exe=shutil.which("openssl")
        if not exe:self.skipTest("openssl unavailable")
        cert=self.root/"cert.pem";key=self.root/"key.pem"
        subprocess.run([exe,"req","-x509","-newkey","rsa:2048","-nodes","-sha256","-days","1","-subj","/CN=127.0.0.1","-addext","subjectAltName=IP:127.0.0.1","-keyout",str(key),"-out",str(cert)],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL,check=True)
        s=server(self.bridge,port=0,cert=str(cert),key=str(key));th=threading.Thread(target=s.serve_forever,daemon=True);th.start()
        try:
            conn=http.client.HTTPSConnection("127.0.0.1",s.server_port,context=ssl.create_default_context(cafile=str(cert)),timeout=3)
            conn.request("GET","/v1/health");r=conn.getresponse();self.assertEqual(r.status,200);self.assertTrue(json.loads(r.read())["ok"]);conn.close()
            untrusted=http.client.HTTPSConnection("127.0.0.1",s.server_port,timeout=3)
            with self.assertRaises(ssl.SSLCertVerificationError):untrusted.request("GET","/v1/health")
            untrusted.close()
        finally:s.shutdown();s.server_close()
    def test_no_secret_environment(self):
        os.environ["DEEPSEEK_API_KEY"]="TEST_SHOULD_NOT_APPEAR"
        try:
            j=self.propose("terminal.run",{"argv":[sys.executable,"-c","import os;print(os.getenv('DEEPSEEK_API_KEY','not provided'))"],"cwd":".","timeout":5})
            z=self.runjob(j);self.assertIn("not provided",z["stdout"]);self.assertNotIn("TEST_SHOULD_NOT_APPEAR",z["stdout"])
        finally:os.environ.pop("DEEPSEEK_API_KEY",None)

    def test_concurrent_job_poll_during_streaming_terminal_run(self):
        j=self.propose("terminal.run",{"argv":[sys.executable,"-c","import sys,time;[sys.stdout.write('x'*200+chr(10)) or sys.stdout.flush() or time.sleep(0.005) for _ in range(40)]"],"cwd":".","timeout":5})
        errors=[]
        stop_poll=threading.Event()
        def poller():
            while not stop_poll.is_set():
                try:
                    c,_=self.req("/v1/jobs/"+j["id"],auth=self.auth)
                    if c!=200: errors.append(c)
                except Exception as exc:
                    errors.append(str(exc))
        t=threading.Thread(target=poller,daemon=True);t.start()
        try:
            z=self.runjob(j)
            self.assertEqual(z["state"],"succeeded")
            self.assertFalse(errors)
        finally:
            stop_poll.set();t.join(2)
if __name__=="__main__":unittest.main(verbosity=2)

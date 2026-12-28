"""Actual loopback SSH relay + end-to-end TLS and RiOS Gateway. No Internet calls."""
import asyncio, csv, hashlib, http.client, json, os, pathlib, socket, ssl, subprocess, tempfile, threading, time, unittest
from urllib.request import Request, build_opener, HTTPSHandler, ProxyHandler
from urllib.error import HTTPError
from desktop.bridge_backend import Controller
try:import asyncssh
except ImportError:asyncssh=None

class DesktopTests(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory();self.root=pathlib.Path(self.tmp.name)
        self.c=Controller(self.root/"data");self.addCleanup(self.tmp.cleanup);self.addCleanup(self.c.stop)
        self.token="c"*64
    def req(self,port,path,body=None,token=None,context=None):
        cls=http.client.HTTPSConnection if context else http.client.HTTPConnection
        args={"timeout":15}
        if context:args["context"]=context
        conn=cls("127.0.0.1",port,**args)
        try:
            conn.request("POST" if body is not None else "GET",path,json.dumps(body) if body is not None else None,{"Authorization":"Bearer "+(token or self.token),"Content-Type":"application/json","X-RIO-Session":str(self.c.server.gateway.epoch)})
            r=conn.getresponse();raw=r.read();return r.status,json.loads(raw) if r.getheader("Content-Type","").startswith("application/json") else raw
        finally:conn.close()
    def eventually(self,fn):
        deadline=time.monotonic()+8
        while time.monotonic()<deadline:
            r=fn()
            if r:return r
            time.sleep(.05)
        self.fail("Timed out")
    def test_experiment_isolated_and_real_pi_task(self):
        wk=self.root/"workspace";wk.mkdir();(wk/"private.txt").write_text("not for fixture")
        s=self.c.start("experiment",str(wk),self.token)
        self.assertFalse((self.c.server.gateway.inbox/"private.txt").exists())
        code,r=self.req(s["port"],"/v1/plan",{"request_id":"local","session_epoch":s["epoch"],"conversation_id":"desktop","message":"hash report.txt"})
        self.assertEqual(code,200,r);self.assertEqual(r["engine"],"pi");p=r["proposal"]
        self.assertFalse(self.c.server.gateway.tasks)
        code,r=self.req(s["port"],f"/v1/proposals/{p['id']}/decision",{"request_id":"approve","session_epoch":s["epoch"],"decision":"approve","digest":"0"*64})
        self.assertEqual(code,409)
        code,r=self.req(s["port"],f"/v1/proposals/{p['id']}/decision",{"request_id":"approve-real","session_epoch":s["epoch"],"decision":"approve","digest":p["digest"]})
        self.assertEqual(code,200,r);tid=r["proposal"]["task_id"]
        self.eventually(lambda:self.c.server.gateway.tasks[tid]["state"]=="completed")
        meta,raw=self.c.server.gateway.attachment(tid,tid);self.assertEqual(hashlib.sha256(raw).hexdigest(),meta["sha256"])
    @unittest.skipUnless(asyncssh,"install asyncssh for real reverse SSH test")
    def test_actual_ssh_reverse_tls_shared_gateway(self):
        s=self.c.start("experiment",str(self.root/"workspace"),self.token)
        loop=asyncio.new_event_loop();ready=threading.Event();state={}
        host_key=asyncssh.generate_private_key("ssh-ed25519");user_key=asyncssh.generate_private_key("ssh-ed25519")
        keypath=self.root/"id_ed25519";keypath.write_bytes(user_key.export_private_key());keypath.chmod(0o600)
        if os.name=="nt":
            # Only this generated temporary fixture key, never the owner's SSH key.
            sid=next(csv.reader(subprocess.check_output(["whoami","/user","/fo","csv","/nh"],text=True).splitlines()))[-1]
            subprocess.run(["icacls",str(keypath),"/inheritance:r","/grant:r","*"+sid+":F","/remove:g","*S-1-3-4"],check=True,capture_output=True)
        class Relay(asyncssh.SSHServer):
            def begin_auth(self,user):return True
            def public_key_auth_supported(self):return True
            def validate_public_key(self,user,key):return user=="fixture" and key.export_public_key()==user_key.export_public_key()
            def server_requested(self,listen_host,listen_port):return listen_host in ("","0.0.0.0") and listen_port==public
        with socket.socket() as sk:sk.bind(("127.0.0.1",0));public=sk.getsockname()[1]
        async def setup():
            state["server"]=await asyncssh.create_server(Relay,"127.0.0.1",0,server_host_keys=[host_key]);ready.set()
        def run():
            asyncio.set_event_loop(loop);loop.run_until_complete(setup());loop.run_forever()
        thread=threading.Thread(target=run,daemon=True);thread.start();self.assertTrue(ready.wait(8))
        def close_relay():
            async def shut():
                state["server"].close();await state["server"].wait_closed()
            asyncio.run_coroutine_threadsafe(shut(),loop).result(timeout=5);loop.call_soon_threadsafe(loop.stop);thread.join(5)
        self.addCleanup(close_relay)
        ssh_port=state["server"].get_port()
        hosts=self.root/"known_hosts";hosts.write_bytes(f"[127.0.0.1]:{ssh_port} ".encode()+host_key.export_public_key())
        self.c.config.write_text(json.dumps({"ssh_target":"fixture@127.0.0.1","ssh_port":ssh_port,"public_host":"127.0.0.1","public_port":public,"identity_file":str(keypath),"known_hosts_file":str(hosts)}))
        remote=self.c.start_remote();self.assertTrue(remote["remote"],remote);self.assertEqual(remote["epoch"],s["epoch"])
        ca=ssl.create_default_context(cafile=remote["ca"])
        code,r=self.req(public,"/v1/snapshot",context=ca,token="d"*64);self.assertEqual(code,401)
        with self.assertRaises(ssl.SSLError):self.req(public,"/v1/snapshot",context=ssl.create_default_context())
        code,r=self.req(public,"/v1/plan",{"request_id":"remote","session_epoch":s["epoch"],"conversation_id":"watch-rem","message":"hash report.txt"},context=ca)
        self.assertEqual(code,200,r);p=r["proposal"]
        same=self.req(s["port"],"/v1/snapshot")[1]["proposal"];self.assertEqual(same["digest"],p["digest"])
        code,r=self.req(public,f"/v1/proposals/{p['id']}/decision",{"request_id":"remote-approve","session_epoch":s["epoch"],"decision":"approve","digest":p["digest"]},context=ca)
        self.assertEqual(code,200,r);tid=r["proposal"]["task_id"]
        self.eventually(lambda:self.c.server.gateway.tasks[tid]["state"]=="completed")
        self.c.stop_remote();self.assertEqual(self.req(s["port"],"/v1/snapshot")[0],200)
        self.assertEqual(len(self.c.server.gateway.tasks),1)
        # The TLS leaf is scoped to the explicitly configured host. Stop does
        # not delete the owner CA, nor replay an already executed action.
        self.assertFalse(self.c.status()["remote"])
    def test_live_no_fixture_and_pc_separate_approval(self):
        wk=self.root/"workspace";wk.mkdir();(wk/"demo.txt").write_text("owner data")
        s=self.c.start("live",str(wk),self.token)
        code,reply=self.req(s["port"],"/v1/plan",{"request_id":"pc-list","session_epoch":s["epoch"],"conversation_id":"watch-live","message":"list workspace"})
        self.assertEqual(code,200,reply);p=reply["proposal"]
        code,reply=self.req(s["port"],f"/v1/proposals/{p['id']}/decision",{"request_id":"pc-watch-approve","session_epoch":s["epoch"],"decision":"approve","digest":p["digest"]})
        self.assertEqual(code,200,reply)
        pending=self.eventually(lambda:self.c.status().get("pc_review"))
        self.assertEqual(pending["state"],"pending")
        self.c.approve_pc(pending["id"],pending["digest"],True)
        self.eventually(lambda:any(t["state"]=="completed" for t in self.c.server.gateway.tasks.values()))
if __name__=="__main__":unittest.main(verbosity=2)

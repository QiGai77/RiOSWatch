"""Cross-module real HTTP smoke, using only disposable owner workspaces."""
import hashlib, json, secrets, tempfile, threading, time, unittest, io, zipfile
from pathlib import Path
from ..rio_gateway import serve
from .api import install as install_agent
from .client import Client

class CombinedTest(unittest.TestCase):
    def test_combined_agent_and_connect(self):
        try:
            from ..connect_v2 import install as install_connect
            from companion.connect.bridge import Bridge,server
            from companion.connect.gateway_client import ConnectClient
        except ImportError:self.skipTest("Connect v2 module not present in checkout")
        with tempfile.TemporaryDirectory() as tmp:
            root=Path(tmp);project=root/"project";project.mkdir()
            bridge=Bridge(project)
            peer=server(bridge,port=0)
            bt=threading.Thread(target=peer.serve_forever,daemon=True);bt.start()
            gateway=None;gt=None
            try:
                paired=ConnectClient.pair("http://127.0.0.1:"+str(peer.server_port),bridge.pair_code(),"Agent integration fixture")
                token=secrets.token_urlsafe(32)
                gateway=serve(root/"gateway",token,port=0)
                install_connect(gateway,paired)
                install_agent(gateway,search_key="")
                gt=threading.Thread(target=gateway.serve_forever,daemon=True);gt.start()
                c=Client("http://127.0.0.1:"+str(gateway.server_port),token)
                p=c.direct({"title":"Real artifact","steps":[{"op":"text","text":"RiOS combined fixture"},{"op":"emit","input":0,"name":"test.docx"}]})["proposal"]
                jid=c.decide(p["proposal_id"],p["digest"],"approve")["job_id"]
                op=c.post("/v1/connect/proposals",kind="terminal.run",params={"argv":["python3","-c","print('RIO actual')"],"cwd":".","timeout":5})["proposal"]
                self.assertFalse(bridge.jobs)
                approved=c.post(f"/v1/proposals/{op['id']}/decision",digest=op["digest"],decision="approve")["proposal"]
                ref=approved["companion_ref"];tid=approved["task_id"]
                self.assertEqual(approved["state"],"awaiting_operator")
                self.assertEqual(len(bridge.jobs),1)
                self.assertFalse(bridge.jobs[ref["id"]].stdout)
                bridge.decide(ref["id"],ref["digest"],True)
                deadline=time.monotonic()+8
                while time.monotonic()<deadline:
                    snap=c.request("/v1/snapshot")
                    tasks={t["id"]:t for t in snap["tasks"]}
                    if all(tasks.get(i,{}).get("state") in ("completed","failed","cancelled") for i in (jid,tid)):break
                    time.sleep(.05)
                self.assertEqual(tasks[jid]["state"],"completed");self.assertEqual(tasks[tid]["state"],"completed")
                doc,h=c.request(f"/v1/tasks/{jid}/attachments/{jid}",raw=True)
                with zipfile.ZipFile(io.BytesIO(doc)) as z:self.assertIn("RiOS combined fixture",z.read("word/document.xml").decode())
                self.assertEqual(hashlib.sha256(doc).hexdigest(),h["X-SHA256"])
                result,h=c.request(f"/v1/tasks/{tid}/attachments/{tid}",raw=True)
                self.assertEqual(hashlib.sha256(result).hexdigest(),h["X-SHA256"])
                r=json.loads(result);self.assertEqual(r["result"]["exit_code"],0);self.assertEqual(r["stdout"],"RIO actual\n")
            finally:
                if gateway is not None:
                    gateway.shutdown();gateway.server_close()
                    if gt:gt.join(2)
                bridge.close();peer.shutdown();peer.server_close();bt.join(2)
if __name__=="__main__":unittest.main()


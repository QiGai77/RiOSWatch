"""Real Pi SDK over RPC + a local OpenAI-compatible SSE endpoint.
No external provider, paid calls, credentials, or hardware.
"""
from concurrent.futures import ThreadPoolExecutor
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json, threading, time, unittest, shutil
from gateway import test_pi_bridge as pi_fixture
ROOT=pi_fixture.ROOT
until=pi_fixture.until

@unittest.skipUnless(shutil.which("node") and (ROOT/"node_modules/@earendil-works/pi-durable").exists(),"Pi runtime missing")
class ActualParallelAndModels(unittest.TestCase):
    def setUp(self):
        self.fixture=pi_fixture.ActualPiHTTP()
        self.fixture.setUp()
        self.addCleanup(self.fixture.tearDown)
        self.g=self.fixture.g
        self.plan=self.fixture.plan
        self.decide=self.fixture.decide
        self.call=self.fixture.call

    def test_two_scopes_queued_fifo_and_independent_text(self):
        (self.g.inbox/"other.txt").write_text("Second independent file")
        with ThreadPoolExecutor(max_workers=2) as pool:
            futures=[pool.submit(self.plan,"parallel-a","hash report.txt","scope-a"),
                     pool.submit(self.plan,"parallel-b","hash other.txt","scope-b")]
            results=[f.result() for f in futures]
        self.assertTrue(all(code==200 for code,_ in results),results)
        shown=[x["proposal"] for _,x in results if x["proposal"]]
        self.assertEqual(len(shown),1)
        first=shown[0]
        self.assertEqual(self.g.snapshot()["proposal"]["id"],first["id"])
        self.assertEqual(self.plan("independent-chat","hello independent","scope-c")[0],200)
        queued=[x for _,x in results if x.get("approval_queued")]
        self.assertEqual(len(queued),1)
        other=next(p for p in self.g.planner.proposals if p!=first["id"])
        hidden=self.g.planner.get(other,self.g.epoch)["proposal"]
        self.assertEqual(self.decide(hidden,"out-of-order")[0],409)
        self.assertEqual(len(self.g.tasks),0)
        self.assertEqual(self.decide(first,"first-pass")[0],200)
        second=until(lambda:self.g.snapshot()["proposal"])
        self.assertEqual(second["id"],other)
        self.assertEqual(self.decide(second,"second-reject","reject")[0],200)
        self.assertEqual(len(self.g.tasks),1)
        until(lambda:not self.fixture.provider.turns)

    def test_four_slots_and_cancelled_queued_gate_never_dispatches(self):
        # Four distinct real SDK sessions may park. A fifth is bounded until an
        # existing slot is released. Cancel the hidden item by its request ID.
        replies=[]
        for i in range(4):
            code,reply=self.plan(f"limit-{i}","hash report.txt",f"limit-scope-{i}")
            self.assertEqual(code,200,reply);replies.append(reply)
        self.assertEqual(sum(bool(r["proposal"]) for r in replies),1)
        self.assertEqual(self.plan("limit-extra","hello","limit-extra-scope")[0],409)
        self.assertEqual(self.g.planner.cancel({"request_id":"limit-1","session_epoch":self.g.epoch})["status"],"cancelled")
        self.assertEqual(self.plan("limit-new","hello","limit-extra-scope")[0],200)
        for i in (0,2,3):
            p=self.g.snapshot()["proposal"]
            self.assertEqual(self.g.planner.plan_ids[p["id"]],f"limit-{i}")
            self.assertEqual(self.decide(p,f"limit-reject-{i}","reject")[0],200)
        self.assertFalse(self.g.tasks)
        self.assertIsNone(self.g.snapshot()["proposal"])
        until(lambda:not self.fixture.provider.turns)

    def test_compatible_redirect_cannot_forward_credentials(self):
        attempts=[]
        class Endpoint(BaseHTTPRequestHandler):
            def log_message(self,*args):pass
            def do_POST(self):
                attempts.append((self.path,self.headers.get("Authorization")))
                self.rfile.read(int(self.headers["content-length"]))
                if self.path=="/v1/chat/completions":
                    self.send_response(307)
                    self.send_header("Location",f"http://127.0.0.1:{self.server.server_port}/unexpected")
                    self.end_headers()
                else:
                    self.send_response(500);self.end_headers()
        server=ThreadingHTTPServer(("127.0.0.1",0),Endpoint)
        t=threading.Thread(target=server.serve_forever,daemon=True);t.start()
        def close():server.shutdown();server.server_close();t.join()
        self.addCleanup(close)
        data={"request_id":"profile-redirect","session_epoch":self.g.epoch,"conversation_id":"watch-redirect",
              "message":f"model\nhttp://127.0.0.1:{server.server_port}/v1\nfixture-custom\nfixture-secret"}
        code,reply=self.call("/v1/watch/profile",data)
        self.assertEqual(code,400,reply)
        self.assertGreaterEqual(len(attempts),1)
        self.assertLessEqual(len(attempts),4)
        self.assertTrue(all(x==("/v1/chat/completions","Bearer fixture-secret") for x in attempts))
        self.assertNotIn("watch-redirect",self.g.planner.profiles)
        self.assertNotIn("fixture-secret",json.dumps(reply))
        count=len(attempts)
        self.assertEqual(self.call("/v1/watch/profile",data),(code,reply))
        self.assertEqual(len(attempts),count)

    def test_compatible_old_reset_does_not_remove_new_provider(self):
        attempts=[]
        class Provider(BaseHTTPRequestHandler):
            def log_message(self,*args):pass
            def do_POST(self):
                self.rfile.read(int(self.headers["content-length"]));attempts.append(self.path)
                self.send_response(200);self.send_header("Content-Type","text/event-stream");self.end_headers()
                for delta,finish in [({"role":"assistant"},None),({"content":"OK"},None),({},"stop")]:
                    chunk={"id":"profile-probe","object":"chat.completion.chunk","created":1,"model":"fixture-custom","choices":[{"index":0,"delta":delta,"finish_reason":finish}]}
                    self.wfile.write(("data: "+json.dumps(chunk)+"\n\n").encode())
                self.wfile.write(b"data: [DONE]\n\n")
        server=ThreadingHTTPServer(("127.0.0.1",0),Provider)
        thread=threading.Thread(target=server.serve_forever,daemon=True);thread.start()
        def close():server.shutdown();server.server_close();thread.join()
        self.addCleanup(close)
        reset={"request_id":"old-reset","session_epoch":self.g.epoch,"conversation_id":"watch-reset-replay","message":"reset"}
        receipt=self.call("/v1/watch/profile",reset);self.assertEqual(receipt[0],200)
        profile={**reset,"request_id":"new-model","message":f"model\nhttp://127.0.0.1:{server.server_port}/v1\nfixture-custom\nfixture-secret"}
        self.assertEqual(self.call("/v1/watch/profile",profile)[0],200)
        provider=self.g.planner.profiles[reset["conversation_id"]]["provider"];count=len(attempts)
        self.assertEqual(self.call("/v1/watch/profile",reset),receipt)
        self.assertIs(self.g.planner.profiles[reset["conversation_id"]].get("provider"),provider)
        self.assertIsNone(provider.rpc.process.poll())
        self.assertEqual(len(attempts),count)

    def test_compatible_profile_cancel_and_duplicate_during_real_probe(self):
        from unittest.mock import patch
        from gateway import pi_bridge
        entered=threading.Event();release=threading.Event();attempts=[];created=[]
        original=pi_bridge.compatible_provider
        def actual_provider(*args):
            p=original(*args);created.append(p);return p
        class Provider(BaseHTTPRequestHandler):
            def log_message(self,*args):pass
            def do_POST(self):
                self.rfile.read(int(self.headers["content-length"]));attempts.append(self.path)
                entered.set();release.wait(10)
                self.send_response(200);self.send_header("Content-Type","text/event-stream");self.end_headers()
                for delta,finish in [({"role":"assistant"},None),({"content":"OK"},None),({},"stop")]:
                    chunk={"id":"profile-probe","object":"chat.completion.chunk","created":1,"model":"fixture-custom","choices":[{"index":0,"delta":delta,"finish_reason":finish}]}
                    self.wfile.write(("data: "+json.dumps(chunk)+"\n\n").encode())
                self.wfile.write(b"data: [DONE]\n\n")
        server=ThreadingHTTPServer(("127.0.0.1",0),Provider)
        thread=threading.Thread(target=server.serve_forever,daemon=True);thread.start()
        def close():release.set();server.shutdown();server.server_close();thread.join()
        self.addCleanup(close)
        profile={"request_id":"pending-profile","session_epoch":self.g.epoch,"conversation_id":"watch-pending-profile",
                 "message":f"model\nhttp://127.0.0.1:{server.server_port}/v1\nfixture-custom\nfixture-secret"}
        with patch.object(pi_bridge,"compatible_provider",side_effect=actual_provider),ThreadPoolExecutor(max_workers=2) as pool:
            future=pool.submit(self.call,"/v1/watch/profile",profile)
            try:
                self.assertTrue(entered.wait(5))
                duplicate=self.call("/v1/watch/profile",profile)
                cancelled=self.call("/v1/plan/cancel",{"request_id":profile["request_id"],"session_epoch":self.g.epoch})
                self.assertEqual(self.call("/v1/snapshot")[0],200)
                self.assertFalse(future.done())
            finally:release.set()
            outcome=future.result(timeout=12)
        self.assertEqual((duplicate[0],duplicate[1].get("error"),cancelled[1]["status"],outcome[0],outcome[1].get("error"),
                          profile["conversation_id"] in self.g.planner.profiles),
                         (409,"request_in_progress","cancelled",409,"plan_cancelled",False))
        self.assertEqual(len(attempts),1)
        self.assertEqual(len(created),1)
        self.assertIsNotNone(created[0].rpc.process.poll())
        self.assertEqual(self.call("/v1/watch/profile",profile)[0],409)
        self.assertEqual(len(attempts),1)

    def test_compatible_real_sdk_stream_review_and_reset(self):
        captured=[]
        class Provider(BaseHTTPRequestHandler):
            def log_message(self,*args):pass
            def do_POST(self):
                d=json.loads(self.rfile.read(int(self.headers["content-length"])))
                captured.append((self.path,d,self.headers.get("Authorization")))
                last=d["messages"][-1]
                content=last.get("content") or ""
                if isinstance(content,list):content=" ".join(x.get("text","") for x in content)
                if last["role"]=="tool":
                    delta={"content":"Verified locally."};finish="stop"
                elif "hash report.txt" in content:
                    delta={"tool_calls":[{"index":0,"id":"call_local","type":"function","function":{"name":"rio_request_review","arguments":json.dumps({"action":"file.hash","target":"report.txt"})}}]};finish="tool_calls"
                else:delta={"content":"OK"};finish="stop"
                self.send_response(200);self.send_header("Content-Type","text/event-stream");self.end_headers()
                for part,reason in [({"role":"assistant"},None),(delta,None),({},finish)]:
                    chunk={"id":"chatcmpl-test","object":"chat.completion.chunk","created":1,"model":"fixture-custom","choices":[{"index":0,"delta":part,"finish_reason":reason}]}
                    self.wfile.write(("data: "+json.dumps(chunk)+"\n\n").encode())
                self.wfile.write(b"data: [DONE]\n\n")
        server=ThreadingHTTPServer(("127.0.0.1",0),Provider)
        t=threading.Thread(target=server.serve_forever,daemon=True);t.start()
        def close():server.shutdown();server.server_close();t.join()
        self.addCleanup(close)
        cid="watch-custom"
        profile={"request_id":"profile-custom","session_epoch":self.g.epoch,"conversation_id":cid,
            "message":f"model\nhttp://127.0.0.1:{server.server_port}/v1\nfixture-custom\nfixture-secret"}
        code,response=self.call("/v1/watch/profile",profile)
        self.assertEqual(code,200,response)
        self.assertNotIn("fixture-secret",json.dumps(response))
        summary=self.g.planner.watch_ui_summary()
        self.assertEqual(summary["model"],"fixture-custom")
        self.assertTrue(summary["provider_ready"])
        selected=self.g.planner.profiles[cid]["provider"]
        generation=self.g.planner.profiles[cid]["generation"]
        prefs={**profile,"request_id":"custom-prefs","message":"preferences\nOwner\nzh\nPersonal assistant\nConcise\nstella"}
        self.assertEqual(self.call("/v1/watch/profile",prefs)[0],200)
        self.assertIs(self.g.planner.profiles[cid]["provider"],selected)
        self.assertEqual(self.g.planner.profiles[cid]["generation"],generation)
        code,reply=self.plan("custom-chat","hello",cid)
        self.assertEqual(code,200,reply)
        self.assertEqual((reply["engine"],reply["model_provider"]),("pi","compatible"))
        code,reply=self.plan("custom-action","hash report.txt",cid)
        self.assertEqual(code,200,reply)
        self.assertEqual(reply["engine"],"pi");p=reply["proposal"]
        self.assertEqual(p["params"],{"name":"report.txt"});self.assertFalse(self.g.tasks)
        self.assertEqual(self.decide(p,"custom-wrong",digest="0"*64)[0],409)
        self.assertEqual(self.decide(p,"custom-ok")[0],200)
        provider=self.g.planner.profiles[cid]["provider"]
        until(lambda:not provider.turns)
        self.assertEqual(self.g.planner.pi_runs["custom-action"]["state"],"completed")
        self.assertTrue(all(path=="/v1/chat/completions" and auth=="Bearer fixture-secret" and d["model"]=="fixture-custom" for path,d,auth in captured))
        self.assertTrue(any(d.get("tools") and d["stream"] for _,d,_ in captured))
        self.assertEqual(self.call("/v1/watch/profile",{**profile,"request_id":"profile-reset","message":"reset"})[0],200)
        self.assertIsNotNone(provider.rpc.process.poll())
        reset_generation=self.g.planner.profiles[cid]["generation"]
        self.assertNotEqual(reset_generation,generation)
        self.assertEqual(self.call("/v1/watch/profile",{**prefs,"request_id":"reset-prefs"})[0],200)
        self.assertEqual(self.g.planner.profiles[cid]["generation"],reset_generation)
        self.assertEqual(self.plan("back-default","hello",cid)[1]["model_provider"],"fixture")
        self.assertEqual(self.g.planner.histories[cid][0]["content"],"hello")
        attempts=len(captured)
        self.assertEqual(self.call("/v1/watch/profile",profile),(200,response))
        self.assertNotIn("provider",self.g.planner.profiles[cid])
        self.assertEqual(len(captured),attempts)
        self.assertEqual(self.call("/v1/watch/profile",{**profile,"message":profile["message"].replace("fixture-secret","different-key")})[0],409)
        self.assertEqual(len(captured),attempts)
        entry=self.g.planner.requests.peek(profile["request_id"])
        self.assertNotIn("fixture-secret",repr(entry))
        self.assertNotIn(b"fixture-secret",self.g.planner.requests.path.read_bytes())

if __name__=="__main__":unittest.main()

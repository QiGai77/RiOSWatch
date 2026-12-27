"""Long-use and cancellation regressions, no API credentials or external I/O."""
import http.client
import json
import tempfile
import threading
import time
import unittest
from pathlib import Path
from gateway.rio_gateway import APIError, Gateway, MAX_TASKS, MAX_REQUESTS, serve
from gateway.agent_planner import MAX_PLANS, MAX_PROPOSALS
from gateway.agent_v2.engine import Engine
from gateway.phone_link import PhoneLink, SESSION_TTL, HEARTBEAT_TTL, ABSOLUTE_TTL

class Fixture:
    endpoint="fixture-no-network"
    available=True
    def __init__(self,result=None):self.result=result or {"text":"ok"};self.calls=0
    def choose(self,messages):
        self.calls+=1
        return self.result
    def chat(self,messages):
        self.calls+=1
        return "ok"

class LongUseTests(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory()
        self.provider=Fixture()
        self.g=Gateway(self.tmp.name,"test-only-local-token-xxxxxxxx",provider=self.provider,step_delay=0,planner_provider=self.provider)
        self.p=self.g.planner
    def tearDown(self):
        end=time.monotonic()+3
        while self.g.live_workers and time.monotonic()<end:time.sleep(.01)
        self.g.watch.close();self.tmp.cleanup()
    def body(self,rid,msg="hello",cid="stable"):
        return {"request_id":rid,"message":msg,"conversation_id":cid,"session_epoch":self.g.epoch}
    def code(self,code,fn):
        with self.assertRaises(APIError) as ctx:fn()
        self.assertEqual(ctx.exception.code,code)
    def test_plans_and_conversation_lru(self):
        for i in range(MAX_PLANS+12):
            self.assertEqual(self.p.plan(self.body(f"m{i}",cid=f"session-{i}"))["text"],"ok")
        self.assertLessEqual(len(self.p.histories),16)
        calls=self.provider.calls
        self.code("replay_expired",lambda:self.p.plan(self.body("m0",cid="session-0")))
        self.code("request_conflict",lambda:self.p.plan(self.body("m0",msg="different",cid="session-0")))
        self.assertEqual(self.provider.calls,calls)
        self.assertEqual(self.p.plan(self.body(f"m{MAX_PLANS+11}",cid=f"session-{MAX_PLANS+11}"))["text"],"ok")
        self.assertEqual(self.provider.calls,calls)
    def test_terminal_proposals_archive_and_do_not_reapprove(self):
        self.provider.result={"tool":"gateway_generate","args":{"name":"test.txt","steps":1}}
        first=None
        for i in range(MAX_PROPOSALS+5):
            p=self.p.plan(self.body(f"plan-{i}","generate test.txt"))["proposal"]
            first=first or p
            self.p.decide(p["id"],{"request_id":f"decision-{i}","session_epoch":self.g.epoch,"digest":p["digest"],"decision":"reject"})
        self.assertLessEqual(len(self.p.proposals),MAX_PROPOSALS)
        self.assertEqual(self.p.get(first["id"],self.g.epoch)["proposal"]["state"],"rejected")
        self.code("proposal_not_found",lambda:self.p.decide(first["id"],{"request_id":"old-new","session_epoch":self.g.epoch,"digest":first["digest"],"decision":"approve"}))
        self.assertFalse(self.g.tasks)
    def test_cancel_before_during_and_after_remote_proposal(self):
        self.assertEqual(self.p.cancel({"request_id":"before","session_epoch":self.g.epoch})["status"],"cancelled")
        self.code("plan_cancelled",lambda:self.p.plan(self.body("before")))
        self.assertEqual(self.provider.calls,0)
        entered=threading.Event();release=threading.Event()
        class Slow(Fixture):
            def choose(self,messages):
                entered.set()
                if not release.wait(3):raise TimeoutError
                return {"tool":"gateway_generate","args":{"name":"test.txt","steps":1}}
        self.p.provider=Slow();out=[]
        def run():
            try:out.append(self.p.plan(self.body("inflight","generate test.txt")))
            except APIError as e:out.append(e.code)
        th=threading.Thread(target=run);th.start()
        self.assertTrue(entered.wait(2))
        try:self.assertEqual(self.p.cancel({"request_id":"inflight","session_epoch":self.g.epoch})["status"],"cancelled")
        finally:release.set();th.join()
        self.assertEqual(out,["plan_cancelled"])
        self.assertEqual(self.p.snapshot(),[])
        self.assertEqual(self.p.histories["stable"],[])
        self.provider.result={"tool":"gateway_generate","args":{"name":"test.txt","steps":1}}
        self.p.provider=self.provider
        proposal=self.p.plan(self.body("late","generate test.txt"))["proposal"]
        self.p.cancel({"request_id":"late","session_epoch":self.g.epoch})
        self.assertEqual(self.p.get(proposal["id"],self.g.epoch)["proposal"]["state"],"cancelled")
        self.code("proposal_not_pending",lambda:self.p.decide(proposal["id"],{"request_id":"stale-approval","session_epoch":self.g.epoch,"digest":proposal["digest"],"decision":"approve"}))
        self.assertFalse(self.g.tasks)
    def test_cancel_http_checks_owner_and_exact_epoch(self):
        server=serve(Path(self.tmp.name)/"http","test-only-local-token-yyyyyyyy",port=0,planner_provider=self.provider)
        th=threading.Thread(target=server.serve_forever,daemon=True);th.start()
        epoch=server.gateway.epoch
        def post(path,data,token="test-only-local-token-yyyyyyyy",session=epoch):
            c=http.client.HTTPConnection("127.0.0.1",server.server_port,timeout=2)
            try:
                c.request("POST",path,json.dumps(data),{"Authorization":"Bearer "+token,"Content-Type":"application/json","X-RIO-Session":str(session)})
                r=c.getresponse();return r.status,json.loads(r.read())
            finally:c.close()
        try:
            cancel={"request_id":"early","session_epoch":epoch}
            self.assertEqual(post("/v1/plan/cancel",cancel,"wrong")[0],401)
            self.assertEqual(post("/v1/plan/cancel",cancel,session=0)[0],409)
            self.assertEqual(post("/v1/plan/cancel",cancel)[1]["status"],"cancelled")
            self.assertEqual(post("/v1/plan",{**cancel,"message":"never submit"})[1]["error"],"plan_cancelled")
            self.assertEqual(self.provider.calls,0)
        finally:server.shutdown();server.server_close();th.join()

    def test_archive_old_tasks_and_attachments(self):
        for i in range(MAX_TASKS+5):
            tid=self.g.submit({"request_id":f"file-{i}","kind":"generate","name":"a.txt","steps":1})["task_id"]
            deadline=time.monotonic()+2
            while tid in self.g.live_workers and time.monotonic()<deadline:time.sleep(.002)
            self.assertEqual(self.g.task_record(tid)["state"],"completed")
        self.assertLessEqual(len(self.g.tasks),MAX_TASKS)
        self.assertNotIn(1,self.g.tasks)
        self.assertEqual(self.g.task_record(1)["state"],"completed")
        self.assertIn(b"RiOS task 00000001",self.g.attachment(1,1)[1])
        self.assertEqual(self.g.submit({"request_id":"file-0","kind":"generate","name":"a.txt","steps":1})["task_id"],1)
        self.code("request_conflict",lambda:self.g.submit({"request_id":"file-0","kind":"generate","name":"b.txt","steps":1}))
    def test_gateway_chat_archive_replay(self):
        for i in range(MAX_REQUESTS+5):
            self.g.chat({"request_id":f"chat-{i}","message":"hello","conversation_id":f"c-{i}"})
        self.assertLessEqual(len(self.g.conversations),16)
        calls=self.provider.calls
        self.code("replay_expired",lambda:self.g.chat({"request_id":"chat-0","message":"hello","conversation_id":"c-0"}))
        self.assertEqual(self.provider.calls,calls)
    def test_v2_proposals_and_jobs_past_quota(self):
        e=Engine(self.g,model=self.provider)
        workflow={"title":"draft","steps":[{"op":"text","text":"fixture"},{"op":"emit","input":0,"name":"a.txt"}]}
        first=None
        for i in range(MAX_TASKS+5):
            response=e.propose({"request_id":f"v2-plan-{i}","session_epoch":self.g.epoch,"workflow":workflow})
            p=response["proposal"];first=first or p
            tid=e.approve({"request_id":f"v2-approve-{i}","session_epoch":self.g.epoch,"proposal_id":p["proposal_id"],"digest":p["digest"],"decision":"approve"})["job_id"]
            deadline=time.monotonic()+2
            while tid in self.g.live_workers and time.monotonic()<deadline:time.sleep(.002)
            self.assertEqual(e.status(tid)["task"]["state"],"completed")
        self.assertNotIn(1,e.jobs)
        self.assertEqual(e.status(1)["task"]["state"],"completed")
        self.assertEqual(e.status(1)["results"],["fixture"])
        self.assertEqual(e.proposal(first["proposal_id"])["state"],"approved")
        self.code("proposal_not_pending",lambda:e.approve({"request_id":"v2-old","session_epoch":self.g.epoch,"proposal_id":first["proposal_id"],"digest":first["digest"],"decision":"approve"}))
    def test_v2_request_replay_survives_cache_eviction(self):
        from gateway.agent_v2.engine import MAX_REQUESTS as V2_REQUESTS
        e=Engine(self.g,model=self.provider)
        workflow={"title":"draft","steps":[{"op":"text","text":"fixture"},{"op":"emit","input":0,"name":"a.txt"}]}
        first={"request_id":"v2-request-0","session_epoch":self.g.epoch,"workflow":workflow}
        for i in range(V2_REQUESTS//2+5):
            p=e.propose({**first,"request_id":f"v2-request-{i}"})["proposal"]
            e.approve({"request_id":f"v2-reject-{i}","session_epoch":self.g.epoch,"proposal_id":p["proposal_id"],"digest":p["digest"],"decision":"reject"})
        self.code("replay_expired",lambda:e.propose(first))
        self.code("request_conflict",lambda:e.propose({**first,"workflow":{**workflow,"title":"changed"}}))
        self.assertFalse(self.g.tasks)

    def test_task_documents_reopen_after_lru(self):
        from services.document_preview.gateway_routes import DocumentRoutes
        (self.g.inbox/"small.txt").write_text("fixture",encoding="utf-8")
        routes=DocumentRoutes(self.g)
        try:
            first=None
            for i in range(12):
                tid=self.g.submit({"request_id":f"doc-{i}","kind":"hash","name":"small.txt"})["task_id"]
                deadline=time.monotonic()+2
                while tid in self.g.live_workers and time.monotonic()<deadline:time.sleep(.002)
                m=routes.task_manifest(tid,tid);first=first or m
            self.assertEqual(len(routes.tasks.rows),8)
            self.assertNotIn((1,1),routes.tasks.rows)
            self.assertEqual(routes.task_manifest(1,1)["sha256"],first["sha256"])
            self.assertEqual(len(routes.tasks.rows),8)
        finally:routes.close()

    def test_phone_renewal_scope_and_absolute_cap(self):
        clock=[100.0]
        link=PhoneLink("x"*32,clock=lambda:clock[0])
        cfg={"packages":[],"media_package":None,"media_details":False,"call_state":False,"call_control":False}
        old=link.pair("x"*32,cfg)
        self.code("phone_renewal_not_authorized",lambda:link.renew(old["token"],old["session"]))
        link.revoke();a=link.issue_pair_code();b=link.issue_pair_code()
        self.code("phone_pair_denied",lambda:link.pair(a["pair_token"],cfg))
        grant=link.pair(b["pair_token"],{**cfg,"renewable":True})
        token,sid=grant["token"],grant["session"]
        self.assertEqual(grant["absolute_expires_in"],ABSOLUTE_TTL)
        self.code("phone_already_connected",link.issue_pair_code)
        for i in range(1,ABSOLUTE_TTL//20):
            clock[0]+=20;link.event(token,sid,{"kind":"heartbeat"});r=link.renew(token,sid)
            self.assertLessEqual(r["expires_in"],SESSION_TTL)
            self.assertLessEqual(r["expires_in"],r["absolute_expires_in"])
        clock[0]+=20
        self.code("phone_unauthorized",lambda:link.renew(token,sid))
        # Explicit owner must reissue setup; no implicit reconnect after revoke.
        self.code("phone_pair_expired",lambda:link.pair(b["pair_token"],cfg))

if __name__=="__main__":unittest.main()

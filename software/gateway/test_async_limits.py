"""Real gateway async orchestration safety: bounded status cache and cancellation."""
import threading,time,tempfile,unittest,http.client,json
from unittest.mock import patch
from gateway.rio_gateway import serve,Provider,APIError
from gateway import agent_planner

class AsyncLimits(unittest.TestCase):
    def setUp(self):
        self.root=tempfile.TemporaryDirectory()
        self.server=serve(self.root.name,"test-only-local-token-xxxxxxxx",0,provider=Provider())
        self.g=self.server.gateway
        self.p=self.g.planner
    def tearDown(self):
        self.server.server_close();self.root.cleanup()
    def msg(self,i,text="现在几点"):
        return {"request_id":"test-"+str(i),"session_epoch":self.g.epoch,"message":text,"conversation_id":"test-chat-"+str(i)}
    def test_fast_path_async_cache_bounded_and_idempotent(self):
        with patch.object(agent_planner,"MAX_PLANS",3):
            for i in range(12):
                r=self.p.plan_async(self.msg(i))
                self.assertEqual(r["status"],"completed")
                self.assertEqual(r["result"]["fast_path"],"current_time")
                self.assertLessEqual(len(self.p.async_plans),3)
            self.assertEqual(self.p.plan_async(self.msg(11))["status"],"completed")
            with self.assertRaises(APIError) as err:self.p.plan_async_status("test-0",self.g.epoch)
            self.assertEqual(err.exception.status,404)
    def test_full_accepted_queue_fails_closed(self):
        gate=threading.Event()
        class Fixture: endpoint="local-fixture"
        self.p.provider=Fixture()
        real_plan=self.p.plan
        self.p.plan=lambda data:(gate.wait(5) and {"ok":True,"text":"done","proposal":None})
        try:
            with patch.object(agent_planner,"MAX_PLANS",3):
                for i in range(3):self.assertEqual(self.p.plan_async(self.msg(i,"slow"))["status"],"accepted")
                with self.assertRaises(APIError) as err:self.p.plan_async(self.msg(4,"slow"))
                self.assertEqual((err.exception.status,err.exception.code),(429,"async_plan_limit"))
                self.assertEqual(len(self.p.async_plans),3)
        finally:
            gate.set()
            until=time.monotonic()+5
            while time.monotonic()<until and any(e["status"]=="accepted" for e in self.p.async_plans.values()):time.sleep(.01)
            self.p.plan=real_plan
    def test_cancel_pending_provider_never_publishes_late_success(self):
        began=threading.Event();release=threading.Event()
        class SlowProvider:
            endpoint="local-fixture"
            def choose(self,messages):
                began.set();release.wait(5);return {"text":"late result"}
        self.p.provider=SlowProvider()
        self.assertEqual(self.p.plan_async(self.msg(1,"slow"))["status"],"accepted")
        try:
            self.assertTrue(began.wait(3))
            self.assertEqual(self.p.cancel({"request_id":"test-1","session_epoch":self.g.epoch})["status"],"cancelled")
            self.assertEqual(self.p.plan_async_status("test-1",self.g.epoch)["status"],"cancelled")
        finally:release.set()
        until=time.monotonic()+4
        while time.monotonic()<until and self.p.busy:time.sleep(.02)
        self.assertEqual(self.p.plan_async_status("test-1",self.g.epoch)["status"],"cancelled")
        self.assertFalse(any(n.get("id")=="plan-test-1" for n in self.g.watch.notifications.snapshot()["items"]))
        self.assertFalse(self.g.tasks)
    def wait_async(self,rid):
        until=time.monotonic()+4
        while time.monotonic()<until:
            result=self.p.plan_async_status(rid,self.g.epoch)
            if result["status"]!="accepted":return result
            time.sleep(.01)
        self.fail("async plan did not finish")

    def test_async_cancel_after_proposal_real_http(self):
        class Fixture:
            endpoint="local-fixture"
            def choose(self,messages):
                return {"tool":"gateway_generate","args":{"name":"audit.txt","steps":1}}
        self.p.provider=Fixture()
        th=threading.Thread(target=self.server.serve_forever,daemon=True);th.start()
        def call(method,path,data=None):
            c=http.client.HTTPConnection("127.0.0.1",self.server.server_port,timeout=3)
            try:
                c.request(method,path,None if data is None else json.dumps(data),
                          {"Authorization":"Bearer test-only-local-token-xxxxxxxx",
                           "X-RIO-Session":str(self.g.epoch),"Content-Type":"application/json"})
                r=c.getresponse();return r.status,json.loads(r.read())
            finally:c.close()
        try:
            body=self.msg(2,"Generate audit.txt")
            self.assertIn(call("POST","/v1/plan/async",body)[0],(200,202))
            result=self.wait_async("test-2")
            proposal=result["result"]["proposal"];pid=proposal["id"]
            self.assertEqual(proposal["state"],"pending")
            self.assertEqual(call("POST","/v1/plan/cancel",{"request_id":"test-2","session_epoch":self.g.epoch})[1]["status"],"cancelled")
            status,poll=call("GET","/v1/plan/async/test-2")
            self.assertEqual((status,poll["status"],poll["result"]),(200,"cancelled",None))
            self.assertEqual(call("POST","/v1/plan/async",body)[1],poll)
            self.assertEqual(self.p.get(pid,self.g.epoch)["proposal"]["state"],"cancelled")
            self.assertFalse(self.g.tasks)
            notices=self.g.watch.notifications.snapshot()["items"]
            self.assertFalse(any(n["id"]=="plan-test-2" and not n["read"] for n in notices))
        finally:self.server.shutdown();th.join(3)

    def test_async_poll_projects_decision_not_cached_pending(self):
        class Fixture:
            endpoint="local-fixture"
            def choose(self,messages):
                return {"tool":"gateway_generate","args":{"name":"audit.txt","steps":1}}
        self.p.provider=Fixture()
        body=self.msg(3,"Generate audit.txt");self.p.plan_async(body)
        p=self.wait_async("test-3")["result"]["proposal"]
        self.p.decide(p["id"],{"request_id":"reject","session_epoch":self.g.epoch,"digest":p["digest"],"decision":"reject"})
        self.assertEqual(self.p.plan_async_status("test-3",self.g.epoch)["result"]["proposal"]["state"],"rejected")
        self.assertEqual(self.p.plan_async(body)["result"]["proposal"]["state"],"rejected")
        self.assertFalse(self.g.tasks)

    def test_fast_mutation_cancel_commit_linearization(self):
        # A cancel that wins before local mutation cannot create a reminder.
        early=self.msg(4,"remind me in 1 min to isolated early")
        self.assertEqual(self.p.cancel({"request_id":early["request_id"],"session_epoch":self.g.epoch})["status"],"cancelled")
        with self.assertRaises(APIError) as err:self.p.plan(early)
        self.assertEqual(err.exception.code,"plan_cancelled")
        self.assertFalse(self.g.personal.reminders.list())
        # A cancel racing with a committing mutation must wait for its result,
        # not report success while the reminder still gets created.
        began=threading.Event();release=threading.Event();cancel_entered=threading.Event();cancel_done=threading.Event()
        real=agent_planner.execute_fast_path;out=[];cancel=[]
        def slow(*args,**kwargs):began.set();release.wait(3);return real(*args,**kwargs)
        body=self.msg(5,"remind me in 1 min to isolated late")
        def cancel_call():
            cancel_entered.set()
            cancel.append(self.p.cancel({"request_id":"test-5","session_epoch":self.g.epoch}))
            cancel_done.set()
        with patch.object(agent_planner,"execute_fast_path",slow):
            worker=threading.Thread(target=lambda:out.append(self.p.plan(body)),daemon=True);worker.start()
            self.assertTrue(began.wait(2))
            canceller=threading.Thread(target=cancel_call,daemon=True);canceller.start()
            try:
                self.assertTrue(cancel_entered.wait(1))
                self.assertFalse(cancel_done.wait(.15),"cancel acknowledged before the local commit")
            finally:release.set();worker.join(3);canceller.join(3)
        self.assertEqual(cancel[0]["status"],"completed")
        self.assertTrue(out[0]["ok"])
        self.assertEqual(len(self.g.personal.reminders.list()),1)
        self.assertEqual(self.p.plan(body),out[0])
        self.assertEqual(len(self.g.personal.reminders.list()),1)

    def test_failed_provider_cancel_reports_local_fence(self):
        began=threading.Event();release=threading.Event()
        class Broken:
            endpoint="local-fixture"
            def choose(self,messages):began.set();release.wait(3);return {"text":"late"}
            def cancel_request(self,rid):raise OSError("disconnected fixture")
        self.p.provider=Broken();self.p.plan_async(self.msg(6,"slow provider"))
        try:
            self.assertTrue(began.wait(2))
            response=self.p.cancel({"request_id":"test-6","session_epoch":self.g.epoch})
            self.assertEqual(response,{"ok":True,"status":"cancelled","provider_cancel":"unconfirmed"})
            self.assertNotIn("test-6",self.p.active_providers)
        finally:release.set()
        until=time.monotonic()+3
        while self.p.busy and time.monotonic()<until:time.sleep(.01)
        self.assertFalse(self.p.busy)
        self.assertEqual(self.p.plan_async_status("test-6",self.g.epoch)["status"],"cancelled")
        self.assertFalse(self.g.tasks)

    def test_long_request_ids_have_distinct_completion_notices(self):
        class Fixture:
            endpoint="local-fixture"
            def choose(self,messages):return {"text":messages[-1]["content"]}
        self.p.provider=Fixture()
        ids=["watch-"+("x"*24)+str(i) for i in range(2)]
        for i,rid in enumerate(ids):
            self.p.plan_async({"request_id":rid,"session_epoch":self.g.epoch,"message":"fixture "+str(i)})
            self.wait_async(rid)
        items=self.g.watch.notifications.snapshot()["items"]
        self.assertEqual({n["id"] for n in items},{self.p._plan_notice_id(rid) for rid in ids})
if __name__=="__main__":unittest.main()

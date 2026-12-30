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
    def test_pending_approval_retained_under_async_cache_pressure(self):
        class Fixture:
            endpoint="local-fixture"
            def choose(self,messages):
                return {"tool":"gateway_generate","args":{"name":"audit.txt","steps":1}}
        self.p.provider=Fixture()
        with patch.object(agent_planner,"MAX_PLANS",3):
            self.p.plan_async(self.msg(0,"Generate audit.txt"))
            r=self.wait_async("test-0")
            self.assertEqual(r["result"]["proposal"]["state"],"pending")
            for i in range(1,5):self.p.plan_async(self.msg(i))
            self.assertEqual(self.p.plan_async_status("test-0",self.g.epoch)["result"]["proposal"]["state"],"pending")
            self.assertLessEqual(len(self.p.async_plans),3)
            self.assertFalse(self.g.tasks)

    def test_full_pending_approval_cache_fails_closed_then_releases_slot(self):
        class Fixture:
            endpoint="local-fixture"
            def choose(self,messages):
                return {"tool":"gateway_generate","args":{"name":"audit.txt","steps":1}}
        self.p.provider=Fixture()
        with patch.object(agent_planner,"MAX_PLANS",2):
            self.p.plan_async(self.msg(0,"Generate audit.txt"))
            first=self.wait_async("test-0")["result"]["proposal"]
            self.p.plan_async(self.msg(1,"Generate audit.txt"))
            self.wait_async("test-1")
            with self.assertRaises(APIError) as err:self.p.plan_async(self.msg(2))
            self.assertEqual((err.exception.status,err.exception.code),(429,"async_plan_limit"))
            self.p.decide(first["id"],{"request_id":"reject-capacity","session_epoch":self.g.epoch,"digest":first["digest"],"decision":"reject"})
            self.assertEqual(self.p.plan_async(self.msg(2))["status"],"completed")
            retained=self.p.plan_async_status("test-1",self.g.epoch)
            self.assertTrue(retained["result"]["approval_queued"])
            pid=next(pid for pid,source in self.p.plan_ids.items() if source=="test-1")
            self.assertEqual(self.p.get(pid,self.g.epoch)["proposal"]["state"],"pending")

    def test_evicted_async_identity_cannot_rebind_or_replay(self):
        if hasattr(self.p,"async_requests"):self.p.async_requests.capacity=2
        with patch.object(agent_planner,"MAX_PLANS",2):
            original=self.msg(0)
            self.p.plan_async(original)
            for i in range(1,4):self.p.plan_async(self.msg(i))
            for body,code in [(self.msg(0,"现在几点？"),"request_conflict"),(original,"replay_expired")]:
                with self.assertRaises(APIError) as err:self.p.plan_async(body)
                self.assertEqual((err.exception.status,err.exception.code),(409,code))
            self.assertNotIn("test-0",self.p.async_plans)

    def test_cancel_tombstone_survives_cache_eviction_and_late_result(self):
        started=threading.Event();release=threading.Event()
        class Slow:
            endpoint="local-fixture"
            def choose(self,messages):
                started.set();release.wait(5);return {"text":"late result"}
        self.p.provider=Slow()
        body=self.msg(0,"slow")
        if hasattr(self.p,"async_requests"):self.p.async_requests.capacity=2
        with patch.object(agent_planner,"MAX_PLANS",2):
            self.p.plan_async(body)
            try:
                self.assertTrue(started.wait(3))
                self.assertEqual(self.p.cancel({"request_id":"test-0","session_epoch":self.g.epoch})["status"],"cancelled")
                for i in range(1,4):self.p.plan_async(self.msg(i))
                self.assertNotIn("test-0",self.p.async_plans)
                self.assertEqual(self.p.plan_async_status("test-0",self.g.epoch)["status"],"cancelled")
                self.assertEqual(self.p.plan_async(body)["status"],"cancelled")
                with self.assertRaises(APIError) as err:self.p.plan_async(self.msg(0,"other"))
                self.assertEqual(err.exception.code,"request_conflict")
            finally:
                release.set()
                until=time.monotonic()+4
                while self.p.busy and time.monotonic()<until:time.sleep(.01)
            self.assertEqual(self.p.plan_async_status("test-0",self.g.epoch)["status"],"cancelled")
            self.assertFalse(any(n["id"]=="plan-test-0" for n in self.g.watch.notifications.snapshot()["items"]))
            self.assertFalse(self.g.tasks)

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
        cancel_entered=threading.Event();cancel_release=threading.Event();cancel_calls=[]
        class Broken:
            endpoint="local-fixture"
            def choose(self,messages):began.set();release.wait(3);return {"text":"late"}
            def cancel_request(self,rid):
                cancel_calls.append(rid);cancel_entered.set();cancel_release.wait(3)
                raise OSError("disconnected fixture")
        self.p.requests.capacity=1
        self.p.provider=Broken();self.p.plan_async(self.msg(6,"slow provider"))
        cancel_response=[]
        try:
            self.assertTrue(began.wait(2))
            first=threading.Thread(target=lambda:cancel_response.append(self.p.cancel(
                {"request_id":"test-6","session_epoch":self.g.epoch})))
            first.start();self.assertTrue(cancel_entered.wait(2))
            pending=self.p.cancel({"request_id":"test-6","session_epoch":self.g.epoch})
            self.assertEqual(pending,{"ok":True,"status":"cancelled","provider_cancel":"unconfirmed"})
            with self.assertRaises(APIError) as saturated:
                self.p.cancel({"request_id":"cancel-while-provider-stop-pending","session_epoch":self.g.epoch})
            self.assertEqual((saturated.exception.status,saturated.exception.code),(429,"cancel_limit"))
            self.assertFalse(self.p.requests.cancelled("cancel-while-provider-stop-pending"))
            cancel_release.set();first.join(3)
            self.assertEqual(cancel_response,[pending])
            self.assertEqual(self.p.cancel({"request_id":"test-6","session_epoch":self.g.epoch}),pending)
            self.assertEqual(cancel_calls,["test-6"])
            self.assertNotIn("test-6",self.p.active_providers)
        finally:release.set();cancel_release.set()
        until=time.monotonic()+3
        while self.p.busy and time.monotonic()<until:time.sleep(.01)
        self.assertFalse(self.p.busy)
        self.assertEqual(self.p.plan_async_status("test-6",self.g.epoch)["status"],"cancelled")
        self.assertFalse(self.g.tasks)
        self.p.cancel({"request_id":"cancel-after-provider-stop","session_epoch":self.g.epoch})
        with self.assertRaises(APIError) as expired:
            self.p.cancel({"request_id":"test-6","session_epoch":self.g.epoch})
        self.assertEqual((expired.exception.status,expired.exception.code),(409,"replay_expired"))

    def test_confirmed_provider_cancel_replays_confirmed_terminal(self):
        began=threading.Event();release=threading.Event();cancel_calls=[]
        class Confirmed:
            endpoint="local-fixture"
            def choose(self,messages):began.set();release.wait(3);return {"text":"late"}
            def cancel_request(self,rid):cancel_calls.append(rid);return True
        self.p.provider=Confirmed();self.p.plan_async(self.msg(7,"slow provider"))
        try:
            self.assertTrue(began.wait(2))
            result=self.p.cancel({"request_id":"test-7","session_epoch":self.g.epoch})
            self.assertEqual(result,{"ok":True,"status":"cancelled"})
            self.assertEqual(self.p.cancel({"request_id":"test-7","session_epoch":self.g.epoch}),result)
            self.assertEqual(cancel_calls,["test-7"])
        finally:release.set()
        until=time.monotonic()+3
        while self.p.busy and time.monotonic()<until:time.sleep(.01)
        self.assertFalse(self.p.busy)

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

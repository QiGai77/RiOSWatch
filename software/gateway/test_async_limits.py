"""Real gateway async orchestration safety: bounded status cache and cancellation."""
import threading,time,tempfile,unittest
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
if __name__=="__main__":unittest.main()

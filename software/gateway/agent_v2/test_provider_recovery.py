"""Regression for provider failures that formerly stranded Agent V2 requests/jobs."""
import http.client
import io
import json
import tempfile
import threading
import time
import unittest
from pathlib import Path

from ..rio_gateway import serve,APIError
from .engine import Engine,BraveSearch,Model
from .api import install
from .client import Client

TOKEN="SyntheticTokenForProviderRegression0123456789"

class FixtureProvider:
    endpoint="https://synthetic.example"
    model="fixture"
    def __init__(self):
        self.responses=[]
        self.calls=0
    def post(self,*unused):
        self.calls+=1
        if not self.responses:raise AssertionError("unexpected provider call")
        value=self.responses.pop(0)
        if isinstance(value,Exception):raise value
        return json.dumps(value).encode()
    @staticmethod
    def response(text):return {"choices":[{"finish_reason":"stop","message":{"content":text}}]}

class TruncatedResponse(io.BytesIO):
    status=200
    headers={"Content-Type":"application/json"}
    def read(self,*args):raise http.client.IncompleteRead(b'{"web":',100)
class GoodResponse(io.BytesIO):
    status=200
    headers={"Content-Type":"application/json"}
class FixtureBrave:
    def __init__(self):self.calls=0
    def open(self,*args,**kwargs):
        self.calls+=1
        if self.calls==1:return TruncatedResponse()
        return GoodResponse(b'{"web":{"results":[{"title":"Synthetic source","url":"https://example.org/docs","description":"fixture"}]}}')

class ProviderRecovery(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory();self.provider=FixtureProvider();self.brave=FixtureBrave()
        self.server=serve(Path(self.tmp.name)/"work",TOKEN,port=0)
        self.engine=Engine(self.server.gateway,Model(self.provider),BraveSearch("fixture-only",self.brave))
        install(self.server,engine=self.engine)
        self.thread=threading.Thread(target=self.server.serve_forever,daemon=True)
        self.thread.start();self.client=Client("http://127.0.0.1:"+str(self.server.server_address[1]),TOKEN)
        self.addCleanup(self.close)
    def close(self):
        self.server.shutdown();self.thread.join(2);self.server.server_close();self.tmp.cleanup()
    def wait_terminal(self,tid):
        deadline=time.monotonic()+2.0
        while time.monotonic()<deadline:
            j=self.client.job(tid)
            if j["task"]["state"] in ("completed","failed","cancelled"):return j
            time.sleep(.02)
        self.fail("provider error left an active task with no worker")
    def approve(self,p):
        return self.client.decide(p["proposal_id"],p["digest"],"approve")["job_id"]
    def plan(self,steps):
        return self.client.direct({"title":"Synthetic recovery","steps":steps})["proposal"]
    def test_malformed_plan_replay_is_terminal(self):
        valid={"title":"Synthetic","steps":[{"op":"text","text":"valid"},{"op":"emit","input":0,"name":"report.txt"}]}
        for number,bad in enumerate(({"choices":[None]},{"choices":[[]]},{"choices":[{"finish_reason":"stop","message":None}]},{"choices":[{"finish_reason":"stop","message":{"content":3}}]},http.client.IncompleteRead(b"partial",100))):
            body={"request_id":f"bad-plan-{number}","session_epoch":self.client.epoch,"request":"Synthetic plan","allow_model_planning":True,"memory_ids":[]}
            self.provider.responses.append(bad)
            n=self.provider.calls
            expected="model_provider_error" if isinstance(bad,Exception) else "model_invalid_response"
            with self.assertRaisesRegex(ValueError,"HTTP 502: "+expected):self.client.request("/v2/agent/propose",body)
            with self.assertRaisesRegex(ValueError,"HTTP 502: "+expected):self.client.request("/v2/agent/propose",body)
            self.assertEqual(self.provider.calls,n+1)
        self.provider.responses.append(self.provider.response(json.dumps(valid)))
        proposal=self.client.model_plan("Synthetic fresh plan",[])["proposal"]
        self.assertEqual(proposal["state"],"pending")
        self.assertEqual(self.client.request("/v1/snapshot")["tasks"],[])
    def test_malformed_compose_fails_then_retry_needs_approval(self):
        self.provider.responses.append({"choices":[None]})
        p=self.plan([{"op":"text","text":"Prefix"},{"op":"compose","prompt":"Synthetic","inputs":[0]},{"op":"emit","input":1,"name":"report.txt"}])
        tid=self.approve(p);failed=self.wait_terminal(tid)
        self.assertEqual(failed["task"]["state"],"failed")
        self.assertEqual(failed["error"],"model_invalid_response")
        self.assertEqual(failed["failed_step"],1);self.assertEqual(failed["results"],["Prefix"])
        self.assertIsNone(failed["attachment"])
        retry=self.client.post("/v2/agent/retry",job_id=tid)["proposal"]
        self.assertEqual(retry["start_index"],1);self.assertEqual(self.provider.calls,1)
        self.provider.responses.append(self.provider.response("Synthetic recovered artifact"))
        success=self.wait_terminal(self.approve(retry))
        self.assertEqual(success["task"]["state"],"completed")
        self.assertEqual(success["results"],["Prefix","Synthetic recovered artifact"])
        self.assertEqual(self.provider.calls,2)
    def test_truncated_search_fails_then_retry_needs_approval(self):
        p=self.plan([{"op":"search","query":"synthetic","count":1},{"op":"emit","input":0,"name":"sources.json"}])
        tid=self.approve(p);failed=self.wait_terminal(tid)
        self.assertEqual(failed["task"]["state"],"failed")
        self.assertEqual(failed["error"],"search_provider_error");self.assertEqual(failed["failed_step"],0)
        self.assertIsNone(failed["attachment"])
        retry=self.client.post("/v2/agent/retry",job_id=tid)["proposal"];self.assertEqual(self.brave.calls,1)
        success=self.wait_terminal(self.approve(retry))
        self.assertEqual(success["task"]["state"],"completed")
        self.assertEqual(self.brave.calls,2)
    def test_unexpected_adapter_exception_does_not_strand(self):
        # Third-party adapter programming failures are isolated at the job
        # boundary, without logging its potentially private exception text.
        def fail(*args):raise RuntimeError("SECRET_FIXTURE_ERROR")
        self.engine.model.plan=fail
        b={"request_id":"adapter-error","session_epoch":self.client.epoch,"request":"Synthetic","allow_model_planning":True,"memory_ids":[]}
        for _ in range(2):
            with self.assertRaisesRegex(ValueError,"HTTP 502: workflow_failure") as exc:self.client.request("/v2/agent/propose",b)
            self.assertNotIn("SECRET_FIXTURE_ERROR",str(exc.exception))
        self.engine.model.compose=fail
        p=self.plan([{"op":"compose","prompt":"Synthetic","inputs":[]},{"op":"emit","input":0,"name":"artifact.txt"}])
        failed=self.wait_terminal(self.approve(p))
        self.assertEqual(failed["task"]["state"],"failed")
        self.assertEqual(failed["error"],"workflow_failure")
        self.assertNotIn("SECRET_FIXTURE_ERROR",str(failed))

    def test_cancel_wins_over_late_adapter_failure(self):
        entered=threading.Event();release=threading.Event()
        def delayed(*args):
            entered.set();release.wait(2)
            raise RuntimeError("synthetic late failure")
        self.engine.model.compose=delayed
        p=self.plan([{"op":"compose","prompt":"Synthetic","inputs":[]},{"op":"emit","input":0,"name":"artifact.txt"}])
        tid=self.approve(p)
        try:
            self.assertTrue(entered.wait(1))
            self.client.pause(tid,"cancel")
            self.assertEqual(self.wait_terminal(tid)["task"]["state"],"cancelled")
        finally:release.set()
        deadline=time.monotonic()+2
        while tid in self.server.gateway.live_workers and time.monotonic()<deadline:time.sleep(.01)
        self.assertNotIn(tid,self.server.gateway.live_workers)
        job=self.client.job(tid)
        self.assertEqual(job["task"]["state"],"cancelled")
        self.assertIsNone(job["attachment"]);self.assertIsNone(job["error"])

if __name__=="__main__":unittest.main()

"""Actual localhost gateway + fake provider; no external network access."""
import hashlib
import json
import os
import tempfile
import threading
import time
import unittest
from http.client import HTTPConnection

from gateway.rio_gateway import APIError, serve
from gateway.connectors import ConnectorRegistry, ConnectorError
from gateway.connectors.native import install, submit_approved_connector
from gateway.connectors.tests.test_registry import FakeTransport, TOKEN, GITHUB


class PiFixture:
    endpoint = "fixture-no-network"
    model_provider = "fixture"
    def __init__(self):
        self.action = "github.repo_search"
        self.target = "owner:fixture"
        self.finished = []
    def choose_scoped(self, messages, **kwargs):
        return {"pi_action":self.action,"pi_target":self.target}
    def finish_request(self, rid, allow=False):
        self.finished.append((rid,allow))


class NativeTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.pi = PiFixture()
        self.fake = FakeTransport([{"items":[{"full_name":"fixture/repo"}],"total_count":1}])
        self.reg = ConnectorRegistry({GITHUB:TOKEN},transport=self.fake)
        self.owner = "fixture-gateway-owner-token-012345"
        self.srv = serve(self.temp.name,self.owner,port=0,step_delay=.01,planner_provider=self.pi)
        install(self.srv,self.reg)
        self.thread=threading.Thread(target=self.srv.serve_forever,daemon=True)
        self.thread.start()
    def tearDown(self):
        self.srv.shutdown();self.srv.server_close();self.thread.join(2)
        self.temp.cleanup()
    def req(self,path,body=None,*,method=None,token=None,epoch=None,origin=None):
        c=HTTPConnection("127.0.0.1",self.srv.server_port,timeout=5)
        headers={"Authorization":"Bearer "+(self.owner if token is None else token),"Content-Type":"application/json",
                 "X-RIO-Session":str(self.srv.gateway.epoch if epoch is None else epoch)}
        if origin: headers["Origin"]=origin
        try:
            c.request(method or ("GET" if body is None else "POST"),path,None if body is None else json.dumps(body),headers)
            r=c.getresponse();raw=r.read()
            return r.status,json.loads(raw)
        finally:c.close()
    def plan(self,rid="p1",message="Search GitHub for owner:fixture"):
        return self.req("/v1/plan",{"request_id":rid,"session_epoch":self.srv.gateway.epoch,
                                    "conversation_id":"watch","message":message})
    def decide(self,prop,rid="d1",decision="approve",digest=None):
        return self.req("/v1/proposals/"+str(prop["id"])+"/decision",{"request_id":rid,
                  "session_epoch":self.srv.gateway.epoch,"digest":prop["digest"] if digest is None else digest,"decision":decision})
    def state(self,tid,state):
        until=time.monotonic()+3
        while time.monotonic()<until:
            if self.srv.gateway.task_record(tid)["state"]==state:return
            time.sleep(.01)
        self.fail(str(self.srv.gateway.task_record(tid)))

    def test_discovery_authenticated_and_no_dispatch_route(self):
        path="/v1/connectors/status"
        code,res=self.req(path)
        self.assertEqual(code,200);self.assertTrue(res["services"]["github"]["configured"])
        self.assertNotIn(TOKEN,json.dumps(res));self.assertEqual(len(res["actions"]),4)
        self.assertEqual(self.req(path,token="bad")[0],401)
        self.assertEqual(self.req(path,epoch=0)[0],409)
        self.assertEqual(self.req(path,origin="https://evil.example")[0],403)
        self.assertEqual(self.req(path,{},method="POST")[0],405)
        self.assertEqual(self.req("/v1/connectors/dispatch",{"action":"github.repos","target":"all"})[0],404)
        self.assertFalse(self.fake.calls)

    def test_watch_snapshot_connector_status_is_metadata_only(self):
        code,snap=self.req("/v1/watch/snapshot")
        self.assertEqual(code,200)
        self.assertEqual(snap["connectors"],{"github":"unverified","gmail":"not_configured","calendar":"not_configured","drive":"not_configured","mcp":"not_configured"})
        self.assertNotIn(TOKEN,json.dumps(snap));self.assertFalse(self.fake.calls)
        self.assertEqual(self.req("/v1/watch/snapshot",token="bad")[0],401)
        self.assertEqual(self.req("/v1/watch/snapshot",epoch=0)[0],409)
        self.assertEqual(set(self.req("/v1/watch/snapshot",origin="https://evil.example")[1]["connectors"].values()),{"unavailable"})
        self.assertEqual(len(self.fake.calls),0)
        _,p=self.plan();_,r=self.decide(p["proposal"]);self.state(r["proposal"]["task_id"],"completed")
        self.assertEqual(self.req("/v1/watch/snapshot")[1]["connectors"]["github"],"verified")
        self.assertEqual(len(self.fake.calls),1)

    def test_exact_gateway_approval_artifact_and_no_replay(self):
        code,res=self.plan()
        self.assertEqual(code,200,res);prop=res["proposal"]
        self.assertEqual(prop["state"],"pending")
        self.assertEqual(prop["target"],"connector")
        self.assertEqual(prop["params"],{"target":"owner:fixture"})
        self.assertIn("owner:fixture",prop["scope"])
        self.assertFalse(self.fake.calls)
        # Internal helper cannot be invoked before Planner.decide validates digest.
        with self.assertRaises(APIError):
            submit_approved_connector(self.srv.gateway,self.srv.gateway.planner.proposals[prop["id"]])
        self.assertEqual(self.decide(prop,digest="0"*64)[0],409)
        self.assertFalse(self.fake.calls)
        code,re=self.decide(prop)
        self.assertEqual(code,200,re);tid=re["proposal"]["task_id"]
        self.state(tid,"completed")
        self.assertEqual(len(self.fake.calls),1)
        meta,raw=self.srv.gateway.attachment(tid,tid)
        self.assertEqual(meta["sha256"],hashlib.sha256(raw).hexdigest())
        if os.name!="nt":self.assertEqual((self.srv.gateway.run/str(tid)/meta["name"]).stat().st_mode&0o777,0o600)
        self.assertEqual(json.loads(raw)["data"]["items"][0]["repo"],"fixture/repo")
        self.assertEqual(self.decide(prop)[1]["proposal"]["task_id"],tid)
        self.assertEqual(self.decide(prop,rid="other")[0],409)
        self.assertEqual(len(self.fake.calls),1)
        self.assertEqual(self.pi.finished,[("p1",True)])

    def _assert_local_output_fault(self,mode):
        from gateway.test_mcp_stdio import connector_artifact_fault
        g=self.srv.gateway
        _,r=self.plan();prop=r["proposal"]
        with connector_artifact_fault(".connector-result.part","connector-result.json",mode) as seen:
            code,r=self.decide(prop);self.assertEqual(code,200,r);tid=r["proposal"]["task_id"]
            end=time.monotonic()+5
            while tid in g.live_workers and time.monotonic()<end:time.sleep(.02)
            self.assertNotIn(tid,g.live_workers)
        self.assertEqual((len(seen),len(self.fake.calls)),(1,1))
        result=g.task_record(tid);taskdir=g.run/str(tid)
        try:g.attachment(tid,tid);download="ok"
        except APIError as e:download=e.code
        contents={f.name:f.read_bytes() for f in taskdir.iterdir()}
        expected={".connector-result.part":b"existing private stage"} if mode=="part" else {"connector-result.json":b"existing private result"} if mode=="final" else {}
        self.assertEqual((result["state"],result.get("outcome_unconfirmed",False),download,contents),
                         ("failed",False,"attachment_not_found",expected))
        self.assertEqual(self.decide(prop)[1]["proposal"]["task_id"],tid)
        self.assertEqual(len(self.fake.calls),1)

    def test_connector_short_write_is_not_completed(self):self._assert_local_output_fault("short")
    def test_connector_corrupt_write_is_not_completed(self):self._assert_local_output_fault("corrupt")
    def test_connector_raised_write_does_not_publish(self):self._assert_local_output_fault("raise")
    def test_connector_existing_final_is_preserved(self):self._assert_local_output_fault("final")
    def test_connector_existing_part_is_preserved(self):self._assert_local_output_fault("part")

    def test_reject_invalid_target_and_unconfigured(self):
        code,res=self.plan(message="Search another query")
        self.assertEqual(code,400,res)
        self.assertEqual(res["error"],"connector_target_must_be_explicit")
        code,res=self.plan("p2")
        self.assertEqual(code,200,res)
        self.assertEqual(self.decide(res["proposal"],"d2","reject")[0],200)
        self.assertFalse(self.fake.calls)
        self.pi.action,self.pi.target="gmail.search","all"
        code,res=self.plan("p3","Search Gmail all")
        self.assertEqual(code,503,res)
        self.assertEqual(res["error"],"connector_not_configured")
        self.assertFalse(self.fake.calls)

    def test_cancel_during_read_discards_result(self):
        started,finish=threading.Event(),threading.Event()
        fake=self.fake
        real_get=fake.get
        def blocked(*args):
            started.set()
            if not finish.wait(2):raise RuntimeError("fixture timeout")
            return real_get(*args)
        fake.get=blocked
        try:
            code,res=self.plan()
            self.assertEqual(code,200,res)
            code,res=self.decide(res["proposal"])
            self.assertEqual(code,200,res);tid=res["proposal"]["task_id"]
            self.assertTrue(started.wait(2))
            c,r=self.req("/v1/actions",{"request_id":"cancel","action":"cancel","task_id":tid,"session_epoch":self.srv.gateway.epoch})
            self.assertEqual(c,200,r)
            finish.set()
            self.state(tid,"cancelled")
            until=time.monotonic()+2
            while tid in self.srv.gateway.live_workers and time.monotonic()<until:time.sleep(.01)
            self.assertNotIn(tid,self.srv.gateway.live_workers)
            self.assertIsNone(self.srv.gateway.attachment_record(tid))
            self.assertFalse((self.srv.gateway.run/str(tid)/"connector-result.json").exists())
        finally:finish.set()

    def test_shutdown_during_read_preserves_unknown_not_late_attachment(self):
        started,finish=threading.Event(),threading.Event()
        real_get=self.fake.get
        def blocked(*args):
            started.set();finish.wait(5);return real_get(*args)
        self.fake.get=blocked
        try:
            code,p=self.plan();self.assertEqual(code,200,p)
            code,r=self.decide(p["proposal"]);self.assertEqual(code,200,r)
            tid=r["proposal"]["task_id"];self.assertTrue(started.wait(2))
            self.srv.shutdown();self.srv.server_close();self.thread.join(2)
        finally:finish.set()
        end=time.monotonic()+3
        while tid in self.srv.gateway.live_workers and time.monotonic()<end:time.sleep(.01)
        self.assertNotIn(tid,self.srv.gateway.live_workers)
        t=self.srv.gateway.task_record(tid)
        self.assertEqual(t["state"],"failed")
        self.assertIn("unconfirmed",t["subtitle"])
        self.assertIsNone(self.srv.gateway.attachment_record(tid))
        self.assertFalse(list((self.srv.gateway.run/str(tid)).iterdir()))
        self.assertEqual(len(self.fake.calls),1)

    def test_watch_reauth_status_survives_late_error_and_blocks_new_read(self):
        entered,release=threading.Event(),threading.Event()
        calls=[]
        def racing(*args):
            calls.append(args[0])
            if len(calls)==1:
                entered.set()
                if not release.wait(5):raise RuntimeError("fixture timeout")
                raise ConnectorError(429,"connector_rate_limit")
            raise ConnectorError(401,"connector_reauth_required")
        self.fake.get=racing
        code,p=self.plan("reauth-first");self.assertEqual(code,200,p)
        code,r=self.decide(p["proposal"],"reauth-approve-first");self.assertEqual(code,200,r)
        first=r["proposal"]["task_id"]
        try:
            self.assertTrue(entered.wait(3))
            code,p=self.plan("reauth-second");self.assertEqual(code,200,p)
            code,r=self.decide(p["proposal"],"reauth-approve-second");self.assertEqual(code,200,r)
            self.state(r["proposal"]["task_id"],"failed")
            self.assertEqual(self.req("/v1/watch/snapshot")[1]["connectors"]["github"],"reauthorize_required")
        finally:release.set()
        self.state(first,"failed")
        self.assertEqual(self.req("/v1/watch/snapshot")[1]["connectors"]["github"],"reauthorize_required")
        code,r=self.plan("reauth-third")
        self.assertEqual((code,r["error"]),(401,"connector_reauth_required"))
        self.assertEqual(calls,["github","github"])
        self.assertFalse(self.srv.gateway.attachments)

    def test_substring_target_bypass_rejected_and_unexpected_error_fails_cleanly(self):
        self.pi.action, self.pi.target = "github.repo_search", "all"
        code, res = self.plan("p4", "remind me to call Alice")
        self.assertEqual(code, 400, res)
        self.assertEqual(res["error"], "connector_target_must_be_explicit")
        self.pi.action, self.pi.target = "github.repo_search", "owner:fixture"
        def crash(*args): raise RuntimeError("unexpected transport crash")
        self.fake.get = crash
        code, res = self.plan("p5", "Search GitHub for owner:fixture")
        self.assertEqual(code, 200, res)
        code, res = self.decide(res["proposal"], "d5")
        self.assertEqual(code, 200, res)
        self.state(res["proposal"]["task_id"], "failed")

if __name__=="__main__":
    unittest.main()

"""Actual Pi SDK through private stdio and existing native HTTP approval wire.

All model responses use upstream's deterministic faux provider. No API key,
network provider, actual companion or real connector is used.
"""
import hashlib
import http.client
import json
import os
from pathlib import Path
import shutil
import tempfile
import threading
import time
import unittest

if __package__:
    from .rio_gateway import APIError, Gateway, DeepSeekProvider, serve
    from .pi_bridge import PiPlanProvider, SidecarRPC, MODEL_RESERVATION
else:
    from rio_gateway import APIError, Gateway, DeepSeekProvider, serve
    from pi_bridge import PiPlanProvider, SidecarRPC, MODEL_RESERVATION

ROOT=Path(__file__).resolve().parent/"pi_agent"
RUNNER=ROOT/"src/rpc.mjs"
TOKEN="local-only-test-token-not-secret"


def until(predicate, timeout=5):
    deadline=time.monotonic()+timeout
    while time.monotonic()<deadline:
        value=predicate()
        if value:return value
        time.sleep(.025)
    raise AssertionError("timed out")


@unittest.skipUnless(shutil.which("node") and (ROOT/"node_modules/@earendil-works/pi-durable").exists(),
                     "pinned Pi Durable Node dependencies not installed")
class ActualPiHTTP(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory()
        # A Windows child needs its OS runtime and temp paths, not owner credentials.
        env={k:os.environ[k] for k in ("PATH","SYSTEMROOT","SystemRoot","TEMP","TMP","HOME","USERPROFILE","APPDATA","LOCALAPPDATA") if k in os.environ}
        env.update(RIO_PI_STORAGE=str(Path(self.tmp.name)/"pi"),RIO_PI_FIXTURE="1")
        self.rpc=SidecarRPC([shutil.which("node"),str(RUNNER)],env=env,cwd=ROOT)
        self.provider=PiPlanProvider(self.rpc,model_provider="fixture")
        self.server=serve(self.tmp.name,TOKEN,0,planner_provider=self.provider,step_delay=.01)
        self.thread=threading.Thread(target=self.server.serve_forever,daemon=True);self.thread.start()
        self.g=self.server.gateway
        (self.g.inbox/"report.txt").write_text("exact approved local test report",encoding="utf-8")

    def tearDown(self):
        self.server.shutdown();self.thread.join(timeout=2)
        self.provider.close();self.server.server_close();self.tmp.cleanup()

    def call(self,path=None,body=None,*,token=TOKEN):
        conn=http.client.HTTPConnection("127.0.0.1",self.server.server_address[1],timeout=15)
        headers={"Authorization":"Bearer "+token,"Content-Type":"application/json",
                 "X-RIO-Session":str(self.g.epoch)}
        try:
            conn.request("POST" if body is not None else "GET",path,
                         json.dumps(body) if body is not None else None,headers)
            response=conn.getresponse()
            return response.status,json.loads(response.read())
        finally:conn.close()

    def plan(self,rid,message,cid="default"):
        return self.call("/v1/plan",{"request_id":rid,"session_epoch":self.g.epoch,
                         "message":message,"conversation_id":cid})

    def decide(self,p,rid="approve",decision="approve",digest=None):
        return self.call(f"/v1/proposals/{p['id']}/decision",{"request_id":rid,
                         "session_epoch":self.g.epoch,"digest":p["digest"] if digest is None else digest,
                         "decision":decision})

    def test_real_pi_chat_and_existing_owner_only_hash_gate(self):
        status,reply=self.plan("chat","hello")
        self.assertEqual(status,200,reply)
        self.assertEqual(reply["model_provider"],"fixture")
        self.assertEqual(reply["engine"],"pi")
        self.assertIn("RIO fixture: hello",reply["text"])
        status,reply=self.plan("review","hash report.txt")
        self.assertEqual(status,200,reply)
        proposal=reply["proposal"]
        self.assertEqual(proposal["action"],"hash")
        self.assertEqual(proposal["params"],{"name":"report.txt"})
        self.assertEqual(proposal["state"],"pending")
        self.assertEqual(len(self.g.tasks),0)
        self.assertEqual(self.decide(proposal,digest="0"*64)[0],409)
        self.assertFalse(self.g.tasks)
        status,approved=self.decide(proposal)
        self.assertEqual(status,200,approved)
        tid=approved["proposal"]["task_id"]
        self.assertEqual(self.decide(proposal)[1]["proposal"]["task_id"],tid)
        self.assertEqual(len(self.g.tasks),1)
        until(lambda:self.g.tasks[tid]["state"]=="completed")
        meta,raw=self.g.attachment(tid,tid)
        expected=hashlib.sha256((self.g.inbox/"report.txt").read_bytes()).hexdigest().encode()
        self.assertIn(expected,raw);self.assertEqual(hashlib.sha256(raw).hexdigest(),meta["sha256"])
        until(lambda:not self.provider.turns)
        self.assertEqual(self.plan("new","still here")[0],200)

    def _pair(self,rid="sequence"):
        (self.g.inbox/"other.txt").write_text("PRIVATE SECOND CONTENT",encoding="utf-8")
        code,res=self.plan(rid,"hash report.txt then hash other.txt")
        self.assertEqual(code,200,res)
        first=res["proposal"]
        self.assertEqual(first["params"],{"name":"report.txt"})
        self.assertFalse(self.g.tasks)
        code,res=self.decide(first,"approve-first")
        self.assertEqual(code,200,res)
        first_tid=res["proposal"]["task_id"]
        second=until(lambda:self.g.snapshot()["proposal"])
        self.assertNotEqual(first["id"],second["id"])
        self.assertEqual(second["params"],{"name":"other.txt"})
        self.assertEqual(second["agent_step"],2)
        self.assertEqual(self.call(f"/v1/proposals/{first['id']}")[1]["proposal"]["agent_step"],1)
        self.assertEqual(self.g.tasks[first_tid]["state"],"completed")
        self.assertEqual(len(self.g.tasks),1)
        return first,first_tid,second

    def test_actual_two_verified_steps_each_own_approval(self):
        first,tid,second=self._pair()
        self.assertEqual(self.decide(second,"wrong",digest=first["digest"])[0],409)
        self.assertEqual(len(self.g.tasks),1)
        code,res=self.decide(second,"approve-second")
        self.assertEqual(code,200,res)
        other=res["proposal"]["task_id"]
        self.assertNotEqual(other,tid)
        self.assertEqual(self.decide(second,"approve-second")[1]["proposal"]["task_id"],other)
        until(lambda:not self.provider.turns)
        code,res=self.call("/v1/plan/runs/sequence")
        self.assertEqual(code,200,res)
        self.assertEqual(res["run"]["state"],"completed")
        self.assertEqual(res["run"]["task_ids"],[tid,other])
        self.assertEqual([r["state"] for r in res["run"]["outcomes"]],["completed","completed"])
        self.assertTrue(all(r["artifact_verified"] for r in res["run"]["outcomes"]))
        self.assertIn("completed",res["run"]["text"])
        self.assertNotIn("PRIVATE SECOND CONTENT",json.dumps(res))
        self.assertEqual(len(self.g.tasks),2)
        for task_id in (tid,other):
            meta,raw=self.g.attachment(task_id,task_id)
            self.assertEqual(hashlib.sha256(raw).hexdigest(),meta["sha256"])
        self.assertEqual(self.call("/v1/plan/runs/sequence",token="bad")[0],401)

    def test_denied_second_step_does_not_dispatch(self):
        first,tid,second=self._pair()
        self.assertEqual(self.decide(second,"reject-second","reject")[0],200)
        until(lambda:not self.provider.turns)
        self.assertEqual(len(self.g.tasks),1)
        self.assertEqual(self.call("/v1/plan/runs/sequence")[1]["run"]["state"],"rejected")

    def test_cancel_between_steps_fences_second_approval(self):
        first,tid,second=self._pair()
        code,res=self.call("/v1/plan/cancel",{"request_id":"sequence","session_epoch":self.g.epoch})
        self.assertEqual(code,200,res);self.assertEqual(res["status"],"cancelled")
        self.assertEqual(self.decide(second,"stale-second")[0],409)
        self.assertEqual(len(self.g.tasks),1)
        self.assertEqual(self.call("/v1/plan/runs/sequence")[1]["run"]["state"],"cancelled")

    def test_corrupt_artifact_never_authorizes_continuation(self):
        original=self.g.attachment
        def corrupt(tid,aid):raise APIError(409,"attachment_integrity")
        self.g.attachment=corrupt
        code,res=self.plan("integrity","hash report.txt then hash other.txt")
        self.assertEqual(code,200,res)
        self.assertEqual(self.decide(res["proposal"])[0],200)
        until(lambda:not self.provider.turns)
        self.assertEqual(len(self.g.tasks),1)
        self.assertIsNone(self.g.snapshot()["proposal"])
        self.assertEqual(self.call("/v1/plan/runs/integrity")[1]["run"]["state"],"unconfirmed")
        self.g.attachment=original

    def test_host_sidecar_crash_after_dispatch_does_not_replay(self):
        read_started=threading.Event()
        release=threading.Event()
        attachment=self.g.attachment
        def gated(tid,aid):
            read_started.set()
            if not release.wait(5):raise APIError(504,"fixture_timeout")
            return attachment(tid,aid)
        self.g.attachment=gated
        try:
            code,res=self.plan("crash","hash report.txt then hash other.txt")
            self.assertEqual(code,200,res)
            code,res=self.decide(res["proposal"])
            self.assertEqual(code,200,res);tid=res["proposal"]["task_id"]
            self.assertTrue(read_started.wait(5))
            self.rpc.process.kill();self.rpc.process.wait(timeout=3)
            release.set()
            until(lambda:not self.provider.turns)
            self.assertEqual(len(self.g.tasks),1)
            self.assertIsNone(self.g.snapshot()["proposal"])
            self.assertEqual(self.g.tasks[tid]["state"],"completed")
            self.assertEqual(self.call("/v1/plan/runs/crash")[1]["run"]["state"],"unconfirmed")
        finally:
            release.set();self.g.attachment=attachment

    def test_real_pi_connector_uses_same_gate(self):
        from gateway.connectors import ConnectorRegistry
        from gateway.connectors.native import install
        from gateway.connectors.tests.test_registry import FakeTransport, GITHUB, TOKEN
        transport=FakeTransport([{"items":[{"full_name":"fixture/repo"}],"total_count":1}])
        install(self.server,ConnectorRegistry({GITHUB:TOKEN},transport=transport))
        code,answer=self.plan("connector","connector github.repo_search owner:fixture")
        self.assertEqual(code,200,answer);p=answer["proposal"]
        self.assertEqual(p["target"],"connector")
        self.assertEqual(p["params"],{"target":"owner:fixture"})
        self.assertFalse(transport.calls)
        self.assertEqual(self.decide(p,digest="0"*64)[0],409)
        self.assertFalse(transport.calls)
        code,answer=self.decide(p)
        self.assertEqual(code,200,answer);tid=answer["proposal"]["task_id"]
        until(lambda:self.g.tasks[tid]["state"]=="completed")
        meta,raw=self.g.attachment(tid,tid)
        self.assertEqual(json.loads(raw)["data"]["items"][0]["repo"],"fixture/repo")
        self.assertEqual(meta["sha256"],hashlib.sha256(raw).hexdigest())
        self.assertEqual(self.decide(p)[1]["proposal"]["task_id"],tid)
        self.assertEqual(len(transport.calls),1)

    def test_cancel_pending_plan_never_dispatches_even_stale_approval(self):
        status,reply=self.plan("cancel-me","hash report.txt")
        self.assertEqual(status,200,reply)
        p=reply["proposal"]
        status,answer=self.call("/v1/plan/cancel",{"request_id":"cancel-me","session_epoch":self.g.epoch})
        self.assertEqual(status,200,answer);self.assertEqual(answer["status"],"cancelled")
        self.assertEqual(self.decide(p,"stale")[0],409)
        self.assertFalse(self.g.tasks)
        status,answer=self.plan("new-after-cancel","hello")
        self.assertEqual(status,200,answer)

    def test_auth_and_epoch_rejected_before_sidecar(self):
        self.assertEqual(self.call("/v1/plan",{"request_id":"bad","session_epoch":self.g.epoch,
            "message":"hash report.txt"},token="not-owner")[0],401)
        self.assertEqual(self.call("/v1/plan",{"request_id":"bad","session_epoch":0,
            "message":"hash report.txt"})[0],409)
        self.assertFalse(self.provider.turns)


class FakeRPC:
    def __init__(self,mode):
        self.mode=mode;self.ops=[];self.submitted=threading.Event()
    def call(self,op,*,scope=None,**fields):
        self.ops.append((op,scope))
        if op=="submit":
            self.submitted.set();return {"id":1,"requestId":fields["request_id"]}
        if op=="pending":
            if self.mode=="unsafe":
                return [{"taskId":1,"digest":"1"*64,"action":"shell.run","target":"arbitrary",
                         "expires":int(time.time()*1000)+30_000}]
            if self.mode=="invented":
                return [{"taskId":1,"digest":"2"*64,"action":"file.hash","target":"secret.txt",
                         "expires":int(time.time()*1000)+30_000}]
            return []
        if op=="status":
            return {"status":"queued"} if self.mode=="queued" else {"status":"done","text":"fake"}
        return {}
    def close(self):pass


class FixtureGuards(unittest.TestCase):
    def test_model_cannot_invent_action_or_filename(self):
        for mode in ("unsafe","invented"):
            with self.subTest(mode=mode),tempfile.TemporaryDirectory() as tmp:
                rpc=FakeRPC(mode);provider=PiPlanProvider(rpc)
                g=Gateway(tmp,TOKEN,planner_provider=provider)
                try:
                    with self.assertRaises(APIError):
                        g.planner.plan({"request_id":"bad","session_epoch":g.epoch,"message":"hash report.txt"})
                    self.assertFalse(g.tasks);self.assertFalse(g.planner.proposals)
                    self.assertTrue(any(op=="cancel" for op,_ in rpc.ops))
                finally:provider.close();g.watch.close()

    def test_cancel_inflight_fences_late_results(self):
        with tempfile.TemporaryDirectory() as tmp:
            rpc=FakeRPC("queued");provider=PiPlanProvider(rpc)
            g=Gateway(tmp,TOKEN,planner_provider=provider)
            errors=[]
            def run():
                try:g.planner.plan({"request_id":"slow","session_epoch":g.epoch,"message":"wait"})
                except APIError as e:errors.append(e.code)
            thread=threading.Thread(target=run);thread.start()
            try:
                self.assertTrue(rpc.submitted.wait(2))
                response=g.planner.cancel({"request_id":"slow","session_epoch":g.epoch})
                self.assertEqual(response["status"],"cancelled")
                thread.join(timeout=3);self.assertFalse(thread.is_alive())
                self.assertEqual(errors,["plan_cancelled"])
                self.assertFalse(g.tasks)
            finally:provider.close();g.watch.close()

    def test_unconfirmed_sidecar_cancel_quarantines_scope_and_reports_local_fence(self):
        class Disconnected(FakeRPC):
            def call(self,op,*,scope=None,**fields):
                if op in ("cancel","release"):
                    self.ops.append((op,scope));raise APIError(503,"fixture_sidecar_offline")
                return super().call(op,scope=scope,**fields)
        with tempfile.TemporaryDirectory() as tmp:
            rpc=Disconnected("queued");provider=PiPlanProvider(rpc)
            g=Gateway(tmp,TOKEN,planner_provider=provider);errors=[]
            data={"request_id":"slow","session_epoch":g.epoch,"message":"wait"}
            def run():
                try:g.planner.plan(data)
                except APIError as e:errors.append(e.code)
            th=threading.Thread(target=run);th.start()
            try:
                self.assertTrue(rpc.submitted.wait(2))
                result=g.planner.cancel({"request_id":"slow","session_epoch":g.epoch})
                self.assertEqual(result,{"ok":True,"status":"cancelled","provider_cancel":"unconfirmed"})
                th.join(3);self.assertFalse(th.is_alive())
                self.assertEqual(errors,["plan_cancelled"])
                self.assertTrue(provider.quarantine)
                self.assertFalse(g.tasks)
            finally:provider.close();g.watch.close()
    def test_close_cancels_all_active_turn_ids(self):
        rpc=FakeRPC("invented");provider=PiPlanProvider(rpc)
        for cid in ("one","two"):
            provider.choose_scoped([{"role":"user","content":"hash secret.txt"}],
                                   cid=cid,rid=cid,epoch=1,cancelled=lambda:False)
        provider.close()
        self.assertFalse(provider.turns)
        self.assertEqual(sum(op=="cancel" for op,_ in rpc.ops),2)
        self.assertEqual(sum(op=="release" for op,_ in rpc.ops),2)

    def test_id_null_error_frame_does_not_brick_sidecar_and_limit_enforced(self):
        import sys
        from gateway.pi_bridge import SidecarRPC, LIMIT
        rpc = SidecarRPC([sys.executable, "-c",
            "import sys,json\n"
            "for line in sys.stdin:\n"
            " q=json.loads(line)\n"
            " sys.stdout.write(json.dumps({'id':None,'ok':False,'error':'bad_rpc'})+'\\n')\n"
            " sys.stdout.write(json.dumps({'id':q['id'],'ok':True,'result':[]})+'\\n')\n"
            " sys.stdout.flush()\n"], env=os.environ.copy(), cwd=Path("."))
        try:
            self.assertEqual(rpc.call("pending", scope="s1"), [])
            with self.assertRaises(APIError) as ctx:
                rpc.call("submit", scope="s1", request_id="r1", message="x" * (LIMIT + 1))
            self.assertEqual(ctx.exception.status, 413)
            self.assertEqual(rpc.call("pending", scope="s1"), [])
        finally:
            rpc.close()

    def blocked_rpc(self):
        import sys
        from gateway.pi_bridge import SidecarRPC
        # A real child intentionally never reads the inherited stdin pipe.
        rpc=SidecarRPC([sys.executable,"-c","import time; time.sleep(30)"],env=os.environ.copy(),cwd=Path("."))
        if os.name!="nt":
            try:
                import fcntl
                fcntl.fcntl(rpc.process.stdin.fileno(),fcntl.F_SETPIPE_SZ,4096)
            except (AttributeError,OSError):pass
        return rpc

    def test_rpc_timeout_includes_blocked_stdin_and_fences_channel(self):
        from gateway.pi_bridge import LIMIT
        rpc=self.blocked_rpc();outcomes=[]
        def call(i):
            try:rpc.call("submit",scope="fixture",request_id=f"r{i}",message="x"*(LIMIT-1024),timeout=.2)
            except APIError as e:outcomes.append(e.code)
        workers=[threading.Thread(target=call,args=(i,),daemon=True) for i in range(4)]
        start=time.monotonic()
        for worker in workers:worker.start()
        try:
            for worker in workers:worker.join(max(0,start+1.5-time.monotonic()))
            self.assertFalse(any(worker.is_alive() for worker in workers),"RPC send blocked past the total call timeout")
            self.assertEqual(len(outcomes),len(workers))
            self.assertIn("pi_runtime_timeout",outcomes)
            self.assertTrue(set(outcomes)<={"pi_runtime_timeout","pi_runtime_unavailable"})
            with self.assertRaises(APIError) as unavailable:rpc.call("pending",scope="fixture",timeout=.2)
            self.assertEqual(unavailable.exception.code,"pi_runtime_unavailable")
        finally:
            # Also unblock the known-broken baseline, so the regression itself
            # never leaves a sleeping subprocess or hanging test behind.
            if rpc.process.poll() is None:rpc.process.kill()
            rpc.close()
            for worker in workers:worker.join(2)
        self.assertIsNotNone(rpc.process.poll())
        self.assertFalse(rpc._reader.is_alive())
        self.assertFalse(rpc._writer.is_alive())
        self.assertTrue(rpc.process.stdin.closed and rpc.process.stdout.closed)
        with rpc._writes.mutex:self.assertFalse(any(item is not None for item in rpc._writes.queue))
        self.assertFalse(any(worker.is_alive() for worker in workers))

    def test_rpc_close_unblocks_queued_and_inflight_stdin_writes(self):
        from gateway.pi_bridge import LIMIT
        rpc=self.blocked_rpc();outcomes=[];closed=threading.Event()
        def call(i):
            try:rpc.call("submit",scope="fixture",request_id=f"c{i}",message="x"*(LIMIT-1024),timeout=5)
            except APIError as e:outcomes.append(e.code)
        workers=[threading.Thread(target=call,args=(i,),daemon=True) for i in range(4)]
        for worker in workers:worker.start()
        close_worker=None
        try:
            end=time.monotonic()+1
            def writing_in_flight():
                # Pending callers are not proof that the writer has reached
                # the pipe. Observe the active send itself before closing.
                with rpc._lock:
                    writing=getattr(rpc,"_writing",None)
                    if writing is None:writing=rpc._write.locked() # original baseline
                    return len(rpc._pending)==len(workers) and writing
            while time.monotonic()<end and not writing_in_flight():time.sleep(.01)
            self.assertTrue(writing_in_flight(),"fixture did not reach active stdin write")
            def close():
                rpc.close();closed.set()
            close_worker=threading.Thread(target=close,daemon=True);close_worker.start()
            self.assertTrue(closed.wait(2),"RPC close waited indefinitely on stdin writer")
            for worker in workers:worker.join(1)
            self.assertFalse(any(worker.is_alive() for worker in workers))
            self.assertEqual(outcomes,["pi_runtime_unavailable"]*len(workers))
        finally:
            if rpc.process.poll() is None:rpc.process.kill()
            if close_worker is not None:close_worker.join(3)
            else:rpc.close()
            for worker in workers:worker.join(2)
        self.assertIsNotNone(rpc.process.poll())
        self.assertFalse(rpc._reader.is_alive())
        self.assertFalse(rpc._writer.is_alive())
        self.assertTrue(rpc.process.stdin.closed and rpc.process.stdout.closed)
        with rpc._writes.mutex:self.assertFalse(any(item is not None for item in rpc._writes.queue))

    def test_rpc_reply_only_timeout_isolated_from_next_valid_reply(self):
        import sys
        rpc=SidecarRPC([sys.executable,"-c",
            "import sys,json,time\n"
            "for line in sys.stdin:\n"
            " q=json.loads(line)\n"
            " if q['op']=='slow':time.sleep(.2)\n"
            " print(json.dumps({'id':q['id'],'ok':True,'result':q['scope']}),flush=True)\n"
        ],env=os.environ.copy(),cwd=Path("."))
        try:
            with self.assertRaises(APIError) as timeout:
                rpc.call("slow",scope="old",timeout=.05)
            self.assertEqual(timeout.exception.code,"pi_runtime_timeout")
            # A fully sent request's late reply cannot populate a subsequent
            # request, and ordinary reply timeout need not kill a healthy pipe.
            self.assertIsNone(rpc.process.poll())
            self.assertEqual(rpc.call("pending",scope="new",timeout=1),"new")
        finally:rpc.close()
        self.assertFalse(rpc._writer.is_alive() or rpc._reader.is_alive())
        self.assertTrue(rpc.process.stdin.closed and rpc.process.stdout.closed)

    def test_shared_budget_reservation_blocks_before_submit(self):
        with tempfile.TemporaryDirectory() as tmp:
            rpc=FakeRPC("done")
            budget=DeepSeekProvider(max_calls=MODEL_RESERVATION-1)
            provider=PiPlanProvider(rpc,budget=budget)
            g=Gateway(tmp,TOKEN,planner_provider=provider)
            try:
                with self.assertRaises(APIError) as failure:
                    g.planner.plan({"request_id":"over","session_epoch":g.epoch,"message":"hello"})
                self.assertEqual(failure.exception.code,"provider_call_limit")
                self.assertFalse(rpc.submitted.is_set())
            finally:provider.close();g.watch.close()


if __name__=="__main__":unittest.main()

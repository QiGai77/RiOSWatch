"""Real SDK subprocess fixture; no external accounts, network calls or user files."""
import importlib.metadata,json,sys,tempfile,time,unittest
from pathlib import Path
from gateway.mcp_stdio import McpRegistry,McpError
try:SDK=importlib.metadata.version("mcp")=="2.4.1"
except importlib.metadata.PackageNotFoundError:SDK=False
FIXTURE='''from mcp.server import MCPServer
import asyncio,os
from pathlib import Path
m=MCPServer("RiOS local fixture")
@m.tool()
def echo(query:str)->str:return "fixture: "+query
@m.tool()
def noarg()->str:return "ready"
@m.tool()
def env_check()->str:
    import os
    return "present" if any(os.getenv(k) for k in ("RIO_GATEWAY_TOKEN","OPENAI_API_KEY","RIO_MCP_CONFIG")) else "absent"
@m.tool()
def incompatible(n:int)->str:return str(n)
@m.tool()
def huge(query:str)->str:
    effect("huge",query)
    return "x"*40000
@m.tool()
async def slow(query:str)->str:
    await asyncio.sleep(20)
    return query
def effect(kind,query):
    with Path("mcp-effects.log").open("a") as f:
        f.write(kind+":"+query+"\\n");f.flush();os.fsync(f.fileno())
@m.tool()
def lost(query:str)->str:
    effect("lost",query)
    os._exit(0)
@m.tool()
async def stalled(query:str)->str:
    effect("stalled",query)
    await asyncio.sleep(20)
    return query
@m.tool()
def failure(query:str)->str:
    effect("failure",query)
    raise ValueError("explicit synthetic tool failure")
if __name__=="__main__":m.run(transport="stdio")
'''
@unittest.skipUnless(SDK,"optional pinned MCP SDK required")
class AdapterTest(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory();self.root=Path(self.tmp.name);self.addCleanup(self.tmp.cleanup)
        self.script=self.root/"server.py";self.script.write_text(FIXTURE,encoding="utf-8")
        self.config=self.root/"mcp.json"
        self.tools={alias:{"command":sys.executable,"args":[str(self.script)],"cwd":str(self.root),"tool":alias,"argument":None if alias in ("noarg","env_check") else "query"} for alias in ("echo","noarg","env_check","incompatible","huge","slow")}
        self.write()
    def write(self):
        self.config.write_text(json.dumps({"tools":self.tools}));self.config.chmod(0o600)
    def prep(self,target):
        registry=McpRegistry(self.config);return registry,registry.prepare(target,"MCP "+target)[1]
    def error(self,code,fn):
        with self.assertRaises(McpError) as err:fn()
        self.assertEqual(err.exception.code,code)
    def test_actual_modern_stdio_and_zero_argument(self):
        r,p=self.prep("echo:RiOS");self.assertEqual(r.invoke(p),{"tool":"echo","content":["fixture: RiOS"],"structured_content":{"result":"fixture: RiOS"}})
        r,p=self.prep("noarg");self.assertEqual(r.invoke(p),{"tool":"noarg","content":["ready"],"structured_content":{"result":"ready"}})
    def test_child_does_not_inherit_owner_credentials(self):
        from unittest.mock import patch
        import os
        r,p=self.prep("env_check")
        with patch.dict(os.environ,{"RIO_GATEWAY_TOKEN":"fixture-secret","OPENAI_API_KEY":"fixture-secret","RIO_MCP_CONFIG":str(self.config)}):
            self.assertEqual(r.invoke(p)["content"],["absent"])

    def test_owner_alias_shows_exact_server_tool(self):
        self.tools["lookup"]={**self.tools["echo"]};self.write()
        r=McpRegistry(self.config);scope,params=r.prepare("lookup:RiOS","MCP lookup RiOS")
        self.assertEqual(scope,"MCP lookup/echo:RiOS")
        self.assertEqual(r.invoke(params)["content"],["fixture: RiOS"])

    def test_explicit_target_and_changed_configuration(self):
        r,p=self.prep("echo:RiOS");self.error("mcp_unprovided_target",lambda:r.prepare("echo:private","MCP echo RiOS"))
        self.error("mcp_tool_not_configured",lambda:r.prepare("missing:abc","MCP missing abc"))
        self.tools["echo"]["tool"]="slow";self.write();self.error("mcp_configuration_changed",lambda:r.invoke(p))
    def test_schema_limit_and_cancellation(self):
        r,p=self.prep("incompatible:RiOS");self.error("mcp_tool_schema_changed",lambda:r.invoke(p))
        r,p=self.prep("huge:RiOS");self.error("mcp_result_too_large",lambda:r.invoke(p))
        r,p=self.prep("slow:RiOS");start=time.monotonic();self.error("mcp_cancelled",lambda:r.invoke(p,lambda:time.monotonic()-start>.8));self.assertLess(time.monotonic()-start,6)

# Actual owner-authenticated Gateway -> exact approval -> SDK stdio -> artifact.
from http.client import HTTPConnection
from unittest.mock import patch
import hashlib,os,secrets,threading,shutil
from gateway.rio_gateway import serve
from gateway import test_pi_bridge as pi

from contextlib import contextmanager

@contextmanager
def connector_artifact_fault(part_name,final_name,mode):
    """Inject disk failures only on the exact authorized task output path."""
    original_open=os.open;original_fdopen=os.fdopen
    seen=[];fds=set()
    def opened(path,*args,**kwargs):
        if isinstance(path,(str,os.PathLike)) and Path(path).name==part_name and args and args[0]&os.O_EXCL:
            part=Path(path);seen.append(part)
            if mode=="part":part.write_bytes(b"existing private stage")
            elif mode=="final":(part.parent/final_name).write_bytes(b"existing private result")
            fd=original_open(path,*args,**kwargs);fds.add(fd);return fd
        return original_open(path,*args,**kwargs)
    def fdopened(fd,*args,**kwargs):
        f=original_fdopen(fd,*args,**kwargs)
        if fd not in fds or mode not in ("short","raise","corrupt"):return f
        fds.remove(fd)
        class BrokenWriter:
            def __enter__(self):return self
            def __exit__(self,*exc):return f.__exit__(*exc)
            def fileno(self):return f.fileno()
            def write(self,raw):
                n=f.write(raw[:3])
                if mode=="raise":raise OSError("synthetic disk full")
                if mode=="corrupt":
                    f.write(b"X"*(len(raw)-3));return len(raw)
                return n
        return BrokenWriter()
    with patch.object(os,"open",side_effect=opened),patch.object(os,"fdopen",side_effect=fdopened):
        yield seen

class FixtureProvider:
    endpoint="mcp-fixture"
    model_provider="fixture"
    def choose_scoped(self,messages,**kwargs):
        return {"pi_action":"mcp.call","pi_target":messages[-1]["content"].split(" ",1)[1]}

@unittest.skipUnless(SDK,"optional pinned MCP SDK required")
class McpApprovalTest(unittest.TestCase):
    write=AdapterTest.write
    def setUp(self):
        AdapterTest.setUp(self)
        # A real fixture marker proves no subprocess tool executes before approval.
        self.script.write_text(FIXTURE.replace('def echo(query:str)->str:return "fixture: "+query','def echo(query:str)->str:\n    from pathlib import Path\n    with Path("calls.log").open("a") as f:f.write(query+"\\n")\n    return "fixture: "+query'),encoding="utf-8")
        # Keep the owner registry's eight-tool quota; the HTTP fixture needs
        # only these exact configured aliases, not the adapter-only tools.
        for alias in ("noarg","env_check"):self.tools.pop(alias)
        for alias in ("lost","stalled","failure"):self.tools[alias]={**self.tools["echo"],"tool":alias}
        self.write()
        self.enterContext(patch.dict(os.environ,{"RIO_MCP_CONFIG":str(self.config)}))
        self.owner=secrets.token_urlsafe(32);self.provider=self.make_provider()
        self.server=serve(self.root/"gateway",self.owner,port=0,step_delay=.01,planner_provider=self.provider)
        self.worker=threading.Thread(target=self.server.serve_forever,daemon=True);self.worker.start()
        self.addCleanup(self.close_gateway)
        self.epoch=self.server.gateway.epoch;self.serial=0
    def make_provider(self):return FixtureProvider()
    def close_gateway(self):
        self.server.shutdown();self.server.server_close();self.worker.join(2)
    def req(self,path,body=None):
        c=HTTPConnection("127.0.0.1",self.server.server_port,timeout=10)
        try:
            c.request("GET" if body is None else "POST",path,None if body is None else json.dumps(body),{"Authorization":"Bearer "+self.owner,"X-RIO-Session":str(self.epoch),"Content-Type":"application/json"})
            r=c.getresponse();return r.status,json.loads(r.read())
        finally:c.close()
    def plan(self,target):
        self.serial+=1;code,result=self.req("/v1/plan",{"request_id":"mcp-p"+str(self.serial),"session_epoch":self.epoch,"conversation_id":"mcp-"+str(self.serial),"message":"mcp "+target})
        self.assertEqual(code,200,result);p=result["proposal"];self.assertEqual(p["action"],"mcp.call");self.assertEqual(p["state"],"pending");self.assertEqual(p["scope"],"MCP "+target);return p
    def decision(self,p,decision="approve",digest=None):
        body={"session_epoch":self.epoch,"request_id":"mcp-d"+str(p["id"]),"decision":decision,"digest":digest if digest is not None else p["digest"]}
        return self.req(f"/v1/proposals/{p['id']}/decision",body)
    def wait(self,tid,want):
        end=time.monotonic()+12
        while time.monotonic()<end:
            task=self.server.gateway.task_record(tid)
            if task["state"] in ("completed","failed","cancelled"):
                self.assertEqual(task["state"],want,task);return
            time.sleep(.05)
        self.fail("MCP task timeout")
    def configure_outcome_hooks(self):
        manager=self.server.gateway.personal.automations
        for state in ("failed","cancelled"):
            manager.put({"id":"mcp-"+state,"title":"Verified terminal only","kind":"hook","event":state,"match":"MCP:","confirm":True})
        return manager
    def wait_effect(self,expected,timeout=6):
        until=time.monotonic()+timeout
        path=self.root/"mcp-effects.log"
        while time.monotonic()<until:
            if path.exists() and expected in path.read_text().splitlines():return
            time.sleep(.02)
        self.fail("real MCP effect not observed")
    def assert_unknown(self,p,tid,expected,manager,marker="mcp-effects.log"):
        self.wait(tid,"failed")
        g=self.server.gateway
        end=time.monotonic()+5
        while tid in g.live_workers and time.monotonic()<end:time.sleep(.02)
        self.assertNotIn(tid,g.live_workers)
        self.assertEqual((self.root/marker).read_text().splitlines(),[expected])
        task=g.task_record(tid)
        outcomes={"hooks":[r["rule_id"] for r in manager.list()["recent"]],
                  "notices":[n["title"] for n in g.personal.reminders.notices() if n["source"]=="personal_task"]}
        self.assertEqual(g.planner._pi_outcome(tid),{"state":"unconfirmed","artifact_verified":False},outcomes)
        self.assertTrue(task["outcome_unconfirmed"])
        self.assertIn("unconfirmed",task["subtitle"])
        wire=next(t for t in self.req("/v1/snapshot")[1]["tasks"] if t["id"]==tid)
        self.assertIs(wire["outcome_unconfirmed"],True)
        self.assertFalse(wire["can_resume"]);self.assertFalse(wire["can_stop"])
        self.assertFalse(outcomes["hooks"])
        receipt=next(n for n in g.personal.reminders.notices() if n["title"].startswith("Unconfirmed:"))
        self.assertIn("unconfirmed",receipt["body"].lower())
        from gateway.personal_context import Reminders
        reopened=Reminders(manager.db.parent,run_id="new-run")
        previous=next(n for n in reopened.notices() if n["id"]==receipt["id"])
        self.assertIn("unconfirmed",previous["body"].lower())
        self.assertIsNone(g.attachment_record(tid))
        self.assertFalse(list((g.run/str(tid)).iterdir()))
        self.assertEqual(self.decision(p)[1]["proposal"]["task_id"],tid)
        self.assertEqual((self.root/marker).read_text().splitlines(),[expected])
        if isinstance(self.provider,pi.PiPlanProvider):
            pi.until(lambda:any(o["state"]=="unconfirmed" and o["artifact_verified"] is False for r in g.planner.pi_runs.values() for o in r["outcomes"]),timeout=15)

    def test_mcp_child_exits_after_persisting_effect_is_unconfirmed(self):
        manager=self.configure_outcome_hooks()
        p=self.plan("lost:one");code,r=self.decision(p);self.assertEqual(code,200,r)
        self.assert_unknown(p,r["proposal"]["task_id"],"lost:one",manager)
    def test_mcp_timeout_after_persisting_effect_is_unconfirmed(self):
        from gateway import mcp_stdio
        manager=self.configure_outcome_hooks()
        p=self.plan("stalled:two")
        with patch.object(mcp_stdio,"MCP_TIMEOUT",3):
            code,r=self.decision(p);self.assertEqual(code,200,r)
            self.assert_unknown(p,r["proposal"]["task_id"],"stalled:two",manager)
    def test_mcp_cancel_after_persisting_effect_is_unconfirmed(self):
        manager=self.configure_outcome_hooks()
        p=self.plan("stalled:three");code,r=self.decision(p);self.assertEqual(code,200,r);tid=r["proposal"]["task_id"]
        self.wait_effect("stalled:three")
        code,r=self.req("/v1/actions",{"request_id":"mcp-stop-claimed","session_epoch":self.epoch,"task_id":tid,"action":"cancel"})
        self.assertEqual(code,200,r)
        self.assertEqual(r["state"],"failed")
        self.assertIs(r["outcome_unconfirmed"],True)
        self.assert_unknown(p,tid,"stalled:three",manager)
    def test_mcp_completed_but_oversized_result_is_unconfirmed(self):
        manager=self.configure_outcome_hooks()
        p=self.plan("huge:large");code,r=self.decision(p);self.assertEqual(code,200,r)
        self.assert_unknown(p,r["proposal"]["task_id"],"huge:large",manager)

    def test_mcp_completed_result_local_publication_failure_is_unconfirmed(self):
        manager=self.configure_outcome_hooks()
        p=self.plan("echo:disk");original=os.open
        def failing_open(path,*args,**kwargs):
            if isinstance(path,(str,os.PathLike)) and Path(path).name==".mcp-result.part":
                raise OSError("synthetic result storage unavailable")
            return original(path,*args,**kwargs)
        with patch.object(os,"open",side_effect=failing_open):
            code,r=self.decision(p);self.assertEqual(code,200,r)
            self.assert_unknown(p,r["proposal"]["task_id"],"disk",manager,marker="calls.log")

    def _assert_local_output_fault(self,mode):
        manager=self.configure_outcome_hooks()
        manager.put({"id":"mcp-completed","title":"Only verified completion","kind":"hook","event":"completed","match":"MCP:","confirm":True})
        p=self.plan("echo:"+mode);g=self.server.gateway
        with connector_artifact_fault(".mcp-result.part","mcp-result.json",mode) as seen:
            code,r=self.decision(p);self.assertEqual(code,200,r);tid=r["proposal"]["task_id"]
            end=time.monotonic()+12
            while tid in g.live_workers and time.monotonic()<end:time.sleep(.02)
            self.assertNotIn(tid,g.live_workers)
        self.assertEqual(len(seen),1)
        self.assertEqual((self.root/"calls.log").read_text().splitlines(),[mode])
        task=g.task_record(tid);taskdir=g.run/str(tid)
        try:g.attachment(tid,tid);download="ok"
        except Exception as e:download=getattr(e,"code","unexpected")
        contents={f.name:f.read_bytes() for f in taskdir.iterdir()}
        expected={".mcp-result.part":b"existing private stage"} if mode=="part" else {"mcp-result.json":b"existing private result"} if mode=="final" else {}
        self.assertEqual((task["state"],task.get("outcome_unconfirmed",False),download,
                          contents,g.planner._pi_outcome(tid),[r["rule_id"] for r in manager.list()["recent"]]),
                         ("failed",True,"attachment_not_found",expected,{"state":"unconfirmed","artifact_verified":False},[]))
        wire=next(t for t in self.req("/v1/snapshot")[1]["tasks"] if t["id"]==tid)
        self.assertIs(wire["outcome_unconfirmed"],True)
        self.assertFalse(wire["can_resume"]);self.assertFalse(wire["can_stop"])
        self.assertEqual(self.decision(p)[1]["proposal"]["task_id"],tid)
        self.assertEqual((self.root/"calls.log").read_text().splitlines(),[mode])
        if isinstance(self.provider,pi.PiPlanProvider):
            pi.until(lambda:any(o["state"]=="unconfirmed" and o["artifact_verified"] is False for r in g.planner.pi_runs.values() for o in r["outcomes"]),timeout=15)

    def test_mcp_short_write_is_unconfirmed(self):self._assert_local_output_fault("short")
    def test_mcp_had_existing_final_is_unconfirmed(self):self._assert_local_output_fault("final")
    def test_mcp_had_existing_part_is_unconfirmed(self):self._assert_local_output_fault("part")
    def test_mcp_corrupt_write_is_unconfirmed(self):self._assert_local_output_fault("corrupt")
    def test_mcp_raised_write_is_unconfirmed(self):self._assert_local_output_fault("raise")

    def test_mcp_shutdown_before_tool_call_is_known_local_stop(self):
        self.script.write_text("from pathlib import Path\nimport time\nPath('startup.log').write_text('started')\ntime.sleep(4)\n"+self.script.read_text(),encoding="utf-8")
        p=self.plan("lost:never");code,r=self.decision(p);self.assertEqual(code,200,r);tid=r["proposal"]["task_id"]
        g=self.server.gateway
        end=time.monotonic()+5
        while time.monotonic()<end and not (self.root/"startup.log").exists():time.sleep(.02)
        self.assertTrue((self.root/"startup.log").exists())
        self.server.shutdown();self.server.server_close();self.worker.join(2)
        end=time.monotonic()+5
        while tid in g.live_workers and time.monotonic()<end:time.sleep(.02)
        self.assertNotIn(tid,g.live_workers)
        self.assertFalse((self.root/"mcp-effects.log").exists())
        self.assertEqual(g.task_record(tid)["state"],"cancelled")
        self.assertFalse(g.task_record(tid).get("outcome_unconfirmed",False))
        self.assertIsNone(g.attachment_record(tid))

    def test_mcp_explicit_tool_failure_remains_known_failure(self):
        manager=self.configure_outcome_hooks()
        p=self.plan("failure:known");code,r=self.decision(p);self.assertEqual(code,200,r);tid=r["proposal"]["task_id"]
        self.wait(tid,"failed")
        self.assertEqual((self.root/"mcp-effects.log").read_text().splitlines(),["failure:known"])
        g=self.server.gateway
        self.assertFalse(g.task_record(tid).get("outcome_unconfirmed",False))
        self.assertEqual(g.planner._pi_outcome(tid),{"state":"failed","artifact_verified":False})
        self.assertEqual([r["rule_id"] for r in manager.list()["recent"]],["mcp-failed"])
        self.assertIsNone(g.attachment_record(tid))
    def test_mcp_timeout_before_tool_call_remains_known_not_dispatched(self):
        from gateway import mcp_stdio
        self.script.write_text("import time;time.sleep(5)\n"+self.script.read_text(),encoding="utf-8")
        p=self.plan("lost:never")
        with patch.object(mcp_stdio,"MCP_TIMEOUT",2):
            code,r=self.decision(p);self.assertEqual(code,200,r);tid=r["proposal"]["task_id"]
            self.wait(tid,"failed")
        g=self.server.gateway
        self.assertFalse((self.root/"mcp-effects.log").exists())
        self.assertFalse(g.task_record(tid).get("outcome_unconfirmed",False))
        self.assertIn("before tool call",g.task_record(tid)["subtitle"])
        self.assertEqual(g.planner._pi_outcome(tid),{"state":"failed","artifact_verified":False})

    def test_real_approved_mcp_and_replay(self):
        self.assertEqual(self.req("/v1/policy/trust",{"actions":["mcp.call"],"confirm":True})[0],400)
        self.assertEqual(self.req("/v1/watch/snapshot")[1]["connectors"]["mcp"],"unverified")
        p=self.plan("echo:RiOS");self.assertFalse((self.root/"calls.log").exists())
        self.assertEqual(self.decision(p,digest="0"*64)[0],409)
        self.assertFalse((self.root/"calls.log").exists())
        code,r=self.decision(p);self.assertEqual(code,200,r);tid=r["proposal"]["task_id"]
        self.wait(tid,"completed")
        meta,raw=self.server.gateway.attachment(tid,tid);self.assertEqual(meta["sha256"],hashlib.sha256(raw).hexdigest())
        if os.name!="nt":self.assertEqual((self.server.gateway.run/str(tid)/meta["name"]).stat().st_mode&0o777,0o600)
        self.assertEqual(json.loads(raw),{"tool":"echo","content":["fixture: RiOS"],"structured_content":{"result":"fixture: RiOS"}})
        self.assertEqual(self.decision(p)[1]["proposal"]["task_id"],tid)
        self.assertEqual((self.root/"calls.log").read_text().splitlines(),["RiOS"])
        self.assertEqual(self.req("/v1/watch/snapshot")[1]["connectors"]["mcp"],"verified")
    def test_reject_and_config_drift(self):
        p=self.plan("echo:reject");self.assertEqual(self.decision(p,"reject")[0],200);self.assertFalse((self.root/"calls.log").exists())
        p=self.plan("echo:drift");self.tools["echo"]["tool"]="slow";self.write()
        self.assertEqual(self.decision(p)[0],409);self.assertFalse((self.root/"calls.log").exists())
    def test_cancel_running_mcp(self):
        # Actual child starts but deliberately cannot list/call tools yet.
        self.script.write_text("from pathlib import Path\nimport time\nPath('startup.log').write_text('started')\ntime.sleep(4)\n"+self.script.read_text(),encoding="utf-8")
        p=self.plan("lost:stop");code,r=self.decision(p);self.assertEqual(code,200,r);tid=r["proposal"]["task_id"]
        end=time.monotonic()+5
        while time.monotonic()<end and not (self.root/"startup.log").exists():time.sleep(.02)
        self.assertTrue((self.root/"startup.log").exists())
        self.assertEqual(self.server.gateway.task_record(tid)["state"],"running")
        self.assertEqual(self.req("/v1/actions",{"request_id":"mcp-stop","session_epoch":self.epoch,"task_id":tid,"action":"cancel"})[0],200)
        self.wait(tid,"cancelled")
        end=time.monotonic()+5
        while tid in self.server.gateway.live_workers and time.monotonic()<end:time.sleep(.02)
        self.assertNotIn(tid,self.server.gateway.live_workers)
        self.assertNotIn(tid,self.server.gateway.attachments)
        self.assertFalse((self.root/"mcp-effects.log").exists())

@unittest.skipUnless(SDK and shutil.which("node") and (pi.ROOT/"node_modules/@earendil-works/pi-durable/package.json").is_file(),"pinned MCP and Pi SDK required")
class ActualPiMcpApprovalTest(McpApprovalTest):
    def test_real_approved_mcp_and_replay(self):
        super().test_real_approved_mcp_and_replay()
        pi.until(lambda:any(o["state"]=="completed" and o["artifact_verified"] is True for r in self.server.gateway.planner.pi_runs.values() for o in r["outcomes"]),timeout=15)
    def make_provider(self):
        rpc=pi.SidecarRPC([shutil.which("node"),str(pi.RUNNER)],env={"PATH":os.environ["PATH"],"RIO_PI_STORAGE":str(self.root/"pi"),"RIO_PI_FIXTURE":"1"},cwd=pi.ROOT)
        p=pi.PiPlanProvider(rpc,model_provider="fixture");self.addCleanup(p.close);return p

if __name__=="__main__":unittest.main()

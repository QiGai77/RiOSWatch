"""Real SDK subprocess fixture; no external accounts, network calls or user files."""
import importlib.metadata,json,sys,tempfile,time,unittest
from pathlib import Path
from gateway.mcp_stdio import McpRegistry,McpError
try:SDK=importlib.metadata.version("mcp")=="2.4.1"
except importlib.metadata.PackageNotFoundError:SDK=False
FIXTURE='''from mcp.server import MCPServer
import asyncio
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
def huge(query:str)->str:return "x"*40000
@m.tool()
async def slow(query:str)->str:
    await asyncio.sleep(20)
    return query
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
    def test_real_approved_mcp_and_replay(self):
        self.assertEqual(self.req("/v1/policy/trust",{"actions":["mcp.call"],"confirm":True})[0],400)
        self.assertEqual(self.req("/v1/watch/snapshot")[1]["connectors"]["mcp"],"unverified")
        p=self.plan("echo:RiOS");self.assertFalse((self.root/"calls.log").exists())
        self.assertEqual(self.decision(p,digest="0"*64)[0],409)
        self.assertFalse((self.root/"calls.log").exists())
        code,r=self.decision(p);self.assertEqual(code,200,r);tid=r["proposal"]["task_id"]
        self.wait(tid,"completed")
        meta,raw=self.server.gateway.attachment(tid,tid);self.assertEqual(meta["sha256"],hashlib.sha256(raw).hexdigest())
        self.assertEqual(json.loads(raw),{"tool":"echo","content":["fixture: RiOS"],"structured_content":{"result":"fixture: RiOS"}})
        self.assertEqual(self.decision(p)[1]["proposal"]["task_id"],tid)
        self.assertEqual((self.root/"calls.log").read_text().splitlines(),["RiOS"])
        self.assertEqual(self.req("/v1/watch/snapshot")[1]["connectors"]["mcp"],"verified")
    def test_reject_and_config_drift(self):
        p=self.plan("echo:reject");self.assertEqual(self.decision(p,"reject")[0],200);self.assertFalse((self.root/"calls.log").exists())
        p=self.plan("echo:drift");self.tools["echo"]["tool"]="slow";self.write()
        self.assertEqual(self.decision(p)[0],409);self.assertFalse((self.root/"calls.log").exists())
    def test_cancel_running_mcp(self):
        p=self.plan("slow:stop");code,r=self.decision(p);self.assertEqual(code,200,r);tid=r["proposal"]["task_id"]
        end=time.monotonic()+5
        while time.monotonic()<end and self.server.gateway.task_record(tid)["state"]!="running":time.sleep(.02)
        self.assertEqual(self.server.gateway.task_record(tid)["state"],"running")
        self.assertEqual(self.req("/v1/actions",{"request_id":"mcp-stop","session_epoch":self.epoch,"task_id":tid,"action":"cancel"})[0],200)
        self.wait(tid,"cancelled");self.assertNotIn(tid,self.server.gateway.attachments)

@unittest.skipUnless(SDK and shutil.which("node") and (pi.ROOT/"node_modules/@earendil-works/pi-durable/package.json").is_file(),"pinned MCP and Pi SDK required")
class ActualPiMcpApprovalTest(McpApprovalTest):
    def test_real_approved_mcp_and_replay(self):
        super().test_real_approved_mcp_and_replay()
        pi.until(lambda:any(o["state"]=="completed" and o["artifact_verified"] is True for r in self.server.gateway.planner.pi_runs.values() for o in r["outcomes"]),timeout=15)
    def make_provider(self):
        rpc=pi.SidecarRPC([shutil.which("node"),str(pi.RUNNER)],env={"PATH":os.environ["PATH"],"RIO_PI_STORAGE":str(self.root/"pi"),"RIO_PI_FIXTURE":"1"},cwd=pi.ROOT)
        p=pi.PiPlanProvider(rpc,model_provider="fixture");self.addCleanup(p.close);return p

if __name__=="__main__":unittest.main()

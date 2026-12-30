import hashlib
import json
import tempfile
import time
import unittest
from dataclasses import dataclass
from rio_gateway import Gateway, APIError
from agent_planner import Planner, DeepSeekPlanProvider, tool_schemas, validate_call

class Fixture:
    endpoint="fixture-no-network"
    def __init__(self,result): self.result=result; self.calls=[]
    def choose(self,messages):
        self.calls.append(messages)
        return self.result

class PlannerTest(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory()
        self.g=Gateway(self.tmp.name,"test-only-local-token-xxxxxxxx",step_delay=.01)
        self.now=100
        self.fixture=Fixture({"tool":"gateway_generate","args":{"name":"sample.txt","steps":4}})
        self.p=Planner(self.g,self.fixture,ttl_seconds=5,clock=lambda:self.now,wall=lambda:1000)
    def tearDown(self): self.tmp.cleanup()
    def plan(self,req="plan",message="Generate sample.txt",cid="default"):
        return self.p.plan({"request_id":req,"session_epoch":self.g.epoch,"message":message,"conversation_id":cid})
    def decision(self,prop,decision="approve",req="decision",**kwargs):
        body={"request_id":req,"session_epoch":self.g.epoch,"digest":prop["digest"],"decision":decision}
        body.update(kwargs)
        return self.p.decide(prop["id"],body)
    def assert_code(self,code,action):
        with self.assertRaises(APIError) as ctx: action()
        self.assertEqual(ctx.exception.code,code)
    def test_explicit_approval_creates_real_file_once(self):
        plan=self.plan(); prop=plan["proposal"]
        self.assertEqual(prop["state"],"pending"); self.assertFalse(self.g.tasks)
        self.assertEqual(self.p.snapshot()[0]["digest"],prop["digest"])
        self.assertEqual(self.plan()["proposal"]["id"],prop["id"]); self.assertEqual(len(self.fixture.calls),1)
        self.assert_code("digest_mismatch",lambda:self.decision(prop,digest="0"*64))
        self.assert_code("session_mismatch",lambda:self.decision(prop,session_epoch=0))
        prop["params"]["steps"]=20 # mutate caller object, not actual proposal
        ack=self.decision(prop)["proposal"]; self.assertEqual(ack["state"],"submitted")
        self.assertEqual(ack["params"]["steps"],4)
        self.assertEqual(self.decision(prop)["proposal"]["task_id"],ack["task_id"])
        self.assertEqual(len(self.g.tasks),1)
        self.assert_code("proposal_not_pending",lambda:self.decision(prop,req="other"))
        self.assertEqual(self.p.snapshot(),[])
        until=time.monotonic()+2
        while time.monotonic()<until and self.g.tasks[ack["task_id"]]["state"]!="completed": time.sleep(.02)
        self.assertEqual(self.g.tasks[ack["task_id"]]["state"],"completed")
        meta,data=self.g.attachment(ack["task_id"],ack["task_id"])
        self.assertEqual(meta["sha256"],hashlib.sha256(data).hexdigest())
        self.assertIn(b"block 03",data); self.assertNotIn(b"block 04",data)
    def test_reject_cancel_expire_and_context(self):
        first=self.plan()["proposal"]
        self.assertEqual(self.decision(first,"reject","r")["proposal"]["state"],"rejected")
        second=self.plan("p2","Repeat the previous plan")["proposal"]
        self.assertIn("sample.txt",str(self.fixture.calls[-1]))
        self.assertEqual(self.decision(second,"cancel","c")["proposal"]["state"],"cancelled")
        third=self.plan("p3","Generate sample.txt")["proposal"]
        self.now+=6
        self.assertEqual(self.p.get(third["id"],self.g.epoch)["proposal"]["state"],"expired")
        self.assert_code("proposal_not_pending",lambda:self.decision(third,req="old"))
        self.assertFalse(self.g.tasks)
        self.fixture.result={"text":"Need a filename."}
        self.assertEqual(self.plan("p4","New conversation","different")["text"],"Need a filename.")
        self.assertEqual(len(self.fixture.calls[-1]),1)
    def test_existing_plan_replay_survives_model_disconnect(self):
        proposal=self.plan()["proposal"]
        self.decision(proposal,"reject","reject-offline")
        self.fixture.endpoint=""
        self.assertEqual(self.plan()["proposal"]["state"],"rejected")
        self.assert_code("request_conflict",lambda:self.plan(message="Generate other.txt"))
        self.assert_code("provider_offline",lambda:self.plan("fresh"))
        self.assertEqual(len(self.fixture.calls),1)
        self.assertFalse(self.g.tasks)
        # A decision never re-opens the rejected proposal on reconnection.
        self.fixture.endpoint="fixture-no-network"
        self.assertEqual(self.plan()["proposal"]["state"],"rejected")
        self.assertEqual(self.plan("fresh")["proposal"]["state"],"pending")
        self.assertEqual(len(self.fixture.calls),2)
    def test_allowlist_not_executed_and_offline(self):
        for tool,args in [("shell",{"command":"touch x"}),("gateway_generate",{"name":"../bad","steps":1}),
                          ("gateway_generate",{"name":"sample.txt","steps":True}),("gateway_hash",{"name":"sample.txt","evil":1}),
                          ("pc_read_text",{"name":"sample.exe"}),("gateway_image",{"name":"sample.txt"})]:
            self.fixture.result={"tool":tool,"args":args}
            self.assert_code("invalid_tool_plan",lambda:self.plan("p"+str(len(self.fixture.calls))))
        self.fixture.result={"tool":"gateway_hash","args":{"name":"other.txt"}}
        self.assert_code("unprovided_filename",lambda:self.plan("invent"))
        self.p.provider.endpoint=""
        self.assert_code("provider_offline",lambda:self.plan("offline"))
        self.assertFalse(self.g.tasks)
    def test_explicit_device_coordinate_confirmation(self):
        self.fixture.result={"tool":"android_app_tap","args":{"x":120,"y":240}}
        self.assert_code("unprovided_coordinates",lambda:self.plan("tap1","Tap the app"))
        proposal=self.plan("tap2","Tap x=120 y=240")["proposal"]
        self.assertEqual(proposal["action"],"android.app_tap")
        self.assertIn("x=120,y=240",proposal["scope"])
        self.assertFalse(self.g.tasks)
        self.assert_code("companion_offline",lambda:self.decision(proposal))
        self.decision(proposal,"reject","reject-tap")
        self.fixture.result={"tool":"windows_client_click","args":{"x":-1,"y":240}}
        self.assert_code("invalid_tool_plan",lambda:self.plan("click1","Click x=-1 y=240"))
    def test_companion_handoff_requires_separate_operator(self):
        self.fixture.result={"tool":"pc_read_text","args":{"name":"sample.txt"}}
        prop=self.plan()["proposal"]
        self.assert_code("companion_offline",lambda:self.decision(prop))
        @dataclass(frozen=True)
        class Ref:
            id:str;digest:str;session:str
        class Peer:
            def __init__(self): self.calls=[]
            def propose(self,kind,params):
                self.calls.append((kind,params))
                return Ref("a"*32,"b"*64,"c"*32),{"status":"proposed"}
            def execute(self,*args): raise AssertionError("watch approval must not execute")
        peer=Peer(); self.p.companion=peer
        registrations=[]
        self.g.register_companion=lambda ref,summary,client: registrations.append((ref,summary,client)) or 123
        ack=self.decision(prop)["proposal"]
        self.assertEqual(ack["state"],"awaiting_operator");self.assertEqual(ack["companion_ref"]["id"],"a"*32)
        self.assertEqual(self.decision(prop)["proposal"],ack)
        self.assertEqual(peer.calls,[("pc.read_text",{"name":"sample.txt"})])
        self.assertEqual(ack["task_id"],123); self.assertEqual(len(registrations),1)
        self.assertEqual(registrations[0][1],"pc.read_text")
        self.assertFalse(self.g.tasks)
    def test_companion_registration_failure_is_not_retried(self):
        self.fixture.result={"tool":"pc_capture_rios_frame","args":{}}
        prop=self.plan("p","Capture a RiOS demo frame")["proposal"]
        class Peer:
            calls=0
            def propose(self,*args):
                self.calls+=1
                return type("Ref",(),{"id":"a"*32,"digest":"b"*64,"session":"c"*32})(),{}
        peer=Peer(); self.p.companion=peer
        def fail(*args): raise APIError(429,"task_limit")
        self.g.register_companion=fail
        self.assert_code("companion_registration_unconfirmed",lambda:self.decision(prop))
        self.assert_code("companion_registration_unconfirmed",lambda:self.decision(prop))
        self.assertEqual(peer.calls,1)
        self.assertEqual(self.p.get(prop["id"],self.g.epoch)["proposal"]["state"],"failed")

    def test_ds_wire_single_tool_only(self):
        class Provider:
            endpoint="fixture";model="deepseek-flash"
            def __init__(self): self.multi=False; self.dup=False
            def post(self,path,body,ctype,limit,expected):
                assert path=="/chat/completions"
                payload=json.loads(body)
                assert payload["thinking"]=={"type":"disabled"} and payload["tool_choice"]=="auto"
                assert len(payload["tools"])==9
                args='{"name":"sample.txt","steps":4}' if not self.dup else '{"name":"sample.txt","name":"evil.txt","steps":4}'
                call={"type":"function","function":{"name":"gateway_generate","arguments":args}}
                return json.dumps({"choices":[{"finish_reason":"tool_calls","message":{"tool_calls":[call]*(2 if self.multi else 1)}}]}).encode()
        fake=Provider()
        self.p.provider=DeepSeekPlanProvider(fake)
        prop=self.plan()["proposal"]
        self.assertEqual(prop["params"]["name"],"sample.txt")
        self.decision(prop,"reject","wire-reject")
        fake.multi=True
        self.assert_code("invalid_tool_plan",lambda:self.plan("multi"))
        fake.multi=False; fake.dup=True
        self.assert_code("invalid_tool_plan",lambda:self.plan("duplicate"))
if __name__=="__main__": unittest.main(verbosity=2)

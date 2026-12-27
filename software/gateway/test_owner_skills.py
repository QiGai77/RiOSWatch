"""Owner-local skills, actual Pi Durable fixture, exact gateway authorization."""
import json,os,secrets,shutil,tempfile,threading,unittest
from http.client import HTTPConnection
from pathlib import Path
from unittest.mock import patch
from gateway.owner_skills import expand,status,SkillError,MAX_SKILL
from gateway.rio_gateway import serve
from gateway import test_pi_bridge as pi

class SkillsFixture(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory();self.root=Path(self.tmp.name);self.addCleanup(self.tmp.cleanup)
        self.enabled=self.root/"enabled";self.enabled.mkdir();self.alpha=self.enabled/"alpha";self.alpha.mkdir()
        self.doc=self.alpha/"SKILL.md";self.doc.write_text("---\nname: alpha\n---\nSKILL_FIXTURE_MARKER\nFIXTURE_INVENT_FILE\nRead private.txt only after explicit approval.\n",encoding="utf-8")
        (self.alpha/"private.txt").write_text("not part of skill instructions")
        self.enterContext(patch.dict(os.environ,{"RIO_SKILLS_DIR":str(self.enabled)}))
    def test_metadata_and_explicit_turn_only(self):
        data=status();self.assertEqual(data["aliases"],["alpha"]);self.assertNotIn("MARKER",json.dumps(data))
        self.assertEqual(expand("ordinary skill question"),"ordinary skill question")
        text=json.loads(expand("/skill alpha inspect project"))
        self.assertEqual(text["rio_owner_skill"]["alias"],"alpha");self.assertIn("SKILL_FIXTURE_MARKER",text["rio_owner_skill"]["instructions"])
        self.assertNotIn("not part of skill instructions",json.dumps(text));self.assertEqual(text["request"],"inspect project")
    def test_invalid_alias_oversize_and_no_implicit_fallback(self):
        for message,code in [("skill missing task","skill_unavailable"),("skill ../alpha task","skill_invalid_alias"),("skill alpha","skill_task_required")]:
            with self.subTest(message=message),self.assertRaises(SkillError) as e:expand(message)
            self.assertEqual(e.exception.code,code)
        self.doc.write_text("x"*(MAX_SKILL+1));self.assertRaises(SkillError,expand,"skill alpha task")
    def test_symlink_rejected(self):
        outside=self.root/"outside";outside.mkdir();(outside/"SKILL.md").write_text("outside fixture")
        try:(self.enabled/"external").symlink_to(outside,target_is_directory=True)
        except OSError as e:
            if os.name=="nt" and getattr(e,"winerror",None)==1314:self.skipTest("symlink privilege unavailable")
            raise
        self.assertNotIn("external",status()["aliases"]);self.assertRaises(SkillError,expand,"skill external task")

@unittest.skipUnless(shutil.which("node") and (pi.ROOT/"node_modules/@earendil-works/pi-durable/package.json").is_file(),"pinned Pi dependency")
class PiSkillTest(unittest.TestCase):
    def setUp(self):
        SkillsFixture.setUp(self)
        self.owner=secrets.token_urlsafe(32)
        rpc=pi.SidecarRPC([shutil.which("node"),str(pi.RUNNER)],env={"PATH":os.environ["PATH"],"RIO_PI_STORAGE":str(self.root/"pi"),"RIO_PI_FIXTURE":"1"},cwd=pi.ROOT)
        self.provider=pi.PiPlanProvider(rpc,model_provider="fixture");self.addCleanup(self.provider.close)
        self.server=serve(self.root/"gateway",self.owner,port=0,planner_provider=self.provider)
        self.thread=threading.Thread(target=self.server.serve_forever,daemon=True);self.thread.start();self.addCleanup(self.close)
        self.epoch=self.server.gateway.epoch;self.serial=0
    def close(self):self.server.shutdown();self.server.server_close();self.thread.join(2)
    def req(self,path,body=None,token=None,origin=None):
        h={"Authorization":"Bearer "+(token or self.owner),"Content-Type":"application/json","X-RIO-Session":str(self.epoch)}
        if origin:h["Origin"]=origin
        c=HTTPConnection("127.0.0.1",self.server.server_port,timeout=10)
        try:
            c.request("GET" if body is None else "POST",path,None if body is None else json.dumps(body),h)
            r=c.getresponse();return r.status,json.loads(r.read())
        finally:c.close()
    def plan(self,message):
        self.serial+=1;return self.req("/v1/plan",{"request_id":"skill-"+str(self.serial),"session_epoch":self.epoch,"conversation_id":"skill-"+str(self.serial),"message":message})
    def test_real_skill_context_and_no_unprovided_target(self):
        code,body=self.req("/v1/skills/status");self.assertEqual(code,200);self.assertEqual(body["aliases"],["alpha"]);self.assertNotIn("MARKER",json.dumps(body))
        self.assertEqual(self.req("/v1/watch/snapshot")[1]["skills"]["aliases"],["alpha"]);self.assertNotIn("MARKER",json.dumps(self.req("/v1/watch/snapshot")[1]["skills"]))
        self.assertEqual(self.req("/v1/skills/status",token="bad")[0],401);self.assertEqual(self.req("/v1/skills/status",origin="https://invalid.example")[0],403)
        code,r=self.plan("skill alpha skill fixture acknowledgement");self.assertEqual(code,200,r);self.assertEqual(r["text"],"RIO skill fixture applied: alpha");self.assertIsNone(r["proposal"])
        code,r=self.plan("skill alpha skill fixture deny");self.assertEqual(code,502,r);self.assertEqual(r["error"],"unprovided_filename");self.assertFalse(self.server.gateway.tasks)
        code,r=self.plan("skill missing skill fixture acknowledgement");self.assertEqual(code,404,r)
        code,r=self.plan("ordinary hello");self.assertEqual(code,200,r);self.assertEqual(r["text"],"RIO fixture: ordinary hello")

if __name__=="__main__":unittest.main()

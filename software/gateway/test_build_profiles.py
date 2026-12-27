"""Real localhost Connect process and C compiler, with owner approval on both ends.

No real accounts, model API calls, user files or physical watch required. The
same suite is repeated through the actual Pi Durable faux provider when the
pinned Node dependencies are installed.
"""
import json
import os
from pathlib import Path
import shutil
import unittest
from unittest.mock import patch
import time

from gateway import test_connect_v2 as existing
from gateway import test_pi_bridge as pi

class FixtureProvider:
    endpoint="fixture"
    model_provider="fixture"
    def choose_scoped(self,messages,**kwargs):
        # Deliberately propose an invented target for a negative authorization test.
        target=messages[-1]["content"].split(" ",1)[-1] if messages[-1]["content"].startswith("build ") else "app/debug"
        return {"pi_action":"build.project","pi_target":target}

@unittest.skipUnless(shutil.which("cc") and os.name!="nt","POSIX compiler fixture")
class BuildProfiles(unittest.TestCase):
    req=existing.ConnectTests.req
    approve=existing.ConnectTests.approve
    local=existing.ConnectTests.local
    task=existing.ConnectTests.task
    wait_task=existing.ConnectTests.wait_task
    raw=existing.ConnectTests.raw

    def setUp(self):
        existing.ConnectTests.setUp(self)
        self.addCleanup(existing.ConnectTests.tearDown,self)
        self.config=self.root/"profiles.json"
        self.profiles={
            "app/debug":{"workspace":"project","argv":["cc","main.c","-o","app"],"cwd":".","timeout":8},
            "app/fail":{"workspace":"project","argv":["cc","broken.c","-o","bad"],"cwd":".","timeout":8},
            "app/slow":{"workspace":"project","argv":["shutil-do-not-use"],"cwd":".","timeout":8},
        }
        # Use a fixed native fixture executable, not a shell command or model-selected argv.
        self.profiles["app/slow"]["argv"]=["sleep","15"];self.profiles["app/slow"]["timeout"]=20
        self.write_config()
        self.enterContext(patch.dict(os.environ,{"RIO_BUILD_PROFILES":str(self.config)}))
        (self.project/"main.c").write_text("int main(void){return 0;}\n")
        (self.project/"broken.c").write_text("not valid C!\n")
        self.install_provider()

    def install_provider(self):
        self.g.gateway.planner.provider=FixtureProvider()

    def write_config(self):
        self.config.write_text(json.dumps(self.profiles))
        self.config.chmod(0o600)

    def plan_build(self,target,text=None,expected=200):
        self.serial+=1
        status,result=self.req("/v1/plan",{"request_id":"build-"+str(self.serial),"session_epoch":self.epoch,"conversation_id":"build","message":text or "build "+target})
        self.assertEqual(status,expected,result)
        if expected==200:
            p=result["proposal"]
            self.assertEqual(p["action"],"build.project")
            self.assertEqual(p["state"],"pending")
            self.assertNotIn("auto_approved",result)
            self.assertIn(target,p["scope"])
            return p
        return result

    def test_compile_nonzero_stop_replay_reconnect(self):
        self.assertEqual(self.req("/v1/policy/trust",{"actions":["build.project"],"confirm":True})[0],400)
        p=self.plan_build("app/debug")
        self.assertIn('["cc","main.c","-o","app"]',p["scope"])
        self.assertFalse(self.bridge.jobs)
        self.assertFalse((self.project/"app").exists())
        self.assertEqual(self.req(f"/v1/proposals/{p['id']}/decision",{"request_id":"wrong","session_epoch":self.epoch,"digest":"0"*64,"decision":"approve"})[0],409)
        approved,body=self.approve(p);tid=approved["task_id"]
        self.assertEqual(self.task(tid)["state"],"queued")
        self.assertFalse((self.project/"app").exists())
        self.local(approved)
        self.wait_task(tid,"completed")
        self.assertTrue((self.project/"app").is_file())
        _,raw=self.raw(tid)
        self.assertEqual(json.loads(raw)["result"]["exit_code"],0)
        self.assertEqual(self.req(f"/v1/proposals/{p['id']}/decision",body)[1]["proposal"]["task_id"],tid)
        self.assertEqual(len(self.bridge.jobs),1)
        # Same authenticated epoch after a transport reconnect still returns the same result.
        self.assertEqual(self.req("/v1/snapshot")[0],200)
        self.assertEqual(self.raw(tid)[1],raw)
        self.after_task()

        approved,_=self.approve(self.plan_build("app/fail"));self.local(approved)
        self.wait_task(approved["task_id"],"failed")
        output=json.loads(self.raw(approved["task_id"])[1])
        self.assertNotEqual(output["result"]["exit_code"],0);self.assertTrue(output["stderr"])
        self.after_task()
        approved,_=self.approve(self.plan_build("app/slow"));self.local(approved)
        deadline=time.monotonic()+6
        while time.monotonic()<deadline and self.task(approved["task_id"])["state"]!="running":time.sleep(.05)
        self.assertEqual(self.task(approved["task_id"])["state"],"running")
        self.assertEqual(self.req("/v1/actions",{"request_id":"stop-build","session_epoch":self.epoch,"task_id":approved["task_id"],"action":"cancel"})[0],200)
        self.wait_task(approved["task_id"],"cancelled")
        self.assertEqual(len(self.bridge.jobs),3)

    def after_task(self):
        pass

    def test_unknown_invented_changed_and_revoked(self):
        self.plan_build("app/unknown",expected=403)
        self.plan_build("app/debug",text="compile something",expected=502)
        self.plan_build("app/debug",text="Do not build app/debug",expected=502)
        p=self.plan_build("app/debug")
        self.profiles["app/debug"]["argv"]=["cc","main.c","-o","changed"]
        self.write_config()
        status,result=self.req(f"/v1/proposals/{p['id']}/decision",{"request_id":"changed","session_epoch":self.epoch,"digest":p["digest"],"decision":"approve"})
        self.assertEqual(status,409,result)
        self.assertFalse(self.bridge.jobs)
        self.after_task()
        p=self.plan_build("app/debug")
        self.assertEqual(self.req("/v1/connect/disconnect",{})[0],200)
        self.assertEqual(self.req(f"/v1/proposals/{p['id']}/decision",{"request_id":"revoked","session_epoch":self.epoch,"digest":p["digest"],"decision":"approve"})[0],409)
        self.assertFalse(self.bridge.jobs)

    def test_shell_profile_rejected(self):
        self.profiles["app/debug"]["argv"]=["bash","main.c"]
        self.write_config()
        self.plan_build("app/debug",expected=503)
        self.assertFalse(self.bridge.jobs)

@unittest.skipUnless(shutil.which("node") and (pi.ROOT/"node_modules/@earendil-works/pi-durable/package.json").is_file() and shutil.which("cc") and os.name!="nt","pinned Pi dependencies/compiler not installed")
class ActualPiBuildProfiles(BuildProfiles):
    def install_provider(self):
        env={"PATH":os.environ["PATH"],"RIO_PI_STORAGE":str(self.root/"pi"),"RIO_PI_FIXTURE":"1"}
        rpc=pi.SidecarRPC([shutil.which("node"),str(pi.RUNNER)],env=env,cwd=pi.ROOT)
        self.provider=pi.PiPlanProvider(rpc,model_provider="fixture")
        self.g.gateway.planner.provider=self.provider
        self.addCleanup(self.provider.close)
    def after_task(self):
        pi.until(lambda: not any(r["state"] in ("awaiting_approval","running") for r in self.g.gateway.planner.pi_runs.values()),timeout=15)
    def test_unknown_invented_changed_and_revoked(self):
        # The faux model returns ordinary text on "compile something"; the
        # gateway-invention rejection is tested by the separate fake provider.
        self.plan_build("app/unknown",expected=403)
        p=self.plan_build("app/debug")
        self.profiles["app/debug"]["argv"]=["cc","main.c","-o","changed"];self.write_config()
        status,_=self.req(f"/v1/proposals/{p['id']}/decision",{"request_id":"changed","session_epoch":self.epoch,"digest":p["digest"],"decision":"approve"})
        self.assertEqual(status,409)
        self.assertFalse(self.bridge.jobs)
        self.after_task()

if __name__=="__main__": unittest.main()

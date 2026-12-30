"""Long-use and cancellation regressions, no API credentials or external I/O."""
import http.client
import os
from contextlib import contextmanager
import json
import tempfile
import threading
import time
import unittest
from pathlib import Path
from gateway.rio_gateway import APIError, Gateway, MAX_TASKS, MAX_REQUESTS, serve
from gateway.agent_planner import MAX_PLANS, MAX_PROPOSALS
from gateway.agent_v2.engine import Engine
from gateway.phone_link import PhoneLink, SESSION_TTL, HEARTBEAT_TTL, ABSOLUTE_TTL

class Fixture:
    endpoint="fixture-no-network"
    available=True
    def __init__(self,result=None):self.result=result or {"text":"ok"};self.calls=0
    def choose(self,messages):
        self.calls+=1
        return self.result
    def chat(self,messages):
        self.calls+=1
        return "ok"

def partial_artifact_open(original,taskdir,mode,seen):
    """Write real bytes to disk, then simulate a short write or disk-full error."""
    def opened(path,*args,**kwargs):
        f=original(path,*args,**kwargs)
        if path.parent!=taskdir or not args or args[0]!="xb":return f
        class BrokenWriter:
            def __enter__(self):return self
            def __exit__(self,*exc):return f.__exit__(*exc)
            def fileno(self):return f.fileno()
            def write(self,raw):
                seen.append(path.name)
                n=f.write(raw[:3])
                if mode=="raise":raise OSError("synthetic disk full")
                if mode=="corrupt":
                    f.write(b"X"*(len(raw)-3))
                    return len(raw)
                return n
        return BrokenWriter()
    return opened

@contextmanager
def archive_storage_fault(part,final,mode):
    """Write actual malformed archive bytes or inject real path collisions."""
    from unittest.mock import patch
    original=Path.open;original_os=os.open;original_fd=os.fdopen
    seen=[];fds=set()
    def matches(path):
        path=Path(path)
        return path==part or (path.parent==final.parent and path.name.startswith(".archive-"+final.name+"-") and path.name.endswith(".part"))
    def prepare(actual):
        seen.append(actual)
        if mode in ("part","final"):
            with original(actual if mode=="part" else final,"xb") as f:f.write(b"existing private archive")
    def writer(f):
        if mode not in ("short","corrupt","raise"):return f
        class BrokenWriter:
            def __enter__(self):return self
            def __exit__(self,*exc):f.close()
            def fileno(self):return f.fileno()
            def write(self,raw):
                if mode=="corrupt":return f.write(("X" if isinstance(raw,str) else b"X")*len(raw))
                n=f.write(raw[:max(0,len(raw)-1)])
                if mode=="raise":raise OSError("synthetic archive disk full")
                return n
        return BrokenWriter()
    def opened(path,*args,**kwargs):
        if matches(path) and args and args[0]=="w":
            prepare(path);return writer(original(path,*args,**kwargs))
        return original(path,*args,**kwargs)
    def osopened(path,*args,**kwargs):
        if isinstance(path,(str,os.PathLike)) and matches(path) and args and args[0]&os.O_EXCL:
            prepare(Path(path));fd=original_os(path,*args,**kwargs);fds.add(fd);return fd
        return original_os(path,*args,**kwargs)
    def fdopened(fd,*args,**kwargs):
        f=original_fd(fd,*args,**kwargs)
        if fd not in fds:return f
        fds.remove(fd);return writer(f)
    with patch.object(Path,"open",opened),patch.object(os,"open",side_effect=osopened),patch.object(os,"fdopen",side_effect=fdopened):
        yield seen

@contextmanager
def settings_storage_fault(prefix,mode,wrong=None):
    """Actual mkstemp and disk writes, scoped to one private settings stage."""
    from unittest.mock import patch
    original_temp=tempfile.mkstemp;original_fd=os.fdopen
    seen=[];fds={}
    sentinel=b"another private file"
    def opened(*args,**kwargs):
        fd,path=original_temp(*args,**kwargs)
        if kwargs.get("prefix")==prefix:
            seen.append(Path(path));fds[fd]=Path(path)
        return fd,path
    def fdopened(fd,*args,**kwargs):
        f=original_fd(fd,*args,**kwargs)
        if fd not in fds:return f
        path=fds.pop(fd);written=[]
        class BrokenWriter:
            def __enter__(self):return self
            def __exit__(self,*exc):
                if mode=="wrong" and written and isinstance(written[0],str) and exc[0] is None:
                    intended="".join(written)
                    if len(intended.encode("utf-8"))!=len(wrong):raise AssertionError("wrong fixture length")
                    f.write(wrong.decode("utf-8"))
                f.close()
            def fileno(self):return f.fileno()
            def write(self,raw):
                if mode=="wrong":
                    written.append(raw)
                    if isinstance(raw,str):return len(raw)
                    if len(raw)!=len(wrong):raise AssertionError("wrong fixture length")
                    return f.write(wrong)
                n=f.write(raw[:max(0,len(raw)-1)])
                if mode=="replace":
                    f.close();other=path.with_name(path.name+"-replacement")
                    other.write_bytes(sentinel);other.replace(path)
                    raise OSError("synthetic replaced temp")
                if mode=="raise":raise OSError("synthetic disk full")
                return n
        return BrokenWriter()
    with patch.object(tempfile,"mkstemp",side_effect=opened),patch.object(os,"fdopen",side_effect=fdopened):
        yield seen

class ShutdownTests(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory()
        self.token="shutdown-fixture-owner-token-xxxx"
        self.server=serve(self.tmp.name,self.token,port=0,step_delay=.04)
        self.g=self.server.gateway
        self.thread=threading.Thread(target=self.server.serve_forever,daemon=True);self.thread.start()
        self.closed=False
    def close_server(self):
        if not self.closed:
            self.server.shutdown();self.server.server_close();self.thread.join(2);self.closed=True
    def tearDown(self):
        self.close_server()
        # On a failing baseline, wake any leaked local worker before removal
        # of its synthetic workspace; never touch a real device.
        with self.g.cv:
            for t in self.g.tasks.values():
                if t["state"] in ("queued","running","paused") and t["kind"]=="files":
                    t["state"]="cancelled"
            self.g.cv.notify_all()
        self.g.cv.acquire()
        try:self.g.cv.wait_for(lambda:not self.g.live_workers,timeout=2)
        finally:self.g.cv.release()
        self.tmp.cleanup()
    def post(self,path,body):
        c=http.client.HTTPConnection("127.0.0.1",self.server.server_port,timeout=3)
        try:
            c.request("POST",path,json.dumps(body),{"Authorization":"Bearer "+self.token,"Content-Type":"application/json","X-RIO-Session":str(self.g.epoch)})
            r=c.getresponse();data=json.loads(r.read())
            self.assertIn(r.status,(200,201),data);return data
        finally:c.close()
    def submit(self,rid,steps=20):
        return self.post("/v1/tasks",{"request_id":rid,"kind":"generate","name":"audit.txt","steps":steps})["task_id"]
    def wait_exit(self,tid,timeout=3):
        until=time.monotonic()+timeout
        while tid in self.g.live_workers and time.monotonic()<until:time.sleep(.01)
        return tid not in self.g.live_workers
    def archive_http(self,path,body=None,extra_headers=None):
        c=http.client.HTTPConnection("127.0.0.1",self.server.server_port,timeout=3)
        try:
            headers={"Authorization":"Bearer "+self.token,"Content-Type":"application/json","X-RIO-Session":str(self.g.epoch)}
            headers.update(extra_headers or {})
            c.request("GET" if body is None else "POST",path,None if body is None else json.dumps(body),headers)
            r=c.getresponse();raw=r.read()
            return r.status,json.loads(raw) if r.getheader("Content-Type")=="application/json" else raw
        finally:c.close()

    @contextmanager
    def _busy_receipt_read(self, ledger, attempt=3):
        """Simulate a transient SQLite read lock after a durable reservation."""
        import sqlite3
        from unittest.mock import patch
        original=ledger._row
        calls=0
        def read(rid):
            nonlocal calls
            calls+=1
            if calls==attempt:
                error=sqlite3.OperationalError("synthetic busy during receipt publication")
                error.sqlite_errorcode=sqlite3.SQLITE_BUSY
                raise error
            return original(rid)
        with patch.object(ledger,"_row",side_effect=read):
            yield
        self.assertGreaterEqual(calls,attempt)

    def test_submit_receipt_survives_busy_ledger_after_task_created(self):
        body={"request_id":"submit-busy-receipt","kind":"generate","name":"audit.txt","steps":1}
        with self._busy_receipt_read(self.g.requests):
            first=self.g.submit(body)
        self.assertEqual(self.g.submit(body),first)
        self.assertEqual(len(self.g.tasks),1)
        self.assertTrue(self.wait_exit(first["task_id"]))
        self.assertEqual(self.g.task_record(first["task_id"])["state"],"completed")

    def test_planner_decision_receipt_survives_busy_ledger_after_dispatch(self):
        self.g.planner.provider=Fixture({"tool":"gateway_generate","args":{"name":"audit.txt","steps":1}})
        epoch=self.g.epoch
        proposal=self.post("/v1/plan",{"request_id":"decision-busy-plan","session_epoch":epoch,"message":"Generate audit.txt","conversation_id":"fixture"})["proposal"]
        body={"request_id":"decision-busy-receipt","session_epoch":epoch,"digest":proposal["digest"],"decision":"approve"}
        with self._busy_receipt_read(self.g.planner.requests):
            first=self.g.planner.decide(proposal["id"],body)
        replay=self.g.planner.decide(proposal["id"],body)
        # Planner reprojects remaining expiry time while retaining task and digest.
        expected={k:v for k,v in first["proposal"].items() if k!="expires_in_ms"}
        self.assertEqual({k:v for k,v in replay["proposal"].items() if k!="expires_in_ms"},expected)
        self.assertEqual(len(self.g.tasks),1)
        self.assertTrue(self.wait_exit(first["proposal"]["task_id"]))
        self.assertEqual(self.g.task_record(first["proposal"]["task_id"])["state"],"completed")

    def test_planner_failed_dispatch_receipt_survives_busy_ledger(self):
        from unittest.mock import patch
        from gateway import agent_planner
        self.g.planner.provider=Fixture({"tool":"gateway_generate","args":{"name":"audit.txt","steps":1}})
        epoch=self.g.epoch
        proposal=self.post("/v1/plan",{"request_id":"decision-busy-failure-plan","session_epoch":epoch,"message":"Generate audit.txt","conversation_id":"fixture"})["proposal"]
        body={"request_id":"decision-busy-failure","session_epoch":epoch,"digest":proposal["digest"],"decision":"approve"}
        with patch.object(agent_planner,"execute_approved_proposal",side_effect=APIError(503,"fixture_dispatch_failure")) as dispatch:
            with self._busy_receipt_read(self.g.planner.requests):
                with self.assertRaises(APIError) as first:
                    self.g.planner.decide(proposal["id"],body)
            with self.assertRaises(APIError) as replay:
                self.g.planner.decide(proposal["id"],body)
            self.assertEqual(dispatch.call_count,1)
        self.assertEqual((first.exception.status,first.exception.code),(503,"fixture_dispatch_failure"))
        self.assertEqual((replay.exception.status,replay.exception.code),(503,"fixture_dispatch_failure"))
        self.assertFalse(self.g.tasks)

    def test_planner_text_receipt_survives_busy_ledger_after_model_result(self):
        provider=Fixture({"text":"fixture answer"})
        self.g.planner.provider=provider
        body={"request_id":"text-busy","session_epoch":self.g.epoch,"message":"Explain fixtures","conversation_id":"fixture"}
        # Third read is the post-provider cancellation fence for a text turn.
        with self._busy_receipt_read(self.g.planner.requests):
            first=self.g.planner.plan(body)
        self.assertEqual(first["text"],"fixture answer")
        self.assertEqual(self.g.planner.plan(body),first)
        self.assertEqual(provider.calls,1)
        self.assertEqual([m["role"] for m in self.g.planner.histories["fixture"]],["user","assistant"])

    def test_planner_proposal_receipt_survives_busy_ledger_after_creation(self):
        provider=Fixture({"tool":"gateway_generate","args":{"name":"audit.txt","steps":1}})
        self.g.planner.provider=provider
        body={"request_id":"proposal-busy","session_epoch":self.g.epoch,"message":"Generate audit.txt","conversation_id":"fixture"}
        # The proposal creation fence is the third read; the next publishes its receipt.
        with self._busy_receipt_read(self.g.planner.requests,attempt=4):
            first=self.g.planner.plan(body)
        replay=self.g.planner.plan(body)
        self.assertEqual(first["proposal"]["id"],replay["proposal"]["id"])
        self.assertEqual(first["proposal"]["digest"],replay["proposal"]["digest"])
        self.assertEqual(len(self.g.planner.proposals),1)
        self.assertEqual(first["proposal"]["state"],"pending")
        self.assertFalse(self.g.tasks)
        self.assertEqual(provider.calls,1)

    def test_cancelled_model_text_never_enters_history(self):
        from unittest.mock import patch
        provider=Fixture({"text":"late cancelled answer"})
        entered=threading.Event();release=threading.Event()
        original=provider.choose
        def choose(messages):
            entered.set()
            if not release.wait(2):raise AssertionError("fixture release timed out")
            return original(messages)
        self.g.planner.provider=provider
        body={"request_id":"late-text","session_epoch":self.g.epoch,"message":"Explain fixtures","conversation_id":"fixture"}
        result=[]
        with patch.object(provider,"choose",side_effect=choose):
            worker=threading.Thread(target=lambda:result.append(self.archive_http("/v1/plan",body)),daemon=True)
            worker.start()
            try:
                self.assertTrue(entered.wait(1))
                code,cancel=self.archive_http("/v1/plan/cancel",{"request_id":body["request_id"],"session_epoch":self.g.epoch})
                self.assertEqual((code,cancel["status"]),(200,"cancelled"))
            finally:
                release.set();worker.join(3)
        self.assertFalse(worker.is_alive())
        self.assertEqual((result[0][0],result[0][1].get("error")),(409,"plan_cancelled"))
        self.assertEqual(self.g.planner.histories["fixture"],[])
        self.assertEqual(self.archive_http("/v1/plan",body),result[0])

    def test_planner_invalid_model_receipt_survives_busy_ledger(self):
        provider=Fixture({"unexpected":"fixture"})
        self.g.planner.provider=provider
        body={"request_id":"model-busy-error","session_epoch":self.g.epoch,"message":"Explain fixtures","conversation_id":"fixture"}
        with self._busy_receipt_read(self.g.planner.requests):
            with self.assertRaises(APIError) as first:
                self.g.planner.plan(body)
        with self.assertRaises(APIError) as replay:
            self.g.planner.plan(body)
        self.assertEqual((first.exception.status,first.exception.code),(502,"invalid_tool_plan"))
        self.assertEqual((replay.exception.status,replay.exception.code),(502,"invalid_tool_plan"))
        self.assertEqual(provider.calls,1)
        self.assertFalse(self.g.planner.busy)

    def test_watch_profile_failed_save_receipt_survives_busy_ledger(self):
        import sqlite3
        from unittest.mock import patch
        from gateway import watch_profile
        body=self.profile_request("profile-busy-error","Never saved")
        ledger=self.g.planner.requests
        original=ledger._row
        failed=False
        injected=False
        def fail_save(*args,**kwargs):
            nonlocal failed
            failed=True
            raise OSError("synthetic settings disk failure")
        def read(rid):
            nonlocal injected
            if failed and not injected:
                injected=True
                error=sqlite3.OperationalError("synthetic busy after preferences save failure")
                error.sqlite_errorcode=sqlite3.SQLITE_BUSY
                raise error
            return original(rid)
        with patch.object(watch_profile,"save_preferences",side_effect=fail_save) as save,patch.object(ledger,"_row",side_effect=read):
            first=self.archive_http("/v1/watch/profile",body)
            self.assertEqual(self.archive_http("/v1/watch/profile",body),first)
            self.assertEqual(save.call_count,1)
        self.assertTrue(injected)
        self.assertEqual((first[0],first[1].get("error")),(400,"profile_rejected"))
        self.assertFalse(self.g.planner.watch_preferences)

    def test_watch_preferences_receipt_survives_busy_ledger_after_save(self):
        import sqlite3
        from unittest.mock import patch
        from gateway import watch_profile
        body=self.profile_request("profile-busy-receipt","Committed")
        ledger=self.g.planner.requests
        original=ledger._row
        save=watch_profile.save_preferences
        saved=False
        injected=False
        def save_then_busy(*args,**kwargs):
            nonlocal saved
            save(*args,**kwargs)
            saved=True
        def read(rid):
            nonlocal injected
            if saved and not injected:
                injected=True
                error=sqlite3.OperationalError("synthetic busy after preferences saved")
                error.sqlite_errorcode=sqlite3.SQLITE_BUSY
                raise error
            return original(rid)
        with patch.object(watch_profile,"save_preferences",side_effect=save_then_busy),patch.object(ledger,"_row",side_effect=read):
            first=self.archive_http("/v1/watch/profile",body)
        self.assertTrue(injected)
        self.assertEqual(first[0],200,first)
        self.assertEqual(self.archive_http("/v1/watch/profile",body),first)
        self.assertEqual(self.g.planner.watch_preferences["name"],"Committed")

    def profile_request(self,rid,name="Fixture",cid="watch-profile",voice="stella"):
        return {"request_id":rid,"session_epoch":self.g.epoch,"conversation_id":cid,
                "message":"preferences\n"+name+"\nzh\nPersonal assistant\nConcise\n"+voice}

    def test_watch_profile_lost_response_does_not_restore_old_preferences(self):
        from gateway.watch_profile import load_preferences
        first=self.profile_request("profile-old","Old",voice="stella")
        second=self.profile_request("profile-new","New",voice="tide")
        original=self.archive_http("/v1/watch/profile",first)
        self.assertEqual(original[0],200)
        self.assertEqual(self.archive_http("/v1/watch/profile",second)[0],200)
        self.assertEqual(self.archive_http("/v1/watch/profile",first),original)
        self.assertEqual((self.g.planner.watch_preferences["name"],self.g.watch_voice,load_preferences(self.g.profile_dir)["name"]),
                         ("New","tide","New"))

    def test_watch_profile_same_identity_cannot_change_payload(self):
        first=self.profile_request("profile-shared","Original")
        self.assertEqual(self.archive_http("/v1/watch/profile",first)[0],200)
        changed=dict(first,message=first["message"].replace("Original","Changed"))
        code,res=self.archive_http("/v1/watch/profile",changed)
        self.assertEqual((code,res.get("error"),self.g.planner.watch_preferences["name"]),(409,"request_conflict","Original"))

    def test_watch_profile_rejects_missing_extra_identity_and_origin(self):
        first=self.profile_request("profile-valid")
        invalid=[({k:v for k,v in first.items() if k!="request_id"},{},400),
                 ({**first,"extra":"unexpected"},{},400),
                 ({**first,"request_id":"invalid id"},{},400),
                 (first,{"Origin":"https://foreign.example"},403)]
        for data,headers,want in invalid:
            with self.subTest(status=want,fields=list(data)):
                self.assertEqual(self.archive_http("/v1/watch/profile",data,headers)[0],want)
        self.assertFalse(self.g.planner.profiles)
        self.assertFalse(self.g.planner.watch_preferences)

    def test_watch_profile_cancel_before_dispatch_does_not_apply(self):
        body=self.profile_request("cancel-profile","Never")
        code,cancel=self.archive_http("/v1/plan/cancel",{"request_id":body["request_id"],"session_epoch":self.g.epoch})
        self.assertEqual((code,cancel["status"]),(200,"cancelled"))
        code,result=self.archive_http("/v1/watch/profile",body)
        self.assertEqual((code,result.get("error"),self.g.planner.watch_preferences),(409,"plan_cancelled",{}))

    def test_watch_profile_failed_save_does_not_leak_capacity(self):
        from unittest.mock import patch
        original=os.replace;target=self.g.profile_dir/"watch-preferences.json";calls=[]
        def failing(source,dest,*args,**kwargs):
            if Path(dest)==target:calls.append(1);raise OSError("synthetic settings storage unavailable")
            return original(source,dest,*args,**kwargs)
        with patch.object(os,"replace",side_effect=failing):
            for i in range(16):
                self.assertEqual(self.archive_http("/v1/watch/profile",self.profile_request(f"failed-profile-{i}",cid=f"watch-failed-{i}"))[0],400)
        self.assertEqual(len(calls),16)
        leaked=len(self.g.planner.profiles)
        code,_=self.archive_http("/v1/watch/profile",self.profile_request("fresh-profile",cid="watch-fresh"))
        self.assertEqual((leaked,code),(0,200))
        self.assertEqual(self.g.planner.watch_preferences["name"],"Fixture")

    def test_global_preferences_do_not_exhaust_reconnect_scope_slots(self):
        from gateway.watch_profile import load_preferences
        statuses=[]
        for i in range(20):
            body=self.profile_request(f"reconnect-prefs-{i}",name=f"Owner{i}",cid=f"watch-reconnect-{i}")
            statuses.append(self.archive_http("/v1/watch/profile",body)[0])
        self.assertEqual((statuses,len(self.g.planner.profiles),load_preferences(self.g.profile_dir).get("name")),
                         ([200]*20,0,"Owner19"))

    def test_global_preferences_latest_style_applies_to_old_watch_scope(self):
        captured=[]
        class Recorder(Fixture):
            def choose(self,messages):captured.append(messages[-1]["content"]);return {"text":"fixture"}
        self.g.planner.provider=Recorder()
        first=self.profile_request("scope-old-prefs","Old",cid="watch-old-scope")
        latest=self.profile_request("scope-new-prefs","Latest",cid="watch-new-scope")
        self.assertEqual(self.archive_http("/v1/watch/profile",first)[0],200)
        self.assertEqual(self.archive_http("/v1/watch/profile",latest)[0],200)
        self.assertEqual(self.archive_http("/v1/plan",{"request_id":"old-scope-chat","session_epoch":self.g.epoch,
                       "conversation_id":"watch-old-scope","message":"Explain fixture topic"})[0],200)
        self.assertEqual(len(captured),1)
        self.assertIn('display name "Latest"',captured[0])
        self.assertNotIn('display name "Old"',captured[0])

    def test_global_preferences_save_with_full_explicit_scope_slots(self):
        captured=[]
        class Recorder(Fixture):
            def choose(self,messages):captured.append(messages[-1]["content"]);return {"text":"fixture"}
        self.g.planner.provider=Recorder()
        for i in range(16):
            body=self.profile_request(f"style-{i}",cid=f"watch-style-{i}")
            body["message"]="style\nCode reviewer\nDetailed\ntide"
            self.assertEqual(self.archive_http("/v1/watch/profile",body)[0],200)
        before={cid:dict(profile) for cid,profile in self.g.planner.profiles.items()}
        latest=self.profile_request("full-capacity-global","Global",cid="watch-new-global")
        self.assertEqual((self.archive_http("/v1/watch/profile",latest)[0],self.g.planner.profiles),(200,before))
        # A still-explicit old scope's style remains intact.
        self.assertEqual(self.archive_http("/v1/plan",{"request_id":"style-chat","session_epoch":self.g.epoch,
                       "conversation_id":"watch-style-0","message":"Explain fixture topic"})[0],200)
        self.assertIn("Code reviewer",captured[-1]);self.assertNotIn("display name",captured[-1])
        # The owner explicitly saves global prefs on that scope: discard only
        # its style override, release the style-only slot, use global fallback.
        body=self.profile_request("style-to-global","Current",cid="watch-style-0")
        self.assertEqual(self.archive_http("/v1/watch/profile",body)[0],200)
        self.assertNotIn("watch-style-0",self.g.planner.profiles)
        self.assertEqual(len(self.g.planner.profiles),15)
        self.assertEqual(self.archive_http("/v1/plan",{"request_id":"global-chat","session_epoch":self.g.epoch,
                       "conversation_id":"watch-style-0","message":"Explain fixture next topic"})[0],200)
        self.assertIn('display name "Current"',captured[-1])

    def _assert_preference_save_fault(self,mode):
        from gateway.watch_profile import load_preferences
        old=self.profile_request("prefs-old","Old",voice="stella")
        intended=self.profile_request("prefs-new","New",voice="tide")
        self.assertEqual(self.archive_http("/v1/watch/profile",old)[0],200)
        target=self.g.profile_dir/"watch-preferences.json"
        oldbytes=target.read_bytes();oldcfg=load_preferences(self.g.profile_dir)
        wrong={**oldcfg,"name":"Bad","voice":"tide"}
        wrongbytes=json.dumps(wrong,ensure_ascii=False).encode()
        with settings_storage_fault(".watch-pref-",mode,wrongbytes) as seen:
            code,res=self.archive_http("/v1/watch/profile",intended)
        self.assertEqual(len(seen),1)
        leftovers=seen[0].read_bytes() if seen[0].exists() else None
        self.assertEqual((code,res.get("error"),self.g.planner.watch_preferences,load_preferences(self.g.profile_dir),
                          target.read_bytes()==oldbytes,leftovers),(400,"profile_rejected",oldcfg,oldcfg,True,
                          b"another private file" if mode=="replace" else None))
        self.assertEqual(self.g.watch_voice,"stella")
        self.assertEqual(self.archive_http("/v1/watch/profile",intended)[0],400)
        # A new explicit Save request after storage recovery commits once.
        self.assertEqual(self.archive_http("/v1/watch/profile",{**intended,"request_id":"prefs-retry"})[0],200)
        self.assertEqual(load_preferences(self.g.profile_dir)["name"],"New")
        self.assertEqual(self.g.watch_voice,"tide")
        if os.name!="nt":self.assertEqual(target.stat().st_mode&0o777,0o600)
        if mode=="replace":self.assertEqual(seen[0].read_bytes(),b"another private file")

    def test_preference_short_save_preserves_authorized_config(self):self._assert_preference_save_fault("short")
    def test_preference_equal_length_wrong_json_preserves_config(self):self._assert_preference_save_fault("wrong")
    def test_preference_disk_full_preserves_config(self):self._assert_preference_save_fault("raise")
    def test_preference_failed_temp_replacement_preserves_owner_file(self):self._assert_preference_save_fault("replace")

    def _assert_trust_save_fault(self,mode):
        old={"actions":["hash"],"confirm":True}
        intended={"actions":["github.repos"],"confirm":True}
        self.assertEqual(self.archive_http("/v1/policy/trust",old)[0],200)
        target=self.g.planner._trust_path;oldbytes=target.read_bytes()
        wrong=json.dumps(["gmail.search"]).encode()
        self.assertEqual(len(wrong),len(json.dumps(intended["actions"]).encode()))
        with settings_storage_fault(".trust-",mode,wrong) as seen:
            try:code,res=self.archive_http("/v1/policy/trust",intended)
            except http.client.RemoteDisconnected:code,res=0,{"error":"remote_disconnected"}
        self.assertEqual(len(seen),1)
        leftovers=seen[0].read_bytes() if seen[0].exists() else None
        self.assertEqual((code,res.get("error"),self.g.planner.trust_policy()["auto_approve_readonly"],
                          sorted(self.g.planner._load_trust_policy()),target.read_bytes()==oldbytes,leftovers),
                         (503,"trust_policy_storage_unavailable",["hash"],["hash"],True,
                          b"another private file" if mode=="replace" else None))
        self.assertEqual(self.archive_http("/v1/policy/trust",intended)[0],200)
        self.assertEqual(self.g.planner.trust_policy()["auto_approve_readonly"],["github.repos"])
        self.assertEqual(sorted(self.g.planner._load_trust_policy()),["github.repos"])
        self.assertFalse(self.g.tasks)
        if os.name!="nt":self.assertEqual(target.stat().st_mode&0o777,0o600)
        if mode=="replace":self.assertEqual(seen[0].read_bytes(),b"another private file")

    def test_trust_short_save_preserves_authorized_policy(self):self._assert_trust_save_fault("short")
    def test_trust_equal_length_wrong_json_cannot_grant_new_policy(self):self._assert_trust_save_fault("wrong")
    def test_trust_disk_full_reports_failure_preserves_policy(self):self._assert_trust_save_fault("raise")
    def test_trust_failed_temp_replacement_preserves_owner_file(self):self._assert_trust_save_fault("replace")

    def _assert_task_archive_fault(self,mode):
        from unittest.mock import patch
        from gateway import rio_gateway
        first=self.submit("archive-first",steps=1);self.assertTrue(self.wait_exit(first))
        old=self.g.attachment(first,first)[1];target=self.g.run/str(first)/".task-archive.json";part=target.with_suffix(".tmp")
        payload={"request_id":"archive-next","kind":"generate","name":"next.txt","steps":1}
        with patch.object(rio_gateway,"MAX_TASKS",1):
            with archive_storage_fault(part,target,mode) as seen:
                status,result=self.archive_http("/v1/tasks",payload)
            self.assertEqual(len(seen),1)
            getstatus,oldbody=self.archive_http(f"/v1/tasks/{first}/attachments/{first}")
            # Existing final/stage may belong to another operation; retain
            # it verbatim and do not publish any new task until repaired.
            files={p.name:p.read_bytes() if p.stat().st_size<32 else b"<large>" for p in (seen[0],target) if p.exists()}
            expected={(seen[0] if mode=="part" else target).name:b"existing private archive"} if mode in ("part","final") else {}
            self.assertEqual((status,result.get("error"),first in self.g.tasks,getstatus,oldbody==old,files),
                             (503,"task_archive_failed",True,200,True,expected))
            if mode=="final":target.unlink()  # only the synthetic collision fixture
            # The next attempt uses a fresh stage even if the unrelated
            # collided temporary file remains; no destructive cleanup needed.
            accepted=self.post("/v1/tasks",payload);second=accepted["task_id"]
            self.assertTrue(self.wait_exit(second));self.assertNotIn(first,self.g.tasks)
            self.assertEqual(self.archive_http(f"/v1/tasks/{first}/attachments/{first}"),(200,old))
            self.assertEqual(self.post("/v1/tasks",payload),accepted)
            if mode=="part":
                self.assertEqual(seen[0].read_bytes(),b"existing private archive")
            else:self.assertFalse(seen[0].exists())
            if os.name!="nt":self.assertEqual(target.stat().st_mode&0o777,0o600)

    def test_task_archive_short_write_retains_live_history(self):self._assert_task_archive_fault("short")
    def test_task_archive_corrupt_write_retains_live_history(self):self._assert_task_archive_fault("corrupt")
    def test_task_archive_failed_write_is_retryable(self):self._assert_task_archive_fault("raise")
    def test_task_archive_existing_stage_preserved(self):self._assert_task_archive_fault("part")
    def test_task_archive_existing_final_preserved(self):self._assert_task_archive_fault("final")

    def test_archived_attachment_never_resolves_outside_task(self):
        import hashlib
        from unittest.mock import patch
        from gateway import rio_gateway
        first=self.submit("archive-scope",steps=1);self.assertTrue(self.wait_exit(first))
        original=self.g.attachment(first,first)[1]
        with patch.object(rio_gateway,"MAX_TASKS",1):
            second=self.submit("archive-scope-next",steps=1);self.assertTrue(self.wait_exit(second))
        self.assertNotIn(first,self.g.tasks)
        archive=self.g.run/str(first)/".task-archive.json"
        saved=archive.read_text()
        fixture=b"synthetic outside-task fixture"
        (self.g.run/"fixture.txt").write_bytes(fixture)
        changed=json.loads(saved)
        changed["attachment"].update(name="../fixture.txt",size=len(fixture),sha256=hashlib.sha256(fixture).hexdigest())
        archive.write_text(json.dumps(changed))
        status,data=self.archive_http(f"/v1/tasks/{first}/attachments/{first}")
        self.assertEqual((status,data.get("error") if isinstance(data,dict) else None),
                         (503,"task_archive_failed"))
        for invalid in (
            json.dumps({"task":{}}),
            json.dumps({**json.loads(saved),"attachment":{**json.loads(saved)["attachment"],"task_id":first+1}}),
            json.dumps({**json.loads(saved),"task":{**json.loads(saved)["task"],"state":"running"}}),
            '{"task":{},"task":{},"attachment":null}',
            " "*(128*1024+1),
        ):
            with self.subTest(invalid=invalid[:70]):
                archive.write_text(invalid)
                status,data=self.archive_http(f"/v1/tasks/{first}/attachments/{first}")
                self.assertEqual((status,data.get("error")),(503,"task_archive_failed"))
        archive.write_text(saved)
        self.assertEqual(self.archive_http(f"/v1/tasks/{first}/attachments/{first}"),(200,original))

    def test_archived_long_hash_filename_remains_downloadable(self):
        from unittest.mock import patch
        from gateway import rio_gateway
        name="a"*36+".txt"
        (self.g.inbox/name).write_bytes(b"synthetic file")
        tid=self.post("/v1/tasks",{"request_id":"long-hash","kind":"hash","name":name,"steps":1})["task_id"]
        self.assertTrue(self.wait_exit(tid))
        metadata,original=self.g.attachment(tid,tid)
        self.assertEqual(metadata["name"],name+".sha256")
        with patch.object(rio_gateway,"MAX_TASKS",1):
            second=self.submit("long-hash-next",steps=1);self.assertTrue(self.wait_exit(second))
        self.assertNotIn(tid,self.g.tasks)
        self.assertEqual(self.archive_http(f"/v1/tasks/{tid}/attachments/{tid}"),(200,original))

    def test_archived_proposal_cannot_display_pending_state(self):
        from unittest.mock import patch
        from gateway import agent_planner
        self.g.planner.provider=Fixture({"tool":"gateway_generate","args":{"name":"audit.txt","steps":1}})
        epoch=self.g.epoch
        payload={"request_id":"proposal-old","session_epoch":epoch,"message":"Generate audit.txt","conversation_id":"archive"}
        first=self.post("/v1/plan",payload)["proposal"]
        pid=first["id"]
        self.post(f"/v1/proposals/{pid}/decision",{"request_id":"proposal-reject","session_epoch":epoch,"digest":first["digest"],"decision":"reject"})
        with patch.object(agent_planner,"MAX_PROPOSALS",1):
            self.post("/v1/plan",dict(payload,request_id="proposal-new"))
        archive=self.g.run/"planner-history"/f"{pid}.json"
        saved=archive.read_text()
        changed=json.loads(saved);changed["state"]="pending"
        archive.write_text(json.dumps(changed))
        status,data=self.archive_http(f"/v1/proposals/{pid}")
        self.assertEqual((status,data.get("error")),(503,"proposal_archive_failed"))
        for invalid in (
            json.dumps({**json.loads(saved),"id":pid+1}),
            json.dumps({**json.loads(saved),"params":{"name":"different.txt"}}),
            json.dumps({**json.loads(saved),"expires_in_ms":123}),
            '{"id":1,"id":2}',
        ):
            with self.subTest(invalid=invalid[:70]):
                archive.write_text(invalid)
                status,data=self.archive_http(f"/v1/proposals/{pid}")
                self.assertEqual((status,data.get("error")),(503,"proposal_archive_failed"))
        archive.write_text(saved)
        self.assertEqual(self.archive_http(f"/v1/proposals/{pid}")[1]["proposal"]["state"],"rejected")

    def test_planner_archive_corrupt_write_retains_rejected_receipt(self):
        from unittest.mock import patch
        from gateway import agent_planner
        provider=Fixture({"tool":"gateway_generate","args":{"name":"audit.txt","steps":1}})
        self.g.planner.provider=provider;epoch=self.g.epoch
        first=self.post("/v1/plan",{"request_id":"plan-old","session_epoch":epoch,"message":"Generate audit.txt","conversation_id":"archive"})["proposal"]
        self.post(f"/v1/proposals/{first['id']}/decision",{"request_id":"reject-old","session_epoch":epoch,"digest":first["digest"],"decision":"reject"})
        target=self.g.run/"planner-history"/f"{first['id']}.json";part=target.with_suffix(".tmp")
        payload={"request_id":"plan-new","session_epoch":epoch,"message":"Generate audit.txt","conversation_id":"archive"}
        with patch.object(agent_planner,"MAX_PROPOSALS",1):
            with archive_storage_fault(part,target,"corrupt") as seen:
                status,result=self.archive_http("/v1/plan",payload)
            self.assertEqual(len(seen),1)
            getstatus,old=self.archive_http(f"/v1/proposals/{first['id']}")
            self.assertEqual((status,result.get("error"),first["id"] in self.g.planner.proposals,getstatus,
                              old.get("proposal",{}).get("state"),seen[0].exists(),target.exists()),
                             (503,"proposal_archive_failed",True,200,"rejected",False,False))
            calls=provider.calls
            self.assertEqual(self.archive_http("/v1/plan",payload)[0],503);self.assertEqual(provider.calls,calls)
            self.assertEqual(self.post("/v1/plan",dict(payload,request_id="plan-new-explicit"))["proposal"]["state"],"pending")
            self.assertNotIn(first["id"],self.g.planner.proposals)
            self.assertEqual(self.archive_http(f"/v1/proposals/{first['id']}")[1]["proposal"]["state"],"rejected")
            self.assertFalse(self.g.tasks)
            if os.name!="nt":self.assertEqual(target.stat().st_mode&0o777,0o600)

    def _assert_local_file_hazard(self,kind,mode):
        import hashlib,io
        from PIL import Image
        from unittest.mock import patch
        name="audit.png" if kind=="image" else "audit.txt"
        if kind=="image":
            def png(color):
                out=io.BytesIO();Image.new("RGB",(8,8),color).save(out,format="PNG");return out.getvalue()
            source=png((20,0,0));replacement=png((40,0,0))
            self.assertEqual(len(source),len(replacement));self.assertNotEqual(source,replacement)
            (self.g.inbox/name).write_bytes(source)
        elif kind=="hash":
            source=b"synthetic local source"*4000;(self.g.inbox/name).write_bytes(source)
        tid=self.g.next_id;taskdir=self.g.run/str(tid);part=taskdir/".partial"
        final=taskdir/(name+".sha256" if kind=="hash" else name)
        seen=[];original=Path.open
        def opened(path,*args,**kwargs):
            if path!=part or not args or args[0]!="xb":return original(path,*args,**kwargs)
            seen.append(path)
            if mode=="part":
                with original(part,"xb") as f:f.write(b"existing stage")
            elif mode=="final":
                with original(final,"xb") as f:f.write(b"existing result")
            f=original(path,*args,**kwargs)
            if mode not in ("short","raise","corrupt","image"):return f
            class BrokenWriter:
                def __enter__(self):return self
                def __exit__(self,*exc):return f.__exit__(*exc)
                def fileno(self):return f.fileno()
                def write(self,raw):
                    if mode=="image":
                        self_outer.assertEqual(raw,source);return f.write(replacement)
                    if mode=="corrupt":return f.write(b"X"*len(raw))
                    n=f.write(raw[:3])
                    if mode=="raise":raise OSError("synthetic disk full")
                    return n
            return BrokenWriter()
        self_outer=self
        manager=self.g.personal.automations
        for state in ("completed","failed"):
            manager.put({"id":"local-"+state,"title":"Local output known","kind":"hook","event":state,"match":"audit","confirm":True})
        payload={"request_id":"hazard-"+kind+"-"+mode,"kind":kind,"name":name,"steps":2}
        with patch.object(Path,"open",opened):
            self.assertEqual(self.post("/v1/tasks",payload)["task_id"],tid)
            self.assertTrue(self.wait_exit(tid))
        self.assertEqual(len(seen),1)
        c=http.client.HTTPConnection("127.0.0.1",self.server.server_port,timeout=3)
        try:
            c.request("GET",f"/v1/tasks/{tid}/attachments/{tid}",headers={"Authorization":"Bearer "+self.token,"X-RIO-Session":str(self.g.epoch)})
            response=c.getresponse();raw=response.read();status=response.status
            valid=response.getheader("X-SHA256")==hashlib.sha256(raw).hexdigest()
        finally:c.close()
        task=self.g.task_record(tid)
        contents={p.name:(p.stat().st_size,hashlib.sha256(p.read_bytes()).hexdigest()) for p in taskdir.iterdir()}
        existing={part.name:b"existing stage"} if mode=="part" else {final.name:b"existing result"} if mode=="final" else {}
        expected={k:(len(v),hashlib.sha256(v).hexdigest()) for k,v in existing.items()}
        actual=(task["state"],task.get("outcome_unconfirmed",False),status,valid,
                contents,[r["rule_id"] for r in manager.list()["recent"]])
        self.assertEqual(actual,("failed",False,404,False,expected,["local-failed"]))
        self.assertIsNone(self.g.attachment_record(tid))
        self.assertEqual(self.post("/v1/tasks",payload)["task_id"],tid)
        self.assertEqual(len(seen),1)

    def test_local_generate_short_write_rejected(self):self._assert_local_file_hazard("generate","short")
    def test_local_generate_corrupt_write_rejected(self):self._assert_local_file_hazard("generate","corrupt")
    def test_local_generate_disk_full_cleaned(self):self._assert_local_file_hazard("generate","raise")
    def test_local_hash_short_report_rejected(self):self._assert_local_file_hazard("hash","short")
    def test_local_hash_corrupt_report_rejected(self):self._assert_local_file_hazard("hash","corrupt")
    def test_local_image_replaced_valid_png_rejected(self):self._assert_local_file_hazard("image","image")
    def test_local_image_partial_write_rejected(self):self._assert_local_file_hazard("image","short")
    def test_local_generated_existing_stage_preserved(self):self._assert_local_file_hazard("generate","part")
    def test_local_generated_existing_result_preserved(self):self._assert_local_file_hazard("generate","final")

    def test_paused_local_worker_stops_on_server_close(self):
        tid=self.submit("paused-close")
        self.post("/v1/actions",{"request_id":"pause","session_epoch":self.g.epoch,"task_id":tid,"action":"pause"})
        self.assertEqual(self.g.task_record(tid)["state"],"paused")
        self.assertIn(tid,self.g.live_workers)
        self.close_server()
        exited=self.wait_exit(tid,timeout=.5)
        self.assertEqual((exited,self.g.task_record(tid)["state"]),(True,"cancelled"))
        self.assertIsNone(self.g.attachment_record(tid))
        self.assertFalse(list((self.g.run/str(tid)).iterdir()))
    def test_running_local_worker_does_not_publish_after_close(self):
        from unittest.mock import patch
        reached=threading.Event();release=threading.Event();original=self.g._advance
        def blocked(*args):
            reached.set();release.wait(5);return original(*args)
        with patch.object(self.g,"_advance",side_effect=blocked):
            tid=self.submit("running-close",steps=1)
            try:
                self.assertTrue(reached.wait(2))
                self.close_server()
            finally:release.set()
            self.assertTrue(self.wait_exit(tid))
        self.assertEqual(self.g.task_record(tid)["state"],"cancelled")
        self.assertIsNone(self.g.attachment_record(tid))
        self.assertFalse(list((self.g.run/str(tid)).iterdir()))
    def test_close_retains_completed_artifact_and_rejects_new_admission(self):
        tid=self.submit("done-before-close",steps=1)
        self.assertTrue(self.wait_exit(tid))
        old=self.g.attachment(tid,tid)
        self.close_server()
        self.assertEqual(self.g.task_record(tid)["state"],"completed")
        self.assertEqual(self.g.attachment(tid,tid),old)
        replay=self.g.submit({"request_id":"done-before-close","kind":"generate","name":"audit.txt","steps":1})
        self.assertEqual(replay["task_id"],tid)
        with self.assertRaises(APIError) as err:self.g.submit({"request_id":"new-after-close","kind":"generate","name":"forbidden.txt","steps":1})
        self.assertEqual((err.exception.status,err.exception.code),(503,"gateway_closing"))
        self.assertEqual(len(self.g.tasks),1)

    def test_v2_paused_local_shutdown_commits_terminal_hook(self):
        from unittest.mock import patch
        from gateway.agent_v2.api import install
        from gateway.agent_v2.client import Client
        install(self.server);engine=self.server.agent_v2
        manager=self.g.personal.automations
        manager.put({"id":"shutdown","title":"Local stop receipt","kind":"hook","event":"cancelled","match":"Local shutdown fixture","confirm":True})
        c=Client("http://127.0.0.1:"+str(self.server.server_port),self.token)
        p=c.direct({"title":"Local shutdown fixture","steps":[{"op":"text","text":"fixture"},{"op":"emit","input":0,"name":"audit.txt"}]})["proposal"]
        entered=threading.Event();release=threading.Event();original=engine._execute
        def blocked(*args):
            entered.set();release.wait(5);return original(*args)
        with patch.object(engine,"_execute",side_effect=blocked):
            tid=c.decide(p["proposal_id"],p["digest"],"approve")["job_id"]
            try:
                self.assertTrue(entered.wait(2))
                c.pause(tid,"pause")
                seq=self.g.seq
                self.close_server()
            finally:release.set()
            self.assertTrue(self.wait_exit(tid))
        row=self.g.task_record(tid)
        self.assertEqual(row["state"],"cancelled")
        self.assertNotEqual(row["subtitle"],"Paused")
        self.assertGreater(self.g.seq,seq)
        self.assertEqual(engine.status(tid)["completed_step_count"],0)
        self.assertIsNone(self.g.attachment_record(tid))
        receipts=[r for r in manager.list()["recent"] if r["rule_id"]=="shutdown"]
        self.assertEqual(len(receipts),1)

    def test_legacy_lost_execute_reply_is_unconfirmed_end_to_end(self):
        from companion.client import CompanionClient
        from companion.service import Companion,Server,Handler,token
        calls=[];lost=[]
        class Adapter:
            def validate(self,kind,params):return params
            def target(self,kind):return "Synthetic authorized adapter"
            def execute(self,*args):calls.append(1);return {"text":"executed fixture"}
        class FaultHandler(Handler):
            def _send(self,code,body):
                if code==200 and self.path.endswith("/execute"):
                    lost.append(1)
                    self.send_response(200);self.send_header("Content-Type","application/json")
                    self.send_header("Transfer-Encoding","chunked");self.end_headers()
                    self.wfile.write(b'20\r\n{"ok":true}');self.close_connection=True
                else:super()._send(code,body)
        peer=Companion(Adapter(),token());server=Server(("127.0.0.1",0),peer);server.RequestHandlerClass=FaultHandler
        worker=threading.Thread(target=server.serve_forever,daemon=True);worker.start()
        manager=self.g.personal.automations
        for state in ("failed","cancelled"):
            manager.put({"id":"network-"+state,"title":"Not an unknown result","kind":"hook","event":state,"match":"pc.read_text","confirm":True})
        try:
            client=CompanionClient.pair(server.server_port,peer.code()["pairing_code"],"Synthetic watch")
            ref,p=client.propose("pc.read_text",{"name":"fixture.txt"})
            peer.approve(ref.id,ref.digest,True)
            tid=self.g.register_companion(ref,"pc.read_text",client)
            self.assertTrue(self.wait_exit(tid))
            self.assertEqual((peer.status(ref.id)["status"],calls,lost),("succeeded",[1],[1]))
            local=self.g.task_record(tid)
            self.assertEqual(local["state"],"failed")
            self.assertIn("unconfirmed",local["subtitle"])
            self.assertIsNone(self.g.attachment_record(tid))
            outcomes={"hooks":[r["rule_id"] for r in manager.list()["recent"]],
                      "notices":[n["title"] for n in self.g.personal.reminders.notices() if n["source"]=="personal_task"]}
            self.assertEqual(self.g.planner._pi_outcome(tid),{"state":"unconfirmed","artifact_verified":False},outcomes)
            self.assertTrue(local["outcome_unconfirmed"])
            c=http.client.HTTPConnection("127.0.0.1",self.server.server_port,timeout=3)
            try:
                c.request("GET","/v1/snapshot",headers={"Authorization":"Bearer "+self.token})
                r=c.getresponse();self.assertEqual(r.status,200)
                wire=next(t for t in json.loads(r.read())["tasks"] if t["id"]==tid)
                self.assertIs(wire["outcome_unconfirmed"],True)
                self.assertFalse(wire["can_resume"]);self.assertFalse(wire["can_stop"])
            finally:c.close()
            self.assertFalse(outcomes["hooks"])
            receipt=next(n for n in self.g.personal.reminders.notices() if n["title"].startswith("Unconfirmed:"))
            self.assertIn("unconfirmed",receipt["body"].lower())
            from gateway.personal_context import Reminders
            reopened=Reminders(manager.db.parent,run_id="new-run")
            previous=next(n for n in reopened.notices() if n["id"]==receipt["id"])
            self.assertIn("unconfirmed",previous["body"].lower())
            with self.assertRaises(APIError) as err:
                self.g.action({"request_id":"late-stop","session_epoch":self.g.epoch,"task_id":tid,"action":"cancel"})
            self.assertEqual(err.exception.code,"invalid_transition")
            self.assertEqual(calls,[1])
        finally:server.shutdown();server.server_close();worker.join(2)

    def test_companion_partial_attachment_never_publishes_completed(self):
        from unittest.mock import patch
        from companion.client import CompanionClient
        from companion.service import Companion,Server,token
        calls=[]
        class Adapter:
            def validate(self,kind,params):return params
            def target(self,kind):return "Synthetic authorized adapter"
            def execute(self,*args):calls.append(1);return {"text":"verified fixture"}
        peer=Companion(Adapter(),token());server=Server(("127.0.0.1",0),peer)
        worker=threading.Thread(target=server.serve_forever,daemon=True);worker.start()
        manager=self.g.personal.automations
        for state in ("completed","failed","cancelled"):
            manager.put({"id":"disk-"+state,"title":"Only known terminal results","kind":"hook","event":state,"match":"pc.read_text","confirm":True})
        try:
            client=CompanionClient.pair(server.server_port,peer.code()["pairing_code"],"Synthetic watch")
            for index,mode in enumerate(("short","raise","corrupt"),1):
                with self.subTest(mode=mode):
                    ref,_=client.propose("pc.read_text",{"name":"fixture.txt"})
                    tid=self.g.register_companion(ref,"pc.read_text",client)
                    taskdir=self.g.run/str(tid);seen=[]
                    with patch.object(Path,"open",partial_artifact_open(Path.open,taskdir,mode,seen)):
                        peer.approve(ref.id,ref.digest,True)
                        self.assertTrue(self.wait_exit(tid))
                    self.assertEqual((peer.status(ref.id)["status"],len(calls),len(seen)),("succeeded",index,1))
                    result=self.g.task_record(tid)
                    try:self.g.attachment(tid,tid);download="ok"
                    except APIError as e:download=e.code
                    actual=(result["state"],result.get("outcome_unconfirmed",False),
                            self.g.attachment_record(tid) is None,download,[p.name for p in taskdir.iterdir()],
                            self.g.planner._pi_outcome(tid))
                    self.assertEqual(actual,("failed",True,True,"attachment_not_found",[],
                                             {"state":"unconfirmed","artifact_verified":False}))
                    self.assertFalse(manager.list()["recent"])
                    self.assertTrue(any(n["title"].startswith("Unconfirmed:") for n in self.g.personal.reminders.notices()))
        finally:server.shutdown();server.server_close();worker.join(2)

    def test_companion_approval_polled_before_close_cannot_dispatch_after_close(self):
        from unittest.mock import patch
        from companion.client import CompanionClient
        from companion.service import Companion,Server,token
        entered=threading.Event();release=threading.Event();calls=[]
        class Adapter:
            def validate(self,kind,params):return params
            def target(self,kind):return "Synthetic authorized file adapter"
            def execute(self,*args):calls.append(1);return {"text":"fixture"}
        peer=Companion(Adapter(),token());server=Server(("127.0.0.1",0),peer)
        worker=threading.Thread(target=server.serve_forever,daemon=True);worker.start()
        try:
            client=CompanionClient.pair(server.server_port,peer.code()["pairing_code"],"Synthetic watch")
            ref,p=client.propose("pc.read_text",{"name":"fixture.txt"})
            peer.approve(ref.id,ref.digest,True)
            original=client.status
            def blocked(ref):
                result=original(ref)
                if result["status"]=="approved":entered.set();release.wait(5)
                return result
            with patch.object(client,"status",side_effect=blocked):
                tid=self.g.register_companion(ref,"pc.read_text",client)
                try:
                    self.assertTrue(entered.wait(2));self.close_server()
                finally:release.set()
                self.assertTrue(self.wait_exit(tid))
            self.assertEqual((peer.status(ref.id)["status"],calls),("approved",[]))
            self.assertEqual(self.g.task_record(tid)["state"],"failed")
            self.assertIn("unconfirmed",self.g.task_record(tid)["subtitle"])
            self.assertIsNone(self.g.attachment_record(tid))
        finally:release.set();server.shutdown();server.server_close();worker.join(2)

    def test_companion_claimed_result_within_grace_preserved(self):
        from companion.client import CompanionClient
        from companion.service import Companion,Server,token
        entered=threading.Event();release=threading.Event()
        class Adapter:
            def validate(self,kind,params):return params
            def target(self,kind):return "Synthetic authorized adapter"
            def execute(self,*args):entered.set();release.wait(5);return {"text":"verified fixture"}
        peer=Companion(Adapter(),token());server=Server(("127.0.0.1",0),peer)
        worker=threading.Thread(target=server.serve_forever,daemon=True);worker.start()
        closer=None
        try:
            client=CompanionClient.pair(server.server_port,peer.code()["pairing_code"],"Synthetic watch")
            ref,p=client.propose("pc.read_text",{"name":"fixture.txt"})
            peer.approve(ref.id,ref.digest,True)
            tid=self.g.register_companion(ref,"pc.read_text",client)
            self.assertTrue(entered.wait(2))
            self.server.shutdown()
            closer=threading.Thread(target=self.close_server);closer.start()
            until=time.monotonic()+.5
            while closer.is_alive() and not getattr(self.g,"closing",False) and time.monotonic()<until:time.sleep(.005)
            release.set();closer.join(3)
            self.assertFalse(closer.is_alive())
            self.assertTrue(self.wait_exit(tid))
            self.assertEqual(self.g.task_record(tid)["state"],"completed")
            a,raw=self.g.attachment(tid,tid)
            self.assertEqual(json.loads(raw),{"text":"verified fixture"})
            self.assertEqual(peer.status(ref.id)["status"],"succeeded")
        finally:
            release.set()
            if closer:closer.join(3)
            server.shutdown();server.server_close();worker.join(2)

    def test_companion_claimed_before_close_retains_peer_result_without_false_cancel(self):
        from companion.client import CompanionClient
        from companion.service import Companion,Server,token
        entered=threading.Event();release=threading.Event();calls=[]
        class Adapter:
            def validate(self,kind,params):return params
            def target(self,kind):return "Synthetic authorized file adapter"
            def execute(self,kind,params,pid,cancel):
                calls.append(1);entered.set();release.wait(5)
                return {"text":"fixture"}
        peer=Companion(Adapter(),token());server=Server(("127.0.0.1",0),peer)
        worker=threading.Thread(target=server.serve_forever,daemon=True);worker.start()
        manager=self.g.personal.automations
        for state in ("failed","cancelled"):
            manager.put({"id":"hook-"+state,"title":"Not an unknown result","kind":"hook","event":state,"match":"pc.read_text","confirm":True})
        try:
            client=CompanionClient.pair(server.server_port,peer.code()["pairing_code"],"Synthetic watch")
            ref,p=client.propose("pc.read_text",{"name":"fixture.txt"})
            peer.approve(ref.id,ref.digest,True)
            tid=self.g.register_companion(ref,"pc.read_text",client)
            try:
                self.assertTrue(entered.wait(2));self.close_server()
                self.assertEqual(peer.status(ref.id)["status"],"running")
            finally:release.set()
            self.assertTrue(self.wait_exit(tid))
            self.assertEqual((peer.status(ref.id)["status"],calls),("succeeded",[1]))
            local=self.g.task_record(tid)
            self.assertEqual(local["state"],"failed")
            self.assertIn("unconfirmed",local["subtitle"])
            self.assertIsNone(self.g.attachment_record(tid))
            self.assertFalse(list((self.g.run/str(tid)).iterdir()))
            self.assertEqual(self.g.planner._pi_outcome(tid),{"state":"unconfirmed","artifact_verified":False})
            self.assertFalse(manager.list()["recent"])
            notices=self.g.personal.reminders.notices()
            receipt=next(n for n in notices if n["title"].startswith("Unconfirmed:"))
            self.assertIn("unconfirmed",receipt["body"].lower())
            from gateway.personal_context import Reminders
            reopened=Reminders(manager.db.parent,run_id="new-run")
            previous=next(n for n in reopened.notices() if n["id"]==receipt["id"])
            self.assertIn("unconfirmed",previous["body"].lower())
        finally:release.set();server.shutdown();server.server_close();worker.join(2)

class LongUseTests(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory()
        self.provider=Fixture()
        self.g=Gateway(self.tmp.name,"test-only-local-token-xxxxxxxx",provider=self.provider,step_delay=0,planner_provider=self.provider)
        self.p=self.g.planner
    def tearDown(self):
        end=time.monotonic()+3
        while self.g.live_workers and time.monotonic()<end:time.sleep(.01)
        self.g.watch.close();self.tmp.cleanup()
    def body(self,rid,msg="hello",cid="stable"):
        return {"request_id":rid,"message":msg,"conversation_id":cid,"session_epoch":self.g.epoch}
    def code(self,code,fn):
        with self.assertRaises(APIError) as ctx:fn()
        self.assertEqual(ctx.exception.code,code)
    def test_plans_and_conversation_lru(self):
        for i in range(MAX_PLANS+12):
            self.assertEqual(self.p.plan(self.body(f"m{i}",cid=f"session-{i}"))["text"],"ok")
        self.assertLessEqual(len(self.p.histories),16)
        calls=self.provider.calls
        self.code("replay_expired",lambda:self.p.plan(self.body("m0",cid="session-0")))
        self.code("request_conflict",lambda:self.p.plan(self.body("m0",msg="different",cid="session-0")))
        self.assertEqual(self.provider.calls,calls)
        self.assertEqual(self.p.plan(self.body(f"m{MAX_PLANS+11}",cid=f"session-{MAX_PLANS+11}"))["text"],"ok")
        self.assertEqual(self.provider.calls,calls)
    def test_terminal_proposals_archive_and_do_not_reapprove(self):
        self.provider.result={"tool":"gateway_generate","args":{"name":"test.txt","steps":1}}
        first=None
        for i in range(MAX_PROPOSALS+5):
            p=self.p.plan(self.body(f"plan-{i}","generate test.txt"))["proposal"]
            first=first or p
            self.p.decide(p["id"],{"request_id":f"decision-{i}","session_epoch":self.g.epoch,"digest":p["digest"],"decision":"reject"})
        self.assertLessEqual(len(self.p.proposals),MAX_PROPOSALS)
        self.assertEqual(self.p.get(first["id"],self.g.epoch)["proposal"]["state"],"rejected")
        self.code("proposal_not_found",lambda:self.p.decide(first["id"],{"request_id":"old-new","session_epoch":self.g.epoch,"digest":first["digest"],"decision":"approve"}))
        self.assertFalse(self.g.tasks)
    def test_cancel_before_during_and_after_remote_proposal(self):
        self.assertEqual(self.p.cancel({"request_id":"before","session_epoch":self.g.epoch})["status"],"cancelled")
        self.code("plan_cancelled",lambda:self.p.plan(self.body("before")))
        self.assertEqual(self.provider.calls,0)
        entered=threading.Event();release=threading.Event()
        class Slow(Fixture):
            def choose(self,messages):
                entered.set()
                if not release.wait(3):raise TimeoutError
                return {"tool":"gateway_generate","args":{"name":"test.txt","steps":1}}
        self.p.provider=Slow();out=[]
        def run():
            try:out.append(self.p.plan(self.body("inflight","generate test.txt")))
            except APIError as e:out.append(e.code)
        th=threading.Thread(target=run);th.start()
        self.assertTrue(entered.wait(2))
        try:self.assertEqual(self.p.cancel({"request_id":"inflight","session_epoch":self.g.epoch})["status"],"cancelled")
        finally:release.set();th.join()
        self.assertEqual(out,["plan_cancelled"])
        self.assertEqual(self.p.snapshot(),[])
        self.assertEqual(self.p.histories["stable"],[])
        self.provider.result={"tool":"gateway_generate","args":{"name":"test.txt","steps":1}}
        self.p.provider=self.provider
        proposal=self.p.plan(self.body("late","generate test.txt"))["proposal"]
        self.p.cancel({"request_id":"late","session_epoch":self.g.epoch})
        self.assertEqual(self.p.get(proposal["id"],self.g.epoch)["proposal"]["state"],"cancelled")
        self.code("proposal_not_pending",lambda:self.p.decide(proposal["id"],{"request_id":"stale-approval","session_epoch":self.g.epoch,"digest":proposal["digest"],"decision":"approve"}))
        self.assertFalse(self.g.tasks)
    def test_cancel_http_checks_owner_and_exact_epoch(self):
        server=serve(Path(self.tmp.name)/"http","test-only-local-token-yyyyyyyy",port=0,planner_provider=self.provider)
        th=threading.Thread(target=server.serve_forever,daemon=True);th.start()
        epoch=server.gateway.epoch
        def post(path,data,token="test-only-local-token-yyyyyyyy",session=epoch):
            c=http.client.HTTPConnection("127.0.0.1",server.server_port,timeout=2)
            try:
                c.request("POST",path,json.dumps(data),{"Authorization":"Bearer "+token,"Content-Type":"application/json","X-RIO-Session":str(session)})
                r=c.getresponse();return r.status,json.loads(r.read())
            finally:c.close()
        try:
            cancel={"request_id":"early","session_epoch":epoch}
            self.assertEqual(post("/v1/plan/cancel",cancel,"wrong")[0],401)
            self.assertEqual(post("/v1/plan/cancel",cancel,session=0)[0],409)
            self.assertEqual(post("/v1/plan/cancel",cancel)[1]["status"],"cancelled")
            self.assertEqual(post("/v1/plan",{**cancel,"message":"never submit"})[1]["error"],"plan_cancelled")
            self.assertEqual(self.provider.calls,0)
        finally:server.shutdown();server.server_close();th.join()

    def test_archive_old_tasks_and_attachments(self):
        for i in range(MAX_TASKS+5):
            tid=self.g.submit({"request_id":f"file-{i}","kind":"generate","name":"a.txt","steps":1})["task_id"]
            deadline=time.monotonic()+2
            while tid in self.g.live_workers and time.monotonic()<deadline:time.sleep(.002)
            self.assertEqual(self.g.task_record(tid)["state"],"completed")
        self.assertLessEqual(len(self.g.tasks),MAX_TASKS)
        self.assertNotIn(1,self.g.tasks)
        self.assertEqual(self.g.task_record(1)["state"],"completed")
        self.assertIn(b"RiOS task 00000001",self.g.attachment(1,1)[1])
        self.assertEqual(self.g.submit({"request_id":"file-0","kind":"generate","name":"a.txt","steps":1})["task_id"],1)
        self.code("request_conflict",lambda:self.g.submit({"request_id":"file-0","kind":"generate","name":"b.txt","steps":1}))
    def test_gateway_chat_archive_replay(self):
        for i in range(MAX_REQUESTS+5):
            self.g.chat({"request_id":f"chat-{i}","message":"hello","conversation_id":f"c-{i}"})
        self.assertLessEqual(len(self.g.conversations),16)
        calls=self.provider.calls
        self.code("replay_expired",lambda:self.g.chat({"request_id":"chat-0","message":"hello","conversation_id":"c-0"}))
        self.assertEqual(self.provider.calls,calls)
    def test_v2_proposals_and_jobs_past_quota(self):
        e=Engine(self.g,model=self.provider)
        workflow={"title":"draft","steps":[{"op":"text","text":"fixture"},{"op":"emit","input":0,"name":"a.txt"}]}
        first=None
        for i in range(MAX_TASKS+5):
            response=e.propose({"request_id":f"v2-plan-{i}","session_epoch":self.g.epoch,"workflow":workflow})
            p=response["proposal"];first=first or p
            tid=e.approve({"request_id":f"v2-approve-{i}","session_epoch":self.g.epoch,"proposal_id":p["proposal_id"],"digest":p["digest"],"decision":"approve"})["job_id"]
            deadline=time.monotonic()+2
            while tid in self.g.live_workers and time.monotonic()<deadline:time.sleep(.002)
            self.assertEqual(e.status(tid)["task"]["state"],"completed")
        self.assertNotIn(1,e.jobs)
        self.assertEqual(e.status(1)["task"]["state"],"completed")
        self.assertEqual(e.status(1)["results"],["fixture"])
        self.assertEqual(e.proposal(first["proposal_id"])["state"],"approved")
        self.code("proposal_not_pending",lambda:e.approve({"request_id":"v2-old","session_epoch":self.g.epoch,"proposal_id":first["proposal_id"],"digest":first["digest"],"decision":"approve"}))
    def test_v2_request_replay_survives_cache_eviction(self):
        from gateway.agent_v2.engine import MAX_REQUESTS as V2_REQUESTS
        e=Engine(self.g,model=self.provider)
        workflow={"title":"draft","steps":[{"op":"text","text":"fixture"},{"op":"emit","input":0,"name":"a.txt"}]}
        first={"request_id":"v2-request-0","session_epoch":self.g.epoch,"workflow":workflow}
        for i in range(V2_REQUESTS//2+5):
            p=e.propose({**first,"request_id":f"v2-request-{i}"})["proposal"]
            e.approve({"request_id":f"v2-reject-{i}","session_epoch":self.g.epoch,"proposal_id":p["proposal_id"],"digest":p["digest"],"decision":"reject"})
        self.code("replay_expired",lambda:e.propose(first))
        self.code("request_conflict",lambda:e.propose({**first,"workflow":{**workflow,"title":"changed"}}))
        self.assertFalse(self.g.tasks)

    def test_task_documents_reopen_after_lru(self):
        from services.document_preview.gateway_routes import DocumentRoutes
        (self.g.inbox/"small.txt").write_text("fixture",encoding="utf-8")
        routes=DocumentRoutes(self.g)
        try:
            first=None
            for i in range(12):
                tid=self.g.submit({"request_id":f"doc-{i}","kind":"hash","name":"small.txt"})["task_id"]
                deadline=time.monotonic()+2
                while tid in self.g.live_workers and time.monotonic()<deadline:time.sleep(.002)
                m=routes.task_manifest(tid,tid);first=first or m
            self.assertEqual(len(routes.tasks.rows),8)
            self.assertNotIn((1,1),routes.tasks.rows)
            self.assertEqual(routes.task_manifest(1,1)["sha256"],first["sha256"])
            self.assertEqual(len(routes.tasks.rows),8)
        finally:routes.close()

    def test_phone_renewal_scope_and_absolute_cap(self):
        clock=[100.0]
        link=PhoneLink("x"*32,clock=lambda:clock[0])
        cfg={"packages":[],"media_package":None,"media_details":False,"call_state":False,"call_control":False}
        old=link.pair("x"*32,cfg)
        self.code("phone_renewal_not_authorized",lambda:link.renew(old["token"],old["session"]))
        link.revoke();a=link.issue_pair_code();b=link.issue_pair_code()
        self.code("phone_pair_denied",lambda:link.pair(a["pair_token"],cfg))
        grant=link.pair(b["pair_token"],{**cfg,"renewable":True})
        token,sid=grant["token"],grant["session"]
        self.assertEqual(grant["absolute_expires_in"],ABSOLUTE_TTL)
        self.code("phone_already_connected",link.issue_pair_code)
        for i in range(1,ABSOLUTE_TTL//20):
            clock[0]+=20;link.event(token,sid,{"kind":"heartbeat"});r=link.renew(token,sid)
            self.assertLessEqual(r["expires_in"],SESSION_TTL)
            self.assertLessEqual(r["expires_in"],r["absolute_expires_in"])
        clock[0]+=20
        self.code("phone_unauthorized",lambda:link.renew(token,sid))
        # Explicit owner must reissue setup; no implicit reconnect after revoke.
        self.code("phone_pair_expired",lambda:link.pair(b["pair_token"],cfg))

if __name__=="__main__":unittest.main()

"""Real scheduler, SQLite notification outbox, local hash and hook HTTP fixtures."""
import hashlib,json,secrets,tempfile,threading,time,unittest,subprocess,sys,os,sqlite3,datetime as dt
from pathlib import Path
from unittest.mock import patch
from http.client import HTTPConnection
from gateway.rio_gateway import serve
from gateway.personal_context import Reminders
from gateway.owner_automation import Automations

class AutomationStorageBusy(RuntimeError):
    pass

class AutomationHTTP(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory();self.root=Path(self.tmp.name);self.owner=secrets.token_urlsafe(32)
        self.start()
    def start(self):
        self.server=serve(self.root,self.owner,port=0,step_delay=.01);self.g=self.server.gateway
        self.t=threading.Thread(target=self.server.serve_forever,daemon=True);self.t.start()
    def close(self):self.server.shutdown();self.server.server_close();self.t.join(2)
    def tearDown(self):self.close();self.tmp.cleanup()
    def req(self,path,body=None,token=None,origin=None):
        h={"Authorization":"Bearer "+(token or self.owner),"X-RIO-Session":str(self.g.epoch),"Content-Type":"application/json"}
        if origin:h["Origin"]=origin
        c=HTTPConnection("127.0.0.1",self.server.server_port,timeout=5)
        try:
            c.request("GET" if body is None else "POST",path,None if body is None else json.dumps(body),h)
            r=c.getresponse();return r.status,json.loads(r.read())
        finally:c.close()
    def rules(self):
        code,result=self.req("/v1/personal/automations")
        if (code,result)==(503,{"ok":False,"error":"personal_storage_unavailable"}):
            raise AutomationStorageBusy(f"HTTP {code}: {result}")
        self.assertEqual(code,200,result)
        self.assertTrue(result["ok"],result)
        return result
    def put(self,rule,status=200):
        code,r=self.req("/v1/personal/automations/put",rule);self.assertEqual(code,status,r)
    def schedule(self,rid,action,due=None):return {"id":rid,"kind":"schedule","title":"Rule "+rid,"interval_s":60,"first_due":int(time.time())-125 if due is None else due,"action":action,"confirm":True}
    def wait(self,fn,timeout=6):
        end=time.monotonic()+timeout;last_busy=None
        while time.monotonic()<end:
            try:value=fn()
            except AutomationStorageBusy as exc:
                # Retry only the explicitly documented transient storage
                # response during polling; all other failures still surface.
                last_busy=str(exc);value=None
            if value:return value
            time.sleep(.05)
        self.fail("automation timeout"+(f"; last storage response: {last_busy}" if last_busy else ""))
    def occurrence(self,rid,state):return next((o for o in self.rules()["recent"] if o["rule_id"]==rid and o["state"]==state),None)
    def watch_action(self,rid,message):
        return self.req("/v1/watch/action",{"request_id":rid,"conversation_id":"watch-replay-fixture","session_epoch":self.g.epoch,"message":message})
    def test_watch_daily_replay_cannot_change_schedule_or_action(self):
        a="action\ndaily_reminder\n480\n480\nDaily reminder\nconfirm"
        self.assertEqual(self.watch_action("daily-id",a)[0],200)
        self.assertEqual(self.watch_action("daily-id",a)[0],200)
        original=self.rules()["rules"]
        self.assertEqual(len(original),1)
        self.assertIn(self.watch_action("daily-id",a.replace("480\n480","485\n480"))[0],(400,409))
        self.assertIn(self.watch_action("daily-id","action\nweekly_reminder\n480\n480\nDaily reminder\n1\nconfirm")[0],(400,409))
        self.assertEqual(self.rules()["rules"],original)
        self.assertIn(self.watch_action("invalid-first",a.replace("480\n480","2000\n480"))[0],(400,409))
        self.assertEqual(self.watch_action("invalid-first",a)[0],200)
    def test_watch_quiet_replay_cannot_revert_newer_setting(self):
        a="action\nquiet\n1\n1320\n420\n480\nconfirm"
        b="action\nquiet\n0\n1320\n420\n480\nconfirm"
        self.assertEqual(self.watch_action("quiet-old",a)[0],200)
        self.assertEqual(self.watch_action("quiet-new",b)[0],200)
        self.assertEqual(self.watch_action("quiet-old",a)[0],200)
        self.assertFalse(self.g.personal.reminders.quiet()["enabled"],"old HTTP replay reverted the newer owner setting")
        self.assertIn(self.watch_action("quiet-old",a.replace("1320","1200"))[0],(400,409))
        self.assertFalse(self.g.personal.reminders.quiet()["enabled"])
    def test_watch_reminder_replay_cannot_resurrect_deleted_rule(self):
        a="action\ndaily_reminder\n480\n480\nStudy reminder\nconfirm"
        self.assertEqual(self.watch_action("deleted-id",a)[0],200)
        rule=self.rules()["rules"][0]
        self.assertEqual(self.req("/v1/personal/automations/delete",{"id":rule["id"],"confirm":True,"expected_revision":rule["revision"]})[0],200)
        self.assertEqual(self.watch_action("deleted-id",a)[0],200)
        self.assertEqual(self.rules()["rules"],[],"lost-response replay recreated an owner-deleted reminder")
    def test_owner_list_waits_for_brief_sqlite_writer_contention(self):
        manager=self.g.personal.automations
        orig_conn=manager.conn
        started,done=threading.Event(),threading.Event()
        results=[]
        def observed_conn(*args,**kwargs):
            started.set()
            return orig_conn(*args,**kwargs)
        def read():
            try:results.append(self.req("/v1/personal/automations"))
            finally:done.set()
        blocker=sqlite3.connect(manager.db,timeout=2)
        blocker.execute("BEGIN EXCLUSIVE")
        with patch.object(manager,"conn",side_effect=observed_conn):
            reader=threading.Thread(target=read);reader.start()
            try:
                self.assertTrue(started.wait(2),"owner list did not reach database")
                # Deliberately hold a plausible short writer lock longer than
                # the old 100 ms read deadline, but well below HTTP timeout.
                done.wait(.4)
            finally:
                blocker.rollback();blocker.close();reader.join(4)
        self.assertEqual(results,[(200,{"ok":True,"rules":[],"recent":[]})])

    def test_occurrence_poll_retries_transient_storage_not_other_http_errors(self):
        expected={"rule_id":"study","state":"completed"}
        with patch.object(self,"req",side_effect=[(503,{"ok":False,"error":"personal_storage_unavailable"}),(200,{"ok":True,"rules":[],"recent":[expected]})]):
            self.assertEqual(self.wait(lambda:self.occurrence("study","completed")),expected)
        with patch.object(self,"req",return_value=(500,{"ok":False,"error":"unexpected_fixture_error"})):
            with self.assertRaises(AssertionError):self.wait(lambda:self.occurrence("study","completed"))

    def test_durable_recurring_reminder_without_watch_poll(self):
        rule=self.schedule("study",{"kind":"reminder"})
        self.put({**rule,"confirm":False},403);self.put({**rule,"action":{"kind":"shell"}},403)
        self.assertEqual(self.req("/v1/personal/automations",token="bad")[0],401);self.assertEqual(self.req("/v1/personal/automations",origin="https://invalid.example")[0],403)
        self.put(rule);event=self.wait(lambda:self.occurrence("study","completed"));self.assertEqual(event["missed"],2)
        summary=self.req("/v1/watch/snapshot")[1]["automations"];self.assertEqual(summary["schedules"],1);self.assertEqual(summary["hooks"],0);self.assertEqual(summary["status"],"available")
        # No watch request was needed to claim or complete the recurring rule.
        self.wait(lambda:not self.g.personal.automations.list()["recent"] or bool(self.g.personal.reminders.notices()))
        notices=self.req("/v1/watch/snapshot")[1]["notifications"]["items"]
        notice=next(n for n in notices if n["source"]=="personal_automation");self.assertIn("2 earlier intervals",notice["body"])
        self.assertEqual(self.req("/v1/watch/notifications/read",{"id":notice["id"]})[0],200)
        next_due=self.rules()["rules"][0]["next_due"]
        self.put(rule);self.assertEqual(self.rules()["rules"][0]["next_due"],next_due)
        self.close();self.start()
        self.assertEqual(self.rules()["rules"][0]["next_due"],next_due)
        rows=self.req("/v1/watch/snapshot")[1]["notifications"]["items"]
        self.assertEqual(len([n for n in rows if n["id"]==notice["id"]]),1)
        self.assertTrue(next(n for n in rows if n["id"]==notice["id"])["read"])
    def test_fixed_local_hash_and_terminal_hook(self):
        self.assertEqual(self.req("/v1/personal/task-alerts",{"enabled":False,"confirm":True})[0],200)
        (self.g.inbox/"note.txt").write_bytes(b"actual local file")
        self.put({"id":"done","kind":"hook","title":"Hash completed","event":"completed","match":"note.txt","confirm":True})
        self.put(self.schedule("hash",{"kind":"hash","name":"note.txt"}))
        event=self.wait(lambda:self.occurrence("hash","completed"));tid=event["task_id"]
        meta,raw=self.g.attachment(tid,tid);self.assertEqual(meta["sha256"],hashlib.sha256(raw).hexdigest());self.assertIn(hashlib.sha256(b"actual local file").hexdigest(),raw.decode())
        self.wait(lambda:self.occurrence("done","completed"))
        rows=self.wait(lambda:[x for x in self.req("/v1/watch/snapshot")[1]["notifications"]["items"] if x["source"]=="personal_automation"] if len([x for x in self.g.personal.reminders.notices() if x["source"]=="personal_automation"])>=2 else None)
        self.assertEqual({x["title"] for x in rows},{"Hash completed","Rule hash"})
    def test_archive_preserves_pending_hook_even_after_notice_persisted(self):
        self.put({"id":"done","kind":"hook","title":"File finished","event":"completed","match":"first.txt","confirm":True})
        manager=self.g.personal.automations
        record=manager.record_terminal
        manager.record_terminal=lambda *_:False
        body={"request_id":"retry-after-hook","kind":"generate","name":"second.txt","steps":1}
        with patch("gateway.rio_gateway.MAX_TASKS",1):
            try:
                code,res=self.req("/v1/tasks",{"request_id":"first","kind":"generate","name":"first.txt","steps":1})
                self.assertEqual(code,201)
                tid=res["task_id"]
                self.wait(lambda:self.g.task_record(tid)["state"]=="completed" and tid not in self.g.live_workers)
                self.assertEqual(len(self.g.personal.reminders.notices()),1)
                self.assertEqual(self.req("/v1/tasks",body),(429,{"ok":False,"error":"task_alert_backlog"}))
                self.assertFalse(self.occurrence("done","completed"))
            finally:manager.record_terminal=record
            self.assertEqual(self.req("/v1/tasks",body)[0],201)
            self.wait(lambda:self.occurrence("done","completed"))
            self.assertNotIn(tid,self.g.tasks)
            self.assertEqual(self.g.task_record(tid)["state"],"completed")
            self.wait(lambda:len(self.g.personal.reminders.notices())==3)
            notices=self.g.personal.reminders.notices()
            self.assertEqual(sum(n["title"]=="Completed: Generate first.txt" for n in notices),1)
            self.assertEqual(sum(n["title"]=="File finished" for n in notices),1)
    def test_real_owner_cli_schedule_and_delete(self):
        env=dict(os.environ,RIO_GATEWAY_TOKEN=self.owner)
        when=dt.datetime.fromtimestamp(time.time()+3600,dt.timezone.utc).isoformat()
        base=[sys.executable,"-m","gateway.personal_cli","--url",f"http://127.0.0.1:{self.server.server_port}"]
        result=subprocess.run(base+["schedule","cli","CLI reminder",when,"--interval-seconds","3600","--confirm"],env=env,capture_output=True,text=True,timeout=10)
        self.assertEqual(result.returncode,0,result.stderr);self.assertEqual(self.rules()["rules"][0]["id"],"cli")
        result=subprocess.run(base+["automation-delete","cli","--confirm"],env=env,capture_output=True,text=True,timeout=10)
        self.assertEqual(result.returncode,0,result.stderr);self.assertEqual(self.rules()["rules"],[])

    def test_delete_prevents_future_dispatch(self):
        rule=self.schedule("later",{"kind":"hash","name":"absent.txt"},int(time.time())+100)
        self.put(rule);revision=self.rules()["rules"][0]["revision"]
        self.put({**rule,"title":"Changed","expected_revision":"0"*24},409)
        self.assertEqual(self.req("/v1/personal/automations/delete",{"id":"later","confirm":True,"expected_revision":"0"*24})[0],409)
        self.assertEqual(self.req("/v1/personal/automations/delete",{"id":"later","confirm":True,"expected_revision":revision})[0],200)
        self.g.personal.automations.clock=lambda:time.time()+200;self.g.personal.automations.tick()
        self.assertEqual(self.rules()["rules"],[]);self.assertFalse(self.g.tasks)

class CrashTest(unittest.TestCase):
    def test_verified_scheduled_completion_survives_restart_without_hooks(self):
        class Fake:
            run=Path("fixture-run")
        with tempfile.TemporaryDirectory() as d:
            root=Path(d);now=[1760000000];clock=lambda:now[0];rem=Reminders(root,clock=clock);g=Fake()
            a=Automations(root,g,rem,clock=clock,start_worker=False)
            a.put({"id":"hash-only","kind":"schedule","title":"Local check","interval_s":60,"first_due":now[0],"action":{"kind":"hash","name":"notes.txt"},"confirm":True})
            a._schedule();job=a._claim()
            a._result(job["id"],"submitted",g.run.name,17,False)
            self.assertFalse(a.terminal_interested)
            self.assertTrue(a.record_terminal(g.run.name,{"id":17,"state":"completed","title":"Hash notes.txt"}))
            # Simulate restart before the next periodic reconciliation.
            a.close()
            a=Automations(root,g,rem,clock=clock,start_worker=False)
            a.tick()
            self.assertEqual(a.list()["recent"][0]["state"],"completed")
            notices=rem.notices()
            self.assertEqual(len(notices),1)
            self.assertEqual(notices[0]["body"],"Scheduled action completed")
            a.close()

    def test_hook_backlog_never_commits_partial_terminal_fanout(self):
        class Fake:
            run=Path("fixture-run")
        with tempfile.TemporaryDirectory() as d:
            root=Path(d);now=[1760000000];clock=lambda:now[0];rem=Reminders(root,clock=clock);g=Fake()
            a=Automations(root,g,rem,clock=clock,start_worker=False)
            for rid in ("one","two"):
                a.put({"id":rid,"kind":"hook","title":"Hook "+rid,"event":"completed","match":"notes.txt","confirm":True})
            a.put({"id":"hash","kind":"schedule","title":"Local check","interval_s":60,"first_due":now[0],"action":{"kind":"hash","name":"notes.txt"},"confirm":True})
            a._schedule();job=a._claim()
            a._result(job["id"],"submitted",g.run.name,17,False)
            task={"id":17,"state":"completed","title":"Hash notes.txt"}
            # One free slot cannot hold both hooks. A complete task receipt
            # must persist, but neither hypothetical partial fanout may escape.
            with patch("gateway.owner_automation.MAX_EVENTS",2):
                self.assertFalse(a.record_terminal(g.run.name,task))
                self.assertEqual({r["rule_id"]:r["state"] for r in a.list()["recent"]},{"hash":"completed"})
            with patch("gateway.owner_automation.MAX_EVENTS",3):
                self.assertTrue(a.record_terminal(g.run.name,task))
                self.assertTrue(a.record_terminal(g.run.name,task)) # retry is idempotent
                a.tick()
            self.assertEqual({r["rule_id"]:r["state"] for r in a.list()["recent"]},{"hash":"completed","one":"completed","two":"completed"})
            notices=rem.notices()
            self.assertEqual(len(notices),3)
            self.assertEqual({n["title"] for n in notices},{"Local check","Hook one","Hook two"})
            a.close()
    def test_missing_submitted_task_is_unconfirmed_and_scheduler_continues(self):
        class Fake:
            def __init__(self):self.calls=0;self.run=Path("fixture-run")
            def task_record(self,tid):return None
            def submit(self,_):self.calls+=1;raise AssertionError("missing task must not replay")
        with tempfile.TemporaryDirectory() as d:
            root=Path(d);now=[1760000000];clock=lambda:now[0];rem=Reminders(root,clock=clock);g=Fake()
            a=Automations(root,g,rem,clock=clock,start_worker=False)
            a.put({"id":"already-dispatched","kind":"schedule","title":"Local check","interval_s":60,"first_due":now[0],"action":{"kind":"hash","name":"notes.txt"},"confirm":True})
            a._schedule();old=a._claim();self.assertIsNotNone(old)
            # Represents a committed occurrence link with missing task metadata,
            # e.g. a private run archive no longer present. No real action ran.
            a._result(old["id"],"submitted",g.run.name,17,False)
            a.put({"id":"other","kind":"schedule","title":"Other reminder","interval_s":60,"first_due":now[0],"action":{"kind":"reminder"},"confirm":True})
            a.tick();a.tick()
            states={r["rule_id"]:r["state"] for r in a.list()["recent"]}
            self.assertEqual(states,{"already-dispatched":"unconfirmed","other":"completed"})
            self.assertEqual(g.calls,0)
            notices=rem.notices();self.assertEqual(len(notices),2)
            self.assertIn("unconfirmed",next(n for n in notices if n["title"]=="Local check")["body"])
            a.close()
    def test_claim_crash_not_replayed_and_notice_atomic(self):
        class Fake:
            def __init__(self):self.calls=0;self.run=Path("fixture-run")
            def submit(self,_):self.calls+=1;raise AssertionError("a claimed occurrence must not replay")
        with tempfile.TemporaryDirectory() as d:
            root=Path(d);now=[1760000000];clock=lambda:now[0];rem=Reminders(root,clock=clock);g=Fake()
            a=Automations(root,g,rem,clock=clock,start_worker=False)
            a.put({"id":"claimed","kind":"schedule","title":"Local check","interval_s":60,"first_due":now[0]-3600,"action":{"kind":"hash","name":"notes.txt"},"confirm":True})
            a._schedule();self.assertIsNotNone(a._claim());a.close()
            a=Automations(root,g,rem,clock=clock,start_worker=False);a.tick();a.tick()
            self.assertEqual(g.calls,0);self.assertEqual(a.list()["recent"][0]["state"],"unconfirmed")
            notices=rem.notices();self.assertEqual(len(notices),1);self.assertIn("unconfirmed",notices[0]["body"])
            rem.acknowledge(notices[0]["id"]);a.tick();self.assertTrue(rem.notices()[0]["read"])

if __name__=="__main__":unittest.main()

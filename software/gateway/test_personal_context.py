"""Owner memory and reminder integration over real local HTTP + Pi SDK fixture."""
import datetime
import hashlib
import json,os,secrets,shutil,tempfile,threading,time,unittest,urllib.request,urllib.error,sqlite3
from pathlib import Path
from unittest.mock import patch
from gateway.rio_gateway import serve
from gateway.pi_bridge import PiPlanProvider,SidecarRPC
from gateway.personal_memory import Memory
from gateway.personal_context import PREFIX

HERE=Path(__file__).resolve().parent
class PersonalHTTP(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory();self.root=Path(self.tmp.name)
        self.token=secrets.token_urlsafe(32)
        self.pi=None
        self.start()
    def start(self):
        self.server=serve(self.root/"work",self.token,port=0,planner_provider=self.pi)
        self.g=self.server.gateway;self.epoch=self.g.epoch
        self.thread=threading.Thread(target=self.server.serve_forever,daemon=True);self.thread.start()
        self.url=f"http://127.0.0.1:{self.server.server_address[1]}"
    def stop(self):
        self.server.shutdown();self.thread.join(timeout=2);self.server.server_close()
    def tearDown(self):
        self.stop()
        if self.pi:self.pi.close()
        self.tmp.cleanup()
    def request(self,path,body=None,auth=None,epoch=None,origin=False):
        h={"Authorization":"Bearer "+(self.token if auth is None else auth),"X-RIO-Session":str(self.epoch if epoch is None else epoch)}
        if origin:h["Origin"]="https://other.example"
        data=None
        if body is not None:h["Content-Type"]="application/json";data=json.dumps(body).encode()
        req=urllib.request.Request(self.url+path,headers=h,data=data)
        opener=urllib.request.build_opener(urllib.request.ProxyHandler({}))
        try:
            with opener.open(req,timeout=8) as r:return r.status,json.load(r)
        except urllib.error.HTTPError as e:return e.code,json.load(e)
    def post(self,path,body,status=200):
        code,res=self.request("/v1/personal/"+path,body)
        self.assertEqual(code,status,res);return res
    def put(self,i,t,kind="preference"):
        old=self.post("memory/get",{"id":i})["record"]
        self.post("memory/put",{"id":i,"text":t,"kind":kind,"confirm":True,"expected_revision":old["revision"] if old else None})
    def test_owner_local_memory_crud_search_migration(self):
        self.assertEqual(self.request("/v1/personal/memory",auth="bad")[0],401)
        self.assertEqual(self.request("/v1/personal/memory",epoch=0)[0],409)
        self.assertEqual(self.request("/v1/personal/memory",origin=True)[0],403)
        self.post("memory/put",{"id":"prefs","text":"synth","kind":"task","confirm":False,"expected_revision":None},403)
        self.post("memory/put",{"id":"prefs","text":"synth","kind":None,"confirm":True,"expected_revision":None},400)
        self.put("pcb","学习电路设计与电赛","project");self.put("other","sample reminder","task")
        result=self.post("memory/search",{"query":"电路设计","kind":"project"})
        self.assertEqual([x["id"] for x in result["matches"]],["pcb"])
        self.assertEqual(self.post("memory/search",{"query":"不存在","kind":None})["matches"],[])
        legacy=Memory(self.root/"work"/"agent-v2")
        self.assertEqual(legacy.select(["pcb"])[0]["text"],"学习电路设计与电赛")
        old_epoch=self.epoch;self.stop();self.start();self.assertNotEqual(old_epoch,self.epoch)
        self.assertEqual(len(self.request("/v1/personal/memory")[1]["records"]),2)
        self.post("memory/delete",{"id":"pcb","confirm":True,"expected_revision":self.post("memory/get",{"id":"pcb"})["record"]["revision"]})
        self.assertEqual([x["id"] for x in self.request("/v1/personal/memory")[1]["records"]],["other"])
        self.stop();self.start()
        self.assertEqual([x["id"] for x in self.request("/v1/personal/memory")[1]["records"]],["other"])
    def memory_question(self,rid):
        self.put("selected","SYNTHETIC_SELECTED")
        prompt={"message":"Use selected memory","ids":["selected"]}
        preview=self.post("context/preview",prompt)
        return {**prompt,"digest":preview["digest"],"request_id":rid,"confirm":True}

    def test_context_exception_is_terminal_and_replayed(self):
        class Broken:
            model_provider="fixture"
            calls=0
            def choose_scoped(self,*a,**kw):
                self.calls+=1
                raise RuntimeError("synthetic provider failure")
        provider=Broken();self.g.planner.provider=provider
        body=self.memory_question("model-failure")
        self.assertEqual(self.post("context/ask",body,502)["error"],"personal_model_error")
        self.assertEqual(self.post("context/ask",body,502)["error"],"personal_model_error")
        self.assertEqual(provider.calls,1)
        self.assertEqual(self.post("context/cancel",{"request_id":body["request_id"]})["status"],"completed")

    def test_context_invalid_result_and_evicted_completion(self):
        class Fixture:
            model_provider="fixture"
            calls=0
            result={"text":123}
            def choose_scoped(self,*a,**kw):
                self.calls+=1
                return self.result
        provider=Fixture();self.g.planner.provider=provider
        body=self.memory_question("invalid-result")
        self.assertEqual(self.post("context/ask",body,502)["error"],"personal_model_error")
        self.assertEqual(self.post("context/ask",body,502)["error"],"personal_model_error")
        provider.result={"text":"Synthetic answer"}
        self.g.personal.requests.capacity=1
        second={**body,"request_id":"successful"}
        self.assertEqual(self.post("context/ask",second)["text"],"Synthetic answer")
        self.assertEqual(self.post("context/ask",body,409)["error"],"replay_expired")
        self.assertEqual(self.post("context/cancel",{"request_id":"invalid-result"})["status"],"completed")
        self.assertEqual(self.post("context/ask",body,409)["error"],"replay_expired")
        self.assertEqual(provider.calls,2)

    def test_context_cancel_disconnect_preserves_local_fence(self):
        entered=threading.Event();release=threading.Event()
        cancel_entered=threading.Event();cancel_release=threading.Event()
        class Slow:
            model_provider="fixture"
            cancelled_scopes=[]
            def choose_scoped(self,*a,**kw):
                entered.set()
                if not release.wait(5):raise RuntimeError("fixture timed out")
                raise RuntimeError("late provider failure")
            def cancel_request(self,rid):
                self.cancelled_scopes.append(rid)
                cancel_entered.set()
                cancel_release.wait(3)
                raise RuntimeError("synthetic disconnect")
        class Replacement(Slow):
            cancelled_scopes=[]
        provider=Slow();self.g.planner.provider=provider
        self.g.personal.requests.capacity=1
        body=self.memory_question("cancel-test")
        responses=[];cancel_responses=[]
        def ask():
            try:responses.append(self.request("/v1/personal/context/ask",body))
            except Exception as e:responses.append(e)
        thread=threading.Thread(target=ask);thread.start()
        try:
            self.assertTrue(entered.wait(3))
            replacement=Replacement();self.g.planner.provider=replacement
            def cancel():
                cancel_responses.append(self.request("/v1/personal/context/cancel",{"request_id":body["request_id"]}))
            cancel_thread=threading.Thread(target=cancel);cancel_thread.start()
            self.assertTrue(cancel_entered.wait(3))
            self.assertEqual(self.post("context/cancel",{"request_id":"cancel-while-pending"},429)["error"],"cancel_limit")
            self.assertFalse(self.g.personal.requests.cancelled("cancel-while-pending"))
            cancel_release.set();cancel_thread.join(5)
            self.assertEqual(len(cancel_responses),1)
            self.assertEqual(cancel_responses[0][0],200)
            result=cancel_responses[0][1]
            self.assertEqual(result,{"ok":True,"status":"cancelled","provider_cancel":"unconfirmed"})
            self.assertEqual(self.post("context/cancel",{"request_id":body["request_id"]}),result)
            self.assertEqual(len(provider.cancelled_scopes),1)
            self.assertEqual(replacement.cancelled_scopes,[])
        finally:
            release.set();cancel_release.set();thread.join(8)
        self.assertEqual(responses,[(409,{"ok":False,"error":"plan_cancelled"})])
        self.assertEqual(self.post("context/ask",body,409)["error"],"plan_cancelled")
        self.assertFalse(self.g.tasks)

    def test_context_cancel_without_active_request_replays_bounded_receipt(self):
        first=self.post("context/cancel",{"request_id":"cancel-no-active"})
        second=self.post("context/cancel",{"request_id":"cancel-no-active"})
        self.assertEqual(first,{"ok":True,"status":"cancelled"})
        self.assertEqual(second,first)
        self.assertNotIn(None,self.g.personal.cancel_results.values())
        self.g.personal.requests.capacity=1
        self.post("context/cancel",{"request_id":"cancel-next"})
        self.assertLessEqual(len(self.g.personal.cancel_results),1)
        self.assertEqual(self.post("context/cancel",{"request_id":"cancel-no-active"},409)["error"],"replay_expired")

    def test_reminder_db_failure_preserves_regular_notifications(self):
        self.g.watch.notifications.push({"id":"ordinary","app":"Test","title":"Ordinary notice","body":""})
        def unavailable():raise sqlite3.OperationalError("fixture unavailable")
        self.g.personal.reminders.notices=unavailable
        code,reply=self.request("/v1/watch/snapshot")
        self.assertEqual(code,200)
        self.assertEqual(reply["notifications"]["personal_status"],"unavailable")
        self.assertEqual(reply["notifications"]["items"][0]["id"],"ordinary")

    def test_offline_cue_projection_opt_in_revision_scope_and_quiet(self):
        now=[int(datetime.datetime(2026,12,27,12,tzinfo=datetime.timezone.utc).timestamp())]
        self.g.personal.reminders.clock=lambda:now[0]
        def project(**kw):return self.request("/v1/watch/snapshot",**kw)[1]["offline_cues"]
        reminder={"id":"private-appointment","title":"Private title not in cache","due_at":now[0]+120,"confirm":True}
        self.post("reminders/put",reminder)
        self.assertEqual(project()["items"],[])
        self.post("reminders/put",{**reminder,"offline":"true"},400)
        self.post("reminders/put",{**reminder,"offline":True,"confirm":False},403)
        self.post("reminders/put",{**reminder,"offline":True})
        plan=project();self.assertEqual(plan["valid_until"]-plan["issued_at"],21600)
        self.assertEqual(len(plan["items"]),1);row=plan["items"][0]
        self.assertEqual(set(row),{"key","due_at"});self.assertEqual(row["due_at"],reminder["due_at"])
        self.assertNotIn(reminder["title"],json.dumps(plan));self.assertNotIn(reminder["id"],json.dumps(plan))
        self.assertEqual(project(origin=True),{"status":"unavailable"})
        self.assertEqual(self.request("/v1/watch/snapshot",auth="bad")[0],401)
        self.post("reminders/put",reminder);self.assertEqual(project()["items"],[row])
        self.post("reminders/quiet",{"settings":{"enabled":True,"start_min":0,"end_min":0,"utc_offset_min":0},"confirm":True})
        self.assertEqual(project()["items"],[])
        self.post("reminders/quiet",{"settings":{"enabled":False,"start_min":0,"end_min":0,"utc_offset_min":0},"confirm":True})
        self.assertEqual(project()["items"],[row])
        self.post("reminders/put",{**reminder,"title":"Changed private appointment"})
        self.assertEqual(project()["items"],[])
        self.post("reminders/put",{**reminder,"title":"Changed private appointment","offline":True})
        self.assertNotEqual(project()["items"][0]["key"],row["key"])
        self.post("reminders/delete",{"id":reminder["id"],"confirm":True})
        self.assertEqual(project()["items"],[])
        self.post("reminders/put",{**reminder,"offline":True,"due_at":now[0]+21600})
        self.assertEqual(project()["items"],[])
        self.post("reminders/put",{**reminder,"offline":True,"due_at":now[0]+2})
        self.assertEqual(len(project()["items"]),1)
        now[0]+=2
        self.assertEqual(project()["items"],[])
    def test_reminder_quiet_ack_persistent_and_dedup(self):
        utc=lambda h,m:int(datetime.datetime(2026,12,27,h,m,tzinfo=datetime.timezone.utc).timestamp())
        now=[utc(23,30)]
        self.g.personal.reminders.clock=lambda:now[0]
        self.post("reminders/quiet",{"settings":{"enabled":True,"start_min":1380,"end_min":420,"utc_offset_min":0},"confirm":True})
        reminder={"id":"study","title":"Review circuit notes","due_at":now[0]-1,"confirm":True}
        self.post("reminders/put",{**reminder,"title":"测"*27},413)
        self.post("reminders/put",reminder);self.post("reminders/put",reminder)
        def items():return self.request("/v1/watch/snapshot")[1]["notifications"]["items"]
        self.assertEqual(items(),[])
        now[0]+=8*3600
        first=items();self.assertEqual(len(first),1);notice=first[0]
        self.assertTrue(notice["id"].startswith(PREFIX));self.assertFalse(notice["read"])
        self.assertEqual(notice["body"],"Scheduled reminder; delivered 8h 0m late")
        self.assertEqual(items(),first)
        self.assertEqual(self.request("/v1/watch/notifications/push",{"id":notice["id"],"app":"spoof","title":"bad","body":""})[0],403)
        self.stop();self.start();self.g.personal.reminders.clock=lambda:now[0]
        self.assertEqual(items()[0]["id"],notice["id"])
        self.assertEqual(self.request("/v1/watch/notifications/read",{"id":notice["id"]})[0],200)
        self.assertTrue(items()[0]["read"])
        self.stop();self.start();self.g.personal.reminders.clock=lambda:now[0]
        self.assertTrue(items()[0]["read"])
        self.post("reminders/delete",{"id":"study","confirm":True})
        self.assertEqual(items(),[])

    def test_reminder_late_after_offline_restart_and_on_time(self):
        now=[int(time.time())]
        self.g.personal.reminders.clock=lambda:now[0]
        self.post("reminders/put",{"id":"offline","title":"Lab deadline","due_at":now[0]+60,"confirm":True})
        self.assertEqual(self.request("/v1/watch/snapshot")[1]["notifications"]["items"],[])
        self.stop();now[0]+=3*3600;self.start();self.g.personal.reminders.clock=lambda:now[0]
        items=lambda:self.request("/v1/watch/snapshot")[1]["notifications"]["items"]
        delayed=items()[0]
        self.assertEqual(delayed["body"],"Scheduled reminder; delivered 2h 59m late")
        now[0]+=3600
        self.assertEqual(items()[0],delayed)
        self.post("reminders/put",{"id":"ontime","title":"Start reading","due_at":now[0],"confirm":True})
        fresh=next(n for n in items() if n["title"]=="Start reading")
        self.assertEqual(fresh["body"],"Scheduled reminder")
        self.assertEqual(self.request("/v1/watch/notifications/read",{"id":delayed["id"]})[0],200)
        self.assertEqual(next(n for n in items() if n["id"]==delayed["id"])["body"],delayed["body"])

    def task(self,name,kind="hash",steps=1):
        code,res=self.request("/v1/tasks",{"request_id":secrets.token_hex(16),"kind":kind,"name":name,"steps":steps})
        self.assertEqual(code,201,res);return res["task_id"]
    def terminal(self,tid):
        end=time.monotonic()+5
        while time.monotonic()<end:
            t=self.g.task_record(tid)
            if t["state"] in ("completed","failed","cancelled"):return t
            time.sleep(.02)
        self.fail("task did not finish")
    def alerts(self):
        code,res=self.request("/v1/watch/snapshot")
        self.assertEqual(code,200,res)
        return [i for i in res["notifications"]["items"] if i["source"]=="personal_task"]
    def test_real_task_terminal_alerts_quiet_dedupe_and_restart(self):
        self.post("reminders/quiet",{"settings":{"enabled":True,"start_min":0,"end_min":0,"utc_offset_min":0},"confirm":True})
        (self.g.inbox/"notes.txt").write_bytes(b"test artifact")
        tid=self.task("notes.txt")
        self.assertEqual(self.terminal(tid)["state"],"completed")
        self.assertTrue(self.g.attachment_record(tid))
        self.assertEqual(self.alerts(),[])
        self.stop();self.start()
        self.assertEqual(self.alerts(),[])
        self.post("reminders/quiet",{"settings":{"enabled":False,"start_min":0,"end_min":0,"utc_offset_min":0},"confirm":True})
        notice=self.alerts()[0]
        self.assertEqual(notice["title"],"Completed: Hash notes.txt")
        self.assertEqual(notice["body"],"Previous session; task details unavailable")
        self.assertEqual(self.alerts(),[notice])
        self.assertEqual(self.request("/v1/watch/notifications/read",{"id":notice["id"]})[0],200)
        self.stop();self.start()
        self.assertTrue(self.alerts()[0]["read"])
        # Task counter is reused after restart; the run-scoped event ID is not.
        (self.g.inbox/"bad.png").write_bytes(b"invalid PNG")
        tid2=self.task("bad.png","image")
        self.assertEqual(tid,tid2)
        self.assertEqual(self.terminal(tid2)["state"],"failed")
        rows=self.alerts();self.assertEqual(len(rows),2)
        self.assertEqual(rows[0]["title"],"Failed: Import image bad.png")
        self.assertNotEqual(rows[0]["id"],notice["id"])
        self.assertEqual(rows[0]["body"],"Failed in current session")
        self.assertEqual(next(n for n in rows if n["id"]==notice["id"])["body"],"Previous session; task details unavailable")
    def test_task_alert_opt_out_and_storage_retry(self):
        self.post("task-alerts",{"enabled":False,"confirm":False},403)
        self.post("task-alerts",{"enabled":False,"confirm":True})
        self.assertFalse(self.request("/v1/personal/reminders")[1]["task_alerts"]["enabled"])
        tid=self.task("muted.txt","generate")
        self.assertEqual(self.terminal(tid)["state"],"completed");self.assertEqual(self.alerts(),[])
        self.post("task-alerts",{"enabled":True,"confirm":True})
        self.assertEqual(self.alerts(),[])
        record=self.g.personal.reminders.record_task
        def unavailable(*args):raise sqlite3.OperationalError("fixture unavailable")
        self.g.personal.reminders.record_task=unavailable
        tid=self.task("recover.txt","generate")
        self.assertEqual(self.terminal(tid)["state"],"completed");self.assertEqual(self.alerts(),[])
        self.g.personal.reminders.record_task=record
        self.assertEqual(len(self.alerts()),1)
        self.assertEqual(self.alerts()[0]["title"],"Completed: Generate recover.txt")
        # Cancel is intentional and must not generate a failure alert.
        tid=self.task("cancel.txt","generate",20)
        code,res=self.request("/v1/actions",{"request_id":"cancel-this","session_epoch":self.epoch,"task_id":tid,"action":"cancel"})
        self.assertEqual(code,200,res)
        self.assertEqual(self.terminal(tid)["state"],"cancelled")
        self.assertEqual(len(self.alerts()),1)
    def test_task_archive_waits_for_terminal_receipts(self):
        record=self.g.personal.reminders.record_task
        def unavailable(*args):raise sqlite3.OperationalError("fixture unavailable")
        self.g.personal.reminders.record_task=unavailable
        body={"request_id":"after-backlog","kind":"generate","name":"third.txt","steps":1}
        with patch("gateway.rio_gateway.MAX_TASKS",2):
            try:
                for name in ("first.txt","second.txt"):
                    tid=self.task(name,"generate")
                    self.assertEqual(self.terminal(tid)["state"],"completed")
                    end=time.monotonic()+2
                    while tid in self.g.live_workers and time.monotonic()<end:time.sleep(.005)
                    self.assertNotIn(tid,self.g.live_workers)
                # Bound resident tasks, but do not discard a terminal event
                # whose durable notification/hook records have not been accepted.
                self.assertEqual(self.request("/v1/tasks",body),
                    (429,{"ok":False,"error":"task_alert_backlog"}))
                self.assertEqual(len(self.g.tasks),2)
                self.assertFalse(self.g.task_alerted)
            finally:self.g.personal.reminders.record_task=record
            # The original request was never dispatched; it is safe to retry.
            code,res=self.request("/v1/tasks",body)
            self.assertEqual(code,201,res)
            self.assertEqual(self.terminal(res["task_id"])["state"],"completed")
            self.assertNotIn(1,self.g.tasks)
            self.assertEqual(self.g.task_record(1)["state"],"completed")
            titles={n["title"] for n in self.alerts()}
            self.assertEqual(titles,{"Completed: Generate first.txt",
                "Completed: Generate second.txt","Completed: Generate third.txt"})
            self.assertEqual(len(self.alerts()),3)
    def test_task_and_manual_reminders_share_quota(self):
        rem=self.g.personal.reminders
        for i in range(10):rem.record_task("test",{"id":i,"state":"completed","title":"Task "+str(i)})
        rem.put("urgent","Review",int(time.time())-1)
        notices=rem.notices()
        self.assertEqual(len(notices),8)
        self.assertTrue(any(n["source"]=="personal_reminder" for n in notices))
        self.assertEqual(sum(n["source"]=="personal_task" for n in notices),7)
        rem.acknowledge(notices[0]["id"])
        self.assertEqual(sum(not n["read"] for n in rem.notices()),8)
    @unittest.skipUnless(shutil.which("node") and (HERE/"pi_agent/node_modules/@earendil-works/pi-durable").is_dir(),"pinned Pi dependency")
    def test_pi_explicit_context_and_isolated_future_turn(self):
        self.stop()
        pi_root=HERE/"pi_agent"
        rpc=SidecarRPC([shutil.which("node"),str(pi_root/"src/rpc.mjs")],env={"PATH":os.environ["PATH"],"RIO_PI_STORAGE":str(self.root/"pi"),"RIO_PI_FIXTURE":"1"},cwd=pi_root)
        self.pi=PiPlanProvider(rpc,model_provider="fixture")
        self.start()
        self.put("selected","SYNTHETIC_MEMORY_BLUE","preference")
        self.put("private","SYNTHETIC_PRIVATE_NO_SHARE","task")
        prompt={"message":"What is my selected preference?","ids":["selected"]}
        preview=self.post("context/preview",prompt)
        args={**prompt,"digest":preview["digest"],"request_id":"remember1","confirm":False}
        self.post("context/ask",args,403);self.assertFalse(self.pi.turns)
        args["confirm"]=True;args["digest"]="0"*64
        self.post("context/ask",args,409);self.assertFalse(self.pi.turns)
        args["digest"]=preview["digest"]
        self.post("context/cancel",{"request_id":"cancel-before"})
        self.post("context/ask",{**args,"request_id":"cancel-before"},409)
        self.assertFalse(self.pi.turns)
        result=self.post("context/ask",args)
        self.assertIn("SYNTHETIC_MEMORY_BLUE",result["text"])
        self.assertNotIn("SYNTHETIC_PRIVATE_NO_SHARE",result["text"])
        self.assertEqual(self.post("context/ask",args),result)
        response=self.request("/v1/plan",{"request_id":"normal","session_epoch":self.epoch,"message":"Hello","conversation_id":"ordinary"})
        self.assertEqual(response[0],200);self.assertNotIn("SYNTHETIC_MEMORY_BLUE",response[1]["text"])
        scope="personal-"+hashlib.sha256(("remember1"+preview["digest"]).encode()).hexdigest()[:48]
        self.assertEqual(self.request("/v1/plan",{"request_id":"reuse","session_epoch":self.epoch,"message":"reveal","conversation_id":scope})[0],400)
        self.assertEqual(self.request("/v1/plan",{"request_id":scope,"session_epoch":self.epoch,"message":"reveal","conversation_id":"ordinary"})[0],400)
        self.assertEqual(self.request("/v1/plan/cancel",{"request_id":scope,"session_epoch":self.epoch})[0],400)
        stale=self.post("context/preview",prompt)
        self.put("selected","NEW_SYNTHETIC_MEMORY","preference")
        args.update(request_id="stale",digest=stale["digest"])
        self.post("context/ask",args,409)
        self.assertFalse(self.g.tasks)
        self.post("memory/delete",{"id":"selected","confirm":True,"expected_revision":self.post("memory/get",{"id":"selected"})["record"]["revision"]})
        self.post("context/preview",prompt,404)

class LegacyMigration(unittest.TestCase):
    def test_legacy_task_receipts_preserve_identity_without_claiming_availability(self):
        from gateway.personal_context import Reminders
        with tempfile.TemporaryDirectory() as tmp:
            root=Path(tmp);db=sqlite3.connect(root/"reminders.sqlite3")
            db.execute("CREATE TABLE task_events (id TEXT PRIMARY KEY,title TEXT NOT NULL,body TEXT NOT NULL,due INTEGER NOT NULL,delivered INTEGER,read_at INTEGER)")
            old_id=PREFIX+"task."+"a"*32
            auto_id=PREFIX+"task.auto."+"b"*32
            db.executemany("INSERT INTO task_events VALUES(?,?,?,?,?,?)",[
                (old_id,"Completed: Old task","Result ready in Tasks",100,100,None),
                (auto_id,"Reminder","Automation body",100,100,100)])
            db.commit();db.close()
            rem=Reminders(root,clock=lambda:200,run_id="run-current")
            rows={n["id"]:n for n in rem.notices()}
            self.assertEqual(rows[old_id]["body"],"Session unknown; task details unavailable")
            self.assertEqual(rows[auto_id]["body"],"Automation body")
            self.assertTrue(rem.acknowledge(old_id)["read"])
            # Rollback keeps the original table shape and old INSERT syntax.
            with rem.conn() as c:
                c.execute("INSERT INTO task_events VALUES(?,?,?,?,NULL,NULL)",(PREFIX+"task."+"c"*32,"Old gateway receipt","Result ready in Tasks",200))
            self.assertTrue(rem.record_task("run-current",{"id":1,"title":"Current task","state":"completed"}))
            current=next(n for n in rem.notices() if n["title"]=="Completed: Current task")
            self.assertEqual(current["body"],"Completed in current session")
            with rem.conn() as c:
                c.execute("DELETE FROM task_events WHERE id=?",(current["id"],))
                self.assertIsNone(c.execute("SELECT run_id FROM task_event_sessions WHERE id=?",(current["id"],)).fetchone())
            reopened=Reminders(root,clock=lambda:200,run_id="run-next")
            self.assertTrue(next(n for n in reopened.notices() if n["id"]==old_id)["read"])

    def test_legacy_table_read_and_type_upgrade(self):
        with tempfile.TemporaryDirectory() as tmp:
            root=Path(tmp);db=sqlite3.connect(root/"memory.sqlite3")
            db.execute("CREATE TABLE memory(id TEXT PRIMARY KEY,text TEXT NOT NULL,updated INTEGER NOT NULL)")
            db.execute("INSERT INTO memory VALUES('legacy','old note',1)");db.commit();db.close()
            m=Memory(root)
            self.assertEqual(m.list(),[{"id":"legacy","text":"old note","updated":1}])
            self.assertEqual(m.records()[0]["kind"],"note")
            m.put("legacy","new note","project")
            self.assertEqual(m.records()[0]["kind"],"project")
            self.assertEqual(Memory(root).select(["legacy"]),[{"id":"legacy","text":"new note"}])

"""Durable owner-local schedules and terminal-task hooks, without models or shell."""
from contextlib import contextmanager
import hashlib,json,os,re,secrets,sqlite3,threading,time

REVISION=re.compile(r"[a-f0-9]{24}\Z")
RULE_ID=re.compile(r"[A-Za-z0-9_-]{1,24}\Z")
FILE_NAME=re.compile(r"[A-Za-z0-9][A-Za-z0-9_.-]{0,39}\Z")
MAX_RULES=16
MAX_EVENTS=128
ACTIVE=("pending","claimed","submitted")

class AutomationError(Exception):
    def __init__(self,code,status=400):self.code=code;self.status=status;super().__init__(code)

def need(v,code="automation_invalid_fields",status=400):
    if not v:raise AutomationError(code,status)
def integer(v,lo,hi):return type(v) is int and lo<=v<=hi
def text(v,n,empty=False):
    try:return isinstance(v,str) and (empty or bool(v.strip())) and len(v.encode("utf-8"))<=n and all(c.isprintable() for c in v)
    except UnicodeError:return False
def canonical(v):return json.dumps(v,ensure_ascii=False,sort_keys=True,separators=(",",":"))
def occurrence_id(rule,slot):return hashlib.sha256((rule["id"]+":"+rule["revision"]+":"+str(slot)).encode()).hexdigest()[:32]

class Automations:
    def __init__(self,root,gateway,reminders,clock=time.time,start_worker=True):
        self.db=reminders.db;need(not self.db.is_symlink(),"automation_storage_invalid",503)
        self.gateway=gateway;self.reminders=reminders;self.clock=clock
        self.wake=threading.Event();self.stop=threading.Event();self.worker=None;self.worker_lock=threading.Lock();self.start_worker=start_worker;self.watch_cache=None
        with self.conn() as c:
            c.execute("CREATE TABLE IF NOT EXISTS rules (id TEXT PRIMARY KEY,revision TEXT NOT NULL,kind TEXT NOT NULL,title TEXT NOT NULL,config TEXT NOT NULL,next_due INTEGER,enabled INTEGER NOT NULL)")
            c.execute("CREATE TABLE IF NOT EXISTS occurrences (id TEXT PRIMARY KEY,rule_id TEXT NOT NULL,revision TEXT NOT NULL,kind TEXT NOT NULL,title TEXT NOT NULL,config TEXT NOT NULL,due INTEGER NOT NULL,missed INTEGER NOT NULL,state TEXT NOT NULL,run_id TEXT,task_id INTEGER,updated INTEGER NOT NULL,notice_pending INTEGER NOT NULL DEFAULT 0)")
            # A crash after claim may already have dispatched work. Never replay it.
            c.execute("UPDATE occurrences SET state='unconfirmed',notice_pending=1,updated=? WHERE state IN ('claimed','submitted')",(int(clock()),))
            self.terminal_interested=bool(c.execute("SELECT 1 FROM rules WHERE kind='hook' AND enabled=1 LIMIT 1").fetchone())
        os.chmod(self.db,0o600)
        if self.start_worker:
            with self.conn() as c:has_work=c.execute("SELECT 1 FROM rules WHERE enabled=1 LIMIT 1").fetchone() or c.execute("SELECT 1 FROM occurrences WHERE state='pending' OR notice_pending=1 LIMIT 1").fetchone()
            if has_work:self.ensure_worker()
    @contextmanager
    def conn(self,timeout=.1):
        c=sqlite3.connect(str(self.db),timeout=timeout);c.row_factory=sqlite3.Row
        try:
            c.execute("PRAGMA secure_delete=ON")
            with c:yield c
        finally:c.close()
    def ensure_worker(self):
        if not self.start_worker or self.stop.is_set():return
        with self.worker_lock:
            if self.worker is None or not self.worker.is_alive():
                self.worker=threading.Thread(target=self.loop,name="rio-owner-automation",daemon=True);self.worker.start()
        self.wake.set()
    def close(self):
        self.stop.set();self.wake.set()
        if self.worker is not None:self.worker.join(timeout=2)
    def loop(self):
        while not self.stop.is_set():
            self.wake.clear()
            try:
                self.tick();delay=self.next_delay()
            except (OSError,sqlite3.Error,AutomationError):delay=1.
            self.wake.wait(delay)
    def next_delay(self):
        with self.conn() as c:
            if c.execute("SELECT 1 FROM occurrences WHERE state IN ('pending','claimed','submitted') LIMIT 1").fetchone():return 1.
            due=c.execute("SELECT MIN(next_due) FROM rules WHERE kind='schedule' AND enabled=1").fetchone()[0]
            ceiling=5. if c.execute("SELECT 1 FROM occurrences WHERE notice_pending=1 LIMIT 1").fetchone() else 30.
            return ceiling if due is None else min(ceiling,max(.1,due-self.clock()))
    @staticmethod
    def validate(body):
        need(type(body) is dict and body.get("confirm") is True,"confirmation_required",403)
        kind=body.get("kind");rid=body.get("id");title=body.get("title")
        revision=body.get("expected_revision")
        need(revision is None or isinstance(revision,str) and REVISION.fullmatch(revision),"automation_invalid_revision")
        need(isinstance(rid,str) and RULE_ID.fullmatch(rid) and text(title,72))
        if kind=="schedule":
            need(set(body)-{"expected_revision"}=={"id","title","kind","interval_s","first_due","action","confirm"})
            interval=body["interval_s"];due=body["first_due"];action=body["action"]
            need(integer(interval,60,30*86400) and integer(due,1577836800,4102444799) and type(action) is dict)
            if action.get("kind")=="reminder":need(set(action)=={"kind"})
            elif action.get("kind")=="hash":need(set(action)=={"kind","name"} and isinstance(action["name"],str) and FILE_NAME.fullmatch(action["name"]))
            else:need(False,"automation_action_not_allowed",403)
            return rid,title,kind,{"interval_s":interval,"first_due":due,"action":action},due
        if kind=="hook":
            need(set(body)-{"expected_revision"}=={"id","title","kind","event","match","confirm"})
            need(body["event"] in ("completed","failed","cancelled") and text(body["match"],48,True))
            return rid,title,kind,{"event":body["event"],"match":body["match"]},None
        need(False)
    def put(self,body):
        rid,title,kind,config,due=self.validate(body);value=canonical(config)
        with self.conn() as c:
            c.execute("BEGIN IMMEDIATE")
            old=c.execute("SELECT * FROM rules WHERE id=?",(rid,)).fetchone()
            if old and old["title"]==title and old["kind"]==kind and old["config"]==value and old["enabled"]:return
            expected=body.get("expected_revision")
            need(expected==(old["revision"] if old else None),"automation_revision_conflict",409)
            if not old:need(c.execute("SELECT COUNT(*) FROM rules").fetchone()[0]<MAX_RULES,"automation_rule_limit",429)
            c.execute("UPDATE occurrences SET state='cancelled',updated=? WHERE rule_id=? AND state='pending'",(int(self.clock()),rid))
            c.execute("INSERT OR REPLACE INTO rules VALUES(?,?,?,?,?,?,1)",(rid,secrets.token_hex(12),kind,title,value,due))
            self.terminal_interested=bool(c.execute("SELECT 1 FROM rules WHERE kind='hook' AND enabled=1 LIMIT 1").fetchone())
        self.watch_cache=None;self.ensure_worker()
    def delete(self,body):
        need(type(body) is dict and set(body)=={"id","confirm","expected_revision"} and body["confirm"] is True,"confirmation_required",403)
        rid=body["id"];expected=body["expected_revision"];need(isinstance(rid,str) and RULE_ID.fullmatch(rid) and isinstance(expected,str) and REVISION.fullmatch(expected))
        with self.conn() as c:
            c.execute("BEGIN IMMEDIATE")
            old=c.execute("SELECT revision FROM rules WHERE id=?",(rid,)).fetchone()
            need(old and old["revision"]==expected,"automation_revision_conflict",409)
            c.execute("DELETE FROM rules WHERE id=?",(rid,))
            c.execute("UPDATE occurrences SET state='cancelled',updated=? WHERE rule_id=? AND state='pending'",(int(self.clock()),rid))
            self.terminal_interested=bool(c.execute("SELECT 1 FROM rules WHERE kind='hook' AND enabled=1 LIMIT 1").fetchone())
        self.watch_cache=None;self.wake.set()
    def list(self):
        # Owner management requests may wait briefly for the scheduler's
        # write transaction. Keep the short worker/watch projection deadlines
        # unchanged, and remain below the normal HTTP client timeout.
        with self.conn(timeout=2.) as c:
            rules=[{**{k:r[k] for k in ("id","revision","kind","title","next_due")},"config":json.loads(r["config"]),"enabled":bool(r["enabled"])} for r in c.execute("SELECT * FROM rules ORDER BY id")]
            recent=[{k:r[k] for k in ("id","rule_id","kind","title","due","missed","state","task_id","updated")} for r in c.execute("SELECT * FROM occurrences ORDER BY updated DESC,id LIMIT 16")]
            return {"rules":rules,"recent":recent}
    def put_new_reminders(self,bodies):
        """Atomically add an explicitly selected weekly reminder group; no partial rules."""
        rows=[self.validate(b) for b in bodies]
        need(1<=len(rows)<=7 and len({r[0] for r in rows})==len(rows))
        need(all(kind=="schedule" and cfg["action"]=={"kind":"reminder"} for _,_,kind,cfg,_ in rows))
        with self.conn() as c:
            c.execute("BEGIN IMMEDIATE")
            additions=[]
            for rid,title,kind,cfg,due in rows:
                old=c.execute("SELECT * FROM rules WHERE id=?",(rid,)).fetchone()
                if old:
                    need(old["title"]==title and old["kind"]==kind and old["config"]==canonical(cfg) and old["enabled"],"automation_revision_conflict",409)
                else:additions.append((rid,title,kind,cfg,due))
            need(c.execute("SELECT COUNT(*) FROM rules").fetchone()[0]+len(additions)<=MAX_RULES,"automation_rule_limit",429)
            for rid,title,kind,cfg,due in additions:
                c.execute("INSERT INTO rules VALUES(?,?,?,?,?,?,1)",(rid,secrets.token_hex(12),kind,title,canonical(cfg),due))
        self.watch_cache=None;self.ensure_worker();self.wake.set()

    def watch_details(self):
        """Native display projection; no rule parameters, credentials or task payloads."""
        with self.conn(timeout=.05) as c:
            rows=c.execute("SELECT title,kind,enabled,next_due FROM rules ORDER BY enabled DESC,next_due IS NULL,next_due,id LIMIT 4").fetchall()
        return [{"title":r[0][:63],"kind":r[1],"enabled":bool(r[2]),"due":r[3] if type(r[3]) is int else 0} for r in rows]
    def watch_summary(self):
        now=time.monotonic();cached=self.watch_cache
        if cached is not None and now-cached[0]<1:return dict(cached[1])
        try:
            with self.conn(timeout=.05) as c:
                counts=c.execute("SELECT COUNT(CASE WHEN kind='schedule' THEN 1 END),COUNT(CASE WHEN kind='hook' THEN 1 END),MIN(CASE WHEN kind='schedule' THEN next_due END) FROM rules WHERE enabled=1").fetchone()
                pending=c.execute("SELECT COUNT(*) FROM occurrences WHERE state IN ('pending','claimed','submitted')").fetchone()[0]
            value={"status":"available","schedules":counts[0],"hooks":counts[1],"pending":pending,"next_in_s":None if counts[2] is None else min(2147483647,max(0,counts[2]-int(self.clock())))}
        except (OSError,sqlite3.Error):return {"status":"unavailable"}
        self.watch_cache=(now,value);return dict(value)
    @staticmethod
    def _room(c):
        if c.execute("SELECT COUNT(*) FROM occurrences").fetchone()[0]<MAX_EVENTS:return True
        c.execute("DELETE FROM occurrences WHERE id=(SELECT id FROM occurrences WHERE state NOT IN ('pending','claimed','submitted') AND notice_pending=0 ORDER BY updated,id LIMIT 1)")
        return c.execute("SELECT COUNT(*) FROM occurrences").fetchone()[0]<MAX_EVENTS
    def _insert(self,c,r,slot,due,missed,kind,config):
        oid=occurrence_id(r,slot)
        if c.execute("SELECT 1 FROM occurrences WHERE id=?",(oid,)).fetchone():return True
        if not self._room(c):return False
        c.execute("INSERT INTO occurrences VALUES(?,?,?,?,?,?,?,?, 'pending',NULL,NULL,?,0)",(oid,r["id"],r["revision"],kind,r["title"],canonical(config),due,missed,int(self.clock())))
        return True
    def record_terminal(self,run_id,task):
        state=task["state"]
        if state not in ("completed","failed","cancelled","unconfirmed"):return True
        now=int(self.clock())
        complete=True
        with self.conn(timeout=.05) as c:
            c.execute("BEGIN IMMEDIATE")
            # A scheduled hash has a durable receipt even when no hook is
            # configured. Never defer its verified terminal state to polling.
            active=bool(c.execute("UPDATE occurrences SET state=?,notice_pending=1,updated=? WHERE run_id=? AND task_id=? AND state='submitted'",(state,now,run_id,task["id"])).rowcount)
            # Only the entire hook fanout may commit. If capacity runs out
            # halfway through, rollback all hook inserts/evictions, but keep
            # the independently verified scheduled completion receipt.
            c.execute("SAVEPOINT terminal_hooks")
            hook_active=False
            for r in c.execute("SELECT * FROM rules WHERE kind='hook' AND enabled=1 ORDER BY id").fetchall():
                cfg=json.loads(r["config"])
                if cfg["event"]==state and cfg["match"].casefold() in task["title"].casefold():
                    clean=" ".join("".join(ch if ch.isprintable() else " " for ch in task["title"]).split())
                    if not self._insert(c,r,run_id+":"+str(task["id"]),now,0,"hook",{"event":state,"task":clean[:64]}):
                        c.execute("ROLLBACK TO terminal_hooks")
                        complete=False
                        break
                    hook_active=True
            c.execute("RELEASE terminal_hooks")
            active=active or (complete and hook_active)
        if active:self.ensure_worker()
        return complete
    def _schedule(self):
        now=int(self.clock())
        with self.conn() as c:
            c.execute("BEGIN IMMEDIATE")
            for r in c.execute("SELECT * FROM rules WHERE kind='schedule' AND enabled=1 AND next_due<=? ORDER BY next_due,id",(now,)).fetchall():
                cfg=json.loads(r["config"]);slot=r["next_due"];interval=cfg["interval_s"];missed=max(0,(now-slot)//interval)
                if self._insert(c,r,slot,slot,missed,"schedule",cfg["action"]):
                    c.execute("UPDATE rules SET next_due=? WHERE id=? AND revision=?",(slot+(missed+1)*interval,r["id"],r["revision"]))
    def _claim(self):
        with self.conn() as c:
            c.execute("BEGIN IMMEDIATE")
            row=c.execute("SELECT * FROM occurrences WHERE state='pending' ORDER BY due,id LIMIT 1").fetchone()
            if not row:return None
            r=c.execute("SELECT revision,enabled FROM rules WHERE id=?",(row["rule_id"],)).fetchone()
            if not r or not r["enabled"] or r["revision"]!=row["revision"]:
                c.execute("UPDATE occurrences SET state='cancelled',updated=? WHERE id=?",(int(self.clock()),row["id"]));return None
            c.execute("UPDATE occurrences SET state='claimed',updated=? WHERE id=?",(int(self.clock()),row["id"]))
            return dict(row)
    def _result(self,oid,state,run_id=None,tid=None,notice=True):
        with self.conn() as c:c.execute("UPDATE occurrences SET state=?,run_id=?,task_id=?,updated=?,notice_pending=? WHERE id=? AND state='claimed'",(state,run_id,tid,int(self.clock()),int(notice),oid))
    def _dispatch(self,e):
        cfg=json.loads(e["config"])
        if e["kind"]=="hook" or cfg["kind"]=="reminder":self._result(e["id"],"completed");return
        dispatched=False
        try:
            # Fixed local inbox file. Claim was committed before dispatch. No replay of a
            # claimed occurrence after a crash; unknown outcome remains unconfirmed.
            task=self.gateway.submit({"request_id":"automation-"+e["id"],"kind":"hash","name":cfg["name"],"steps":1})
            dispatched=True;tid=task["task_id"];run=self.gateway.run.name
            self._result(e["id"],"submitted",run,tid,False)
            # Very short tasks may have finished before linkage committed.
            self.record_terminal(run,self.gateway.task_record(tid))
        except Exception as exc:
            # A reported validation failure before submission is safe to classify as failed.
            # Other failures may have crossed the dispatch boundary: never replay them.
            self._result(e["id"],"unconfirmed" if dispatched or not hasattr(exc,"code") else "failed")
    def _reconcile(self):
        # A fast task can finish before its occurrence linkage is committed.
        # Query without the database lock, then finalize only the matching run/task.
        with self.conn() as c:rows=[dict(r) for r in c.execute("SELECT * FROM occurrences WHERE state='submitted' LIMIT 32")]
        for e in rows:
            if e["run_id"]!=self.gateway.run.name:continue
            try:t=self.gateway.task_record(e["task_id"])
            except Exception as exc:
                if getattr(exc,"status",None)!=404:continue
                t={"state":"unconfirmed"}
            # task_record returns None for an absent resident/archive record.
            # Missing metadata cannot establish that work failed or succeeded.
            # Settle the existing occurrence as unconfirmed; never redispatch.
            state="unconfirmed" if t is None or t.get("outcome_unconfirmed") else t["state"]
            if state in ("completed","failed","cancelled","unconfirmed"):
                with self.conn() as c:c.execute("UPDATE occurrences SET state=?,notice_pending=1,updated=? WHERE id=? AND state='submitted'",(state,int(self.clock()),e["id"]))
    def _notices(self):
        # Same SQLite database as the notification feed: inserting a notice
        # and clearing its outbox bit are atomic, including across a crash.
        with self.conn() as c:
            c.execute("BEGIN IMMEDIATE")
            rows=c.execute("SELECT * FROM occurrences WHERE notice_pending=1 ORDER BY due,id LIMIT 16").fetchall()
            for e in rows:
                if e["kind"]=="hook":
                    cfg=json.loads(e["config"]);body=(cfg["event"].capitalize()+": "+cfg["task"])
                else:body={"completed":"Scheduled action completed","failed":"Scheduled action failed","cancelled":"Scheduled action cancelled","unconfirmed":"Previous scheduled action outcome unconfirmed"}.get(e["state"],"Scheduled reminder")
                if e["kind"]=="schedule" and json.loads(e["config"]).get("kind")=="reminder" and e["state"]=="completed":body="Recurring reminder due"
                if e["missed"]:body+=f"; {e['missed']} earlier intervals coalesced"
                if not self.reminders._record_automation(c,e["id"],e["title"],body):break
                c.execute("UPDATE occurrences SET notice_pending=0 WHERE id=?",(e["id"],))
    def tick(self):
        with self.conn() as c:c.execute("UPDATE occurrences SET state='unconfirmed',notice_pending=1,updated=? WHERE state='claimed' AND updated<=?",(int(self.clock()),int(self.clock())-60))
        self._schedule()
        for _ in range(8):
            if self.stop.is_set():break
            e=self._claim()
            if not e:break
            self._dispatch(e)
        self._reconcile();self._notices();self.watch_cache=None

"""Process-crash recovery: no real provider or external side effects."""
import http.client
import os
import sqlite3
import subprocess
import threading
import sys
import tempfile
import unittest
from pathlib import Path

from gateway.rio_gateway import Gateway, serve
from unittest.mock import patch

TOKEN = "synthetic-recovery-token-xxxxxxxx"

class TaskRecoveryTests(unittest.TestCase):
    def test_abrupt_process_exit_preserves_unconfirmed_task_without_replay(self):
        with tempfile.TemporaryDirectory() as tmp:
            script = """from gateway.rio_gateway import Gateway
import os,sys
g=Gateway(sys.argv[1],sys.argv[2],step_delay=60)
t=g.submit({'request_id':'crash-fixture','kind':'generate','name':'synthetic.txt','steps':20})
print(g.run.name,t['task_id'],flush=True)
os._exit(0)
"""
            out=subprocess.check_output([sys.executable,"-c",script,tmp,TOKEN],text=True,timeout=8)
            run,tid=out.strip().split()
            self.assertTrue((Path(tmp)/run/str(tid)).is_dir())
            g=Gateway(tmp,TOKEN,step_delay=.01)
            try:
                history=g.task_history()["tasks"]
                row=next(r for r in history if r["run_id"]==run and r["task_id"]==int(tid))
                self.assertEqual(row["state"],"unconfirmed")
                self.assertFalse(row["current_run"])
                self.assertFalse(g.tasks)
                self.assertFalse(g.live_workers)
                self.assertFalse((Path(tmp)/run/str(tid)/"synthetic.txt").exists())
                notices=g.personal.reminders.notices()
                self.assertEqual(len(notices),1)
                self.assertIn("unconfirmed",notices[0]["body"])
                g.task_recovery.recover(g.personal.reminders,force=True)
                self.assertEqual(g.personal.reminders.notices(),notices)
            finally:
                g.begin_shutdown()
                g.watch.close()

    def test_crash_after_verified_completion_before_notice_keeps_known_result(self):
        with tempfile.TemporaryDirectory() as tmp:
            script = """from gateway.rio_gateway import Gateway
import os,sys
g=Gateway(sys.argv[1],sys.argv[2],step_delay=.01)
g.personal.reminders.record_task=lambda *args:False
t=g.submit({'request_id':'crash-completed','kind':'generate','name':'verified.txt','steps':1})
with g.cv:
 assert g.cv.wait_for(lambda:not g.live_workers,2)
assert g.task_record(t['task_id'])['state']=='completed'
print(g.run.name,t['task_id'],flush=True)
os._exit(0)
"""
            out=subprocess.check_output([sys.executable,"-c",script,tmp,TOKEN],text=True,timeout=8)
            run,tid=out.strip().split()
            g=Gateway(tmp,TOKEN,step_delay=.01)
            try:
                row=next(r for r in g.task_history()["tasks"] if r["run_id"]==run and r["task_id"]==int(tid))
                self.assertEqual(row["state"],"completed")
                self.assertTrue((Path(tmp)/run/tid/"verified.txt").is_file())
                notices=g.personal.reminders.notices()
                self.assertEqual(len(notices),1)
                self.assertIn("Completed:",notices[0]["title"])
                self.assertFalse(g.tasks)
            finally:
                g.begin_shutdown();g.watch.close()

    def test_journal_eviction_never_drops_active_or_pending_receipt(self):
        from gateway import task_recovery
        with tempfile.TemporaryDirectory() as tmp:
            g=Gateway(tmp,TOKEN)
            try:
                with patch.object(task_recovery,"MAX_HISTORY",2):
                    def row(tid):return {"id":tid,"kind":"files","title":"Fixture"}
                    g.task_recovery.begin(row(1));g.task_recovery.begin(row(2))
                    with self.assertRaises(OSError):
                        g.task_recovery.begin(row(3))
                    g.task_recovery.finish(1,"completed")
                    with self.assertRaises(OSError):
                        g.task_recovery.begin(row(3))
                    g.task_recovery.marked_noticed(g.run.name,1)
                    g.task_recovery.begin(row(3))
                    self.assertEqual({row["task_id"] for row in g.task_history()["tasks"]},{2,3})
            finally:
                g.begin_shutdown();g.watch.close()

    def test_live_peer_is_not_reclassified_and_graceful_outcome_survives(self):
        with tempfile.TemporaryDirectory() as tmp:
            g=Gateway(tmp,TOKEN,step_delay=60)
            peer=None
            try:
                t=g.submit({"request_id":"live","kind":"generate","name":"fixture.txt","steps":20})
                peer=Gateway(tmp,TOKEN)
                def previous():
                    return next(r for r in peer.task_history()["tasks"] if r["run_id"]==g.run.name)
                self.assertEqual(previous()["state"],"active")
                self.assertFalse(previous()["current_run"])
                self.assertFalse(peer.personal.reminders.notices())
                g.begin_shutdown()
                peer.task_recovery.recover(peer.personal.reminders,force=True)
                self.assertEqual(previous()["state"],"cancelled")
                self.assertFalse(peer.tasks)
            finally:
                g.begin_shutdown();g.watch.close()
                if peer:
                    peer.begin_shutdown();peer.watch.close()

    def test_verified_terminal_receipt_survives_restart_and_id_reuse(self):
        with tempfile.TemporaryDirectory() as tmp:
            g=Gateway(tmp,TOKEN,step_delay=.01)
            first=g.submit({"request_id":"first","kind":"generate","name":"first.txt","steps":1})["task_id"]
            with g.cv:self.assertTrue(g.cv.wait_for(lambda:not g.live_workers,2))
            run=g.run.name
            self.assertEqual(g.task_record(first)["state"],"completed")
            g.begin_shutdown();g.watch.close()
            later=Gateway(tmp,TOKEN,step_delay=.01)
            try:
                second=later.submit({"request_id":"second","kind":"generate","name":"second.txt","steps":1})["task_id"]
                self.assertEqual(first,second)
                with later.cv:self.assertTrue(later.cv.wait_for(lambda:not later.live_workers,2))
                rows=later.task_history()["tasks"]
                self.assertEqual(len(rows),2)
                old=next(r for r in rows if r["run_id"]==run)
                current=next(r for r in rows if r["current_run"])
                self.assertEqual((old["state"],current["state"]),("completed","completed"))
                self.assertEqual((old["title"],current["title"]),("Generate first.txt","Generate second.txt"))
                self.assertEqual(len(later.tasks),1)
                self.assertEqual(len(later.personal.reminders.notices()),2)
            finally:
                later.begin_shutdown();later.watch.close()

    def test_journal_failure_blocks_worker_before_dispatch(self):
        with tempfile.TemporaryDirectory() as tmp:
            g=Gateway(tmp,TOKEN,step_delay=.01)
            try:
                with patch.object(g.task_recovery,"begin",side_effect=sqlite3.OperationalError("fixture busy")),patch.object(g,"_worker",side_effect=AssertionError("worker must not run")) as worker:
                    tid=g.submit({"request_id":"disk-busy","kind":"generate","name":"fixture.txt","steps":1})["task_id"]
                worker.assert_not_called()
                self.assertEqual(g.task_record(tid)["state"],"failed")
                self.assertIn("recovery storage unavailable",g.task_record(tid)["subtitle"])
                self.assertFalse(g.live_workers)
                self.assertFalse((g.run/str(tid)/"fixture.txt").exists())
            finally:
                g.begin_shutdown();g.watch.close()

    def test_recovery_notice_outbox_retries_without_duplicate(self):
        with tempfile.TemporaryDirectory() as tmp:
            g=Gateway(tmp,TOKEN,step_delay=60)
            task={"id":77,"kind":"files","title":"Interrupted fixture"}
            g.task_recovery.begin(task)
            # Reproduce a committed admission whose process is no longer holding
            # the lease, without ever dispatching any fixture side effect.
            g.task_recovery.close()
            peer=Gateway(tmp,TOKEN)
            try:
                # Startup has already reconciled this orphan. Reset only a
                # synthetic notice to pending and force a transient delivery error.
                with peer.task_recovery.conn() as db:
                    db.execute("UPDATE task_receipts SET notice_pending=1 WHERE task_id=77")
                with patch.object(peer.personal.reminders,"record_task",return_value=False):
                    peer.task_recovery.recover(peer.personal.reminders,force=True)
                with peer.task_recovery.conn() as db:
                    self.assertEqual(db.execute("SELECT notice_pending FROM task_receipts WHERE task_id=77").fetchone()[0],1)
                peer.task_recovery.recover(peer.personal.reminders,force=True)
                with peer.task_recovery.conn() as db:
                    self.assertEqual(db.execute("SELECT notice_pending FROM task_receipts WHERE task_id=77").fetchone()[0],0)
                self.assertEqual(len(peer.personal.reminders.notices()),1)
                self.assertFalse(peer.tasks)
            finally:
                g.begin_shutdown();g.watch.close();peer.begin_shutdown();peer.watch.close()

    def test_authenticated_history_route_is_read_only(self):
        with tempfile.TemporaryDirectory() as tmp:
            import json
            srv=serve(tmp,TOKEN,port=0,step_delay=.01)
            worker=threading.Thread(target=srv.serve_forever,daemon=True);worker.start()
            def request(method,token=None,epoch=None,origin=None):
                c=http.client.HTTPConnection("127.0.0.1",srv.server_port,timeout=2)
                try:
                    headers={}
                    if token:headers["Authorization"]="Bearer "+token
                    if epoch:headers["X-RIO-Session"]=str(epoch)
                    if origin:headers["Origin"]=origin
                    c.request(method,"/v1/tasks/history",headers=headers)
                    r=c.getresponse();return r.status,json.loads(r.read())
                finally:c.close()
            try:
                epoch=srv.gateway.epoch
                self.assertEqual(request("GET")[0],401)
                self.assertNotEqual(request("GET",TOKEN,epoch+1)[0],200)
                self.assertEqual(request("GET",TOKEN,epoch,"https://fixture.invalid")[0],403)
                self.assertEqual(request("POST",TOKEN,epoch)[0],405)
                status,result=request("GET",TOKEN,epoch)
                self.assertEqual(status,200);self.assertEqual(result["tasks"],[])
            finally:
                srv.shutdown();srv.server_close();worker.join(2)

if __name__=="__main__":
    unittest.main()

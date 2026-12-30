"""Unit tests for Tiered Trust policy and deterministic local fast-path."""
import http.client
import json
import sqlite3
import tempfile
import threading
import time
import unittest
from pathlib import Path
from unittest.mock import patch

from gateway.rio_gateway import serve


TOKEN = "test-tiered-trust-token-0123456789"


class FakePiProvider:
    endpoint = "https://example.invalid/v1/chat/completions"
    model_provider = "fixture"

    def __init__(self, action="file.hash", target="notes.txt"):
        self.action = action
        self.target = target
        self.calls = 0

    def choose_scoped(self, messages, **kwargs):
        self.calls += 1
        return {"pi_action": self.action, "pi_target": self.target}


class TieredTrustAndFastPathTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.provider = FakePiProvider()
        self.srv = serve(self.tmp.name, TOKEN, port=0, step_delay=0.01, planner_provider=self.provider)
        self.thread = threading.Thread(target=self.srv.serve_forever, daemon=True)
        self.thread.start()

    def tearDown(self):
        self.srv.shutdown()
        self.srv.server_close()
        self.thread.join(2)
        self.tmp.cleanup()

    def req(self, path, body=None):
        conn = http.client.HTTPConnection("127.0.0.1", self.srv.server_port, timeout=5)
        headers = {
            "Authorization": "Bearer " + TOKEN,
            "X-RIO-Session": str(self.srv.gateway.epoch),
            "Content-Type": "application/json",
        }
        try:
            conn.request(
                "GET" if body is None else "POST",
                path,
                None if body is None else json.dumps(body).encode("utf-8"),
                headers,
            )
            resp = conn.getresponse()
            return resp.status, json.loads(resp.read())
        finally:
            conn.close()

    def test_fast_path_replays_committed_reminder_during_ledger_lock(self):
        planner=self.srv.gateway.planner
        ledger=planner.requests
        read=ledger._row
        calls=0

        def one_busy_read(rid):
            nonlocal calls
            calls+=1
            if calls==3:
                error=sqlite3.OperationalError("database is locked fixture")
                error.sqlite_errorcode=sqlite3.SQLITE_BUSY
                raise error
            return read(rid)

        body={"request_id":"fp-ledger-busy","session_epoch":self.srv.gateway.epoch,
              "message":"10分钟后提醒我检查锁恢复"}
        with patch.object(ledger,"_row",side_effect=one_busy_read):
            status,first=self.req("/v1/plan",body)
            self.assertEqual(status,200,first)
            self.assertEqual(first["fast_path"],"quick_reminder")
            self.assertEqual(self.req("/v1/plan",body),(200,first))
        reminders=[row for row in self.srv.gateway.personal.reminders.list()
                   if row["title"]=="检查锁恢复"]
        self.assertEqual(len(reminders),1)

    def test_terminal_receipt_refresh_never_revives_cancelled_or_evicted_request(self):
        from gateway.lifecycle import RequestLedger
        from gateway.rio_gateway import APIError
        ledger=RequestLedger(Path(self.tmp.name),"refresh-fixture",1,APIError)
        ledger["first"]=("signature",None)
        with self.assertRaises(APIError):
            ledger.update_finished("first","signature",{"wrong":"unfinished"})
        ledger.finish_reserved("first","signature",{"original":True})
        with self.assertRaises(APIError):
            ledger.update_finished("first","different",{"wrong":"identity"})
        self.assertTrue(ledger.update_finished("first","signature",{"refreshed":True}))
        self.assertEqual(ledger.lookup("first","signature")[1],{"refreshed":True})
        ledger["second"]=("second-signature",None)
        self.assertFalse(ledger.update_finished("first","signature",{"wrong":"evicted"}))
        with self.assertRaises(APIError) as expired:
            ledger.lookup("first","signature")
        self.assertEqual(expired.exception.code,"replay_expired")
        ledger.finish_reserved("second","second-signature",{"original":True})
        ledger.cancel("second")
        self.assertFalse(ledger.update_finished("second","second-signature",{"wrong":"cancelled"}))
        with self.assertRaises(APIError) as cancelled:
            ledger.lookup("second","second-signature")
        self.assertEqual(cancelled.exception.code,"plan_cancelled")

    def test_auto_approval_accepts_maximum_length_request_id(self):
        planner=self.srv.gateway.planner
        planner.set_trust_policy({"actions":["hash"],"confirm":True})
        (Path(self.tmp.name)/"inbox"/"notes.txt").write_bytes(b"fixture")
        body={"request_id":"r"*80,"session_epoch":self.srv.gateway.epoch,"message":"hash notes.txt"}
        code,first=self.req("/v1/plan",body)
        self.assertEqual(code,200,first)
        self.assertTrue(first["auto_approved"])
        code,replay=self.req("/v1/plan",body)
        self.assertEqual(code,200,replay)
        self.assertEqual(replay["proposal"]["task_id"],first["proposal"]["task_id"])
        self.assertEqual(len(self.srv.gateway.tasks),1)

    def test_auto_approval_is_not_blocked_by_external_prefixed_request_id(self):
        planner=self.srv.gateway.planner
        planner.set_trust_policy({"actions":["hash"],"confirm":True})
        (Path(self.tmp.name)/"inbox"/"notes.txt").write_bytes(b"fixture")
        epoch=self.srv.gateway.epoch
        self.assertEqual(self.req("/v1/plan",{"request_id":"auto-fixture","session_epoch":epoch,"message":"现在几点？"})[0],200)
        code,plan=self.req("/v1/plan",{"request_id":"fixture","session_epoch":epoch,"message":"hash notes.txt"})
        self.assertEqual(code,200,plan)
        self.assertTrue(plan["auto_approved"])
        self.assertEqual(len(self.srv.gateway.tasks),1)

    def test_auto_approval_receipt_does_not_fail_after_dispatch_on_busy_ledger(self):
        planner=self.srv.gateway.planner
        planner.set_trust_policy({"actions":["hash"],"confirm":True})
        (Path(self.tmp.name)/"inbox"/"notes.txt").write_bytes(b"fixture")
        body={"request_id":"auto-receipt-busy","session_epoch":self.srv.gateway.epoch,"message":"hash notes.txt"}
        ledger=planner.requests
        original=ledger._row
        def read(rid):
            # Once the actual read-only task exists, storage cannot prevent
            # updating the already committed, owner-lock-protected plan receipt.
            if rid==body["request_id"] and any(state=="submitted" for state in planner.states.values()):
                error=sqlite3.OperationalError("synthetic busy updating terminal auto receipt")
                error.sqlite_errorcode=sqlite3.SQLITE_BUSY
                raise error
            return original(rid)
        with patch.object(ledger,"_row",side_effect=read):
            first=planner.plan(body)
        self.assertTrue(first["auto_approved"])
        replay=planner.plan(body)
        self.assertTrue(replay["auto_approved"])
        self.assertEqual(replay["proposal"]["task_id"],first["proposal"]["task_id"])
        self.assertEqual(len(self.srv.gateway.tasks),1)

    def test_trust_policy_validation_and_readonly_auto_approve(self):
        code, res = self.req("/v1/policy/trust")
        self.assertEqual(code, 200, res)
        self.assertEqual(res["auto_approve_readonly"], [])

        # Missing confirm -> 403
        code, _ = self.req("/v1/policy/trust", {"actions": ["hash"], "confirm": False})
        self.assertEqual(code, 403)

        # Non-readonly / write / exec actions -> 400
        for bad in ("generate", "windows.client_click", "android.app_tap", "terminal.run"):
            code, err = self.req("/v1/policy/trust", {"actions": [bad], "confirm": True})
            self.assertEqual(code, 400, (bad, err))
            self.assertEqual(err["error"], "action_not_readonly")

        # Allow read-only 'hash'
        code, res = self.req("/v1/policy/trust", {"actions": ["hash"], "confirm": True})
        self.assertEqual(code, 200, res)
        self.assertEqual(res["auto_approve_readonly"], ["hash"])

        (Path(self.tmp.name) / "inbox" / "notes.txt").write_bytes(b"hello rios")
        code, plan = self.req("/v1/plan", {
            "request_id": "auto-hash-1",
            "session_epoch": self.srv.gateway.epoch,
            "message": "hash notes.txt",
        })
        self.assertEqual(code, 200, plan)
        self.assertTrue(plan.get("auto_approved"), plan)
        tid = plan["proposal"]["task_id"]

        until = time.monotonic() + 3
        while time.monotonic() < until:
            if self.srv.gateway.task_record(tid)["state"] == "completed":
                break
            time.sleep(0.01)
        self.assertEqual(self.srv.gateway.task_record(tid)["state"], "completed")

        # Quiet post-hoc audit notification emitted
        notices = self.srv.gateway.watch.notifications.snapshot()["items"]
        self.assertTrue(any(n.get("title") == "Auto-approved: hash" for n in notices), notices)

        # Persists across Planner reload
        from gateway.agent_planner import Planner
        reloaded = Planner(self.srv.gateway, provider=self.provider)
        self.assertEqual(reloaded.trust_policy()["auto_approve_readonly"], ["hash"])

    def test_fast_path_commands_work_offline_without_llm(self):
        # Simulate completely offline provider
        self.srv.gateway.planner.provider.endpoint = ""

        c1, r1 = self.req("/v1/plan", {
            "request_id": "fp-time",
            "session_epoch": self.srv.gateway.epoch,
            "message": "现在几点？",
        })
        self.assertEqual(c1, 200, r1)
        self.assertEqual(r1["fast_path"], "current_time")
        self.assertIn("Current time:", r1["text"])

        # Push a notification with a private body; fast-path must only expose title
        self.srv.gateway.watch.notifications.push({
            "id": "n1",
            "app": "Mail",
            "title": "Build Green",
            "body": "SECRET_BODY_DO_NOT_LEAK",
        })
        c2, r2 = self.req("/v1/plan", {
            "request_id": "fp-notice",
            "session_epoch": self.srv.gateway.epoch,
            "message": "未读通知",
        })
        self.assertEqual(c2, 200, r2)
        self.assertEqual(r2["fast_path"], "unread_notifications")
        self.assertIn("Build Green", r2["text"])
        self.assertNotIn("SECRET_BODY_DO_NOT_LEAK", r2["text"])

        # Weather fast-path
        cw, rw = self.req("/v1/plan", {
            "request_id": "fp-weather",
            "session_epoch": self.srv.gateway.epoch,
            "message": "今天天气",
        })
        self.assertEqual(cw, 200, rw)
        self.assertEqual(rw["fast_path"], "weather")

        # Quick reminder fast-path -> real persistent reminder
        cr, rr = self.req("/v1/plan", {
            "request_id": "fp-remind",
            "session_epoch": self.srv.gateway.epoch,
            "message": "10分钟后提醒我开会",
        })
        self.assertEqual(cr, 200, rr)
        self.assertEqual(rr["fast_path"], "quick_reminder")
        self.assertIn("开会", rr["text"])
        self.assertTrue(any(x["title"] == "开会" for x in self.srv.gateway.personal.reminders.list()))

        # Submit two tasks and test task_status, stop_task, and stop_all_tasks
        code, sub = self.req("/v1/tasks", {
            "request_id": "bg-gen",
            "kind": "generate",
            "name": "bg.txt",
            "steps": 10,
        })
        self.assertEqual(code, 201, sub)
        tid = sub["task_id"]

        c3, r3 = self.req("/v1/plan", {
            "request_id": "fp-status",
            "session_epoch": self.srv.gateway.epoch,
            "message": "task status",
        })
        self.assertEqual(c3, 200, r3)
        self.assertEqual(r3["fast_path"], "task_status")
        self.assertIn(f"#{tid}", r3["text"])

        c4, r4 = self.req("/v1/plan", {
            "request_id": "fp-stop",
            "session_epoch": self.srv.gateway.epoch,
            "message": "停止任务",
        })
        self.assertEqual(c4, 200, r4)
        self.assertEqual(r4["fast_path"], "stop_task")
        self.assertIn(f"#{tid}", r4["text"])
        self.assertEqual(self.srv.gateway.task_record(tid)["state"], "cancelled")

        _, sub2 = self.req("/v1/tasks", {"request_id": "bg-gen2", "kind": "generate", "name": "bg2.txt", "steps": 10})
        _, sub3 = self.req("/v1/tasks", {"request_id": "bg-gen3", "kind": "generate", "name": "bg3.txt", "steps": 10})
        ca, ra = self.req("/v1/plan", {
            "request_id": "fp-stop-all",
            "session_epoch": self.srv.gateway.epoch,
            "message": "停止所有任务",
        })
        self.assertEqual(ca, 200, ra)
        self.assertEqual(ra["fast_path"], "stop_all_tasks")
        self.assertEqual(self.srv.gateway.task_record(sub2["task_id"])["state"], "cancelled")
        self.assertEqual(self.srv.gateway.task_record(sub3["task_id"])["state"], "cancelled")
        self.assertEqual(self.provider.calls, 0)

    def test_wrist_brief_and_replay(self):
        def plan(rid, message):
            code, reply = self.req("/v1/plan", {"request_id": rid, "message": message,
                                                 "session_epoch": self.srv.gateway.epoch})
            self.assertEqual(code, 200, reply)
            return reply
        plan("wrist-1", "10分钟后提醒我开会")
        plan("wrist-1", "10分钟后提醒我开会")
        self.assertEqual(len(self.srv.gateway.personal.reminders.list()), 1)
        for rid, msg in (("wrist-2","今日简报"), ("wrist-3","Catch me up")):
            reply = plan(rid, msg)
            self.assertEqual(reply["fast_path"], "brief")
            self.assertIn("开会", reply["text"])
            self.assertIn("0 unread", reply["text"])
        self.assertEqual(self.provider.calls, 0)

    def test_stop_selection_and_receipts(self):
        from gateway.fast_path import execute_fast_path, match_fast_path
        from unittest.mock import Mock
        from types import SimpleNamespace
        g = SimpleNamespace(cv=threading.Condition(), epoch=1,
                            tasks={i:dict(id=i, state="running", title=str(i)) for i in (1,2)},
                            action=Mock(return_value={"state":"running"}))
        def fast(msg):
            return execute_fast_path(g, match_fast_path(msg))["text"]
        self.assertIn("#2", fast("停止当前任务"))
        fast("停止任务 9")
        g.action.assert_not_called()
        self.assertIn("requested", fast("停止任务 1"))
        self.assertEqual(g.action.call_args.args[0]["task_id"], 1)
        g.action.side_effect = [{"state":"running"},{"state":"cancelled"}]
        self.assertEqual(fast("stop all tasks"), "Stopped: 1 · Pending: 1")
        g.watch = Mock()
        g.watch.handle.return_value = dict(status="available", location="Shanghai",
                                            current=dict(temperature_c=0,description="Clear"))
        self.assertEqual(fast("天气"), "Weather: Shanghai · 0°C · Clear")

    def test_gateway_document_summary_route(self):
        from services.document_preview.gateway_routes import install as install_documents
        install_documents(self.srv)
        (Path(self.tmp.name) / "inbox" / "report.txt").write_bytes(b"Quarterly summary\nDetail line")
        code, sub = self.req("/v1/tasks", {
            "request_id": "doc-sum-1",
            "kind": "hash",
            "name": "report.txt",
            "steps": 1,
        })
        self.assertEqual(code, 201, sub)
        tid = sub["task_id"]
        until = time.monotonic() + 3
        while time.monotonic() < until:
            if self.srv.gateway.task_record(tid)["state"] == "completed":
                break
            time.sleep(0.01)
        self.assertEqual(self.srv.gateway.task_record(tid)["state"], "completed")
        sc, summary = self.req(f"/v1/documents/task/{tid}/{tid}/summary")
        self.assertEqual(sc, 200, summary)
        self.assertEqual(summary["name"], "report.txt.sha256")
        self.assertIn("snippet", summary)

    def test_async_plan_instant_ack_and_pi_step2_auto_approval(self):
        # 1. Slow provider returns immediately with 202 accepted, then completes in background
        class SlowProvider:
            endpoint = "https://example.invalid/v1/chat/completions"
            def choose(self, messages):
                time.sleep(0.25)
                return {"text": "Async summary ready"}
        self.srv.gateway.planner.provider = SlowProvider()
        t0 = time.monotonic()
        code, ack = self.req("/v1/plan/async", {
            "request_id": "async-1",
            "session_epoch": self.srv.gateway.epoch,
            "message": "summarize my day",
        })
        elapsed = time.monotonic() - t0
        self.assertEqual(code, 202, ack)
        self.assertEqual(ack["status"], "accepted")
        self.assertLess(elapsed, 0.2)

        until = time.monotonic() + 3
        st = None
        while time.monotonic() < until:
            c, st = self.req("/v1/plan/async/async-1")
            self.assertEqual(c, 200, st)
            if st["status"] != "accepted":
                break
            time.sleep(0.02)
        self.assertEqual(st["status"], "completed")
        self.assertEqual(st["result"]["text"], "Async summary ready")
        notices = self.srv.gateway.watch.notifications.snapshot()["items"]
        self.assertTrue(any(n.get("id") == "plan-async-1" for n in notices), notices)

        # 2. Fast-path inside /v1/plan/async works offline and returns 200 completed immediately
        self.srv.gateway.planner.provider.endpoint = ""
        c_fp, r_fp = self.req("/v1/plan/async", {
            "request_id": "async-fp",
            "session_epoch": self.srv.gateway.epoch,
            "message": "现在几点",
        })
        self.assertEqual(c_fp, 200, r_fp)
        self.assertEqual(r_fp["status"], "completed")
        self.assertEqual(r_fp["result"]["fast_path"], "current_time")

        # 3. Pi step-2 read-only auto-approval via _pi_next
        self.srv.gateway.planner.set_trust_policy({"actions": ["hash"], "confirm": True})
        (Path(self.tmp.name) / "inbox" / "second.txt").write_bytes(b"step2")
        planner = self.srv.gateway.planner
        with planner.lock:
            planner.pi_runs["pi-s2"] = {
                "message": "hash second.txt",
                "conversation_id": "step2-fixture",
                "state": "running",
                "proposal_ids": [],
                "task_ids": [],
                "outcomes": [],
                "text": "",
            }
        planner._pi_next("pi-s2", {
            "action": "file.hash",
            "target": "second.txt",
            "expires": int((time.time() + 60) * 1000),
        })
        until = time.monotonic() + 3
        tid2 = None
        while time.monotonic() < until:
            with planner.lock:
                pids = list(planner.pi_runs["pi-s2"]["proposal_ids"])
                tid2 = planner.tasks.get(pids[0]) if pids else None
            if tid2 and self.srv.gateway.task_record(tid2)["state"] == "completed":
                break
            time.sleep(0.01)
        self.assertIsNotNone(tid2)
        self.assertEqual(self.srv.gateway.task_record(tid2)["state"], "completed")


if __name__ == "__main__":
    unittest.main(verbosity=2)

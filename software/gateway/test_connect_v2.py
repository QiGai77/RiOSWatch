"""Actual localhost HTTP, independent approvals, real authorized task artifacts.
No real PC desktop/phone, secrets or user files. ADB is a named executable fixture.
"""
import hashlib, http.client, io, json, os, pathlib, secrets, shutil, ssl, subprocess, sys, tempfile, threading, time, unittest
from unittest.mock import patch
from PIL import Image
from gateway.connect_v2 import serve_connect, install
from gateway.rio_gateway import serve, APIError
from companion.connect.bridge import Bridge,server
from companion.connect.gateway_client import ConnectClient, ConnectRef, CompanionClientError, endpoint

class TransportFailures(unittest.TestCase):
    def test_http_errors_close_responses(self):
        from urllib.error import HTTPError
        from companion.client import CompanionClient
        from unittest.mock import Mock
        for transport,args in [
            (CompanionClient._transport,(12345,)),
            (ConnectClient._transport,("http://127.0.0.1:12345",))]:
            response=io.BytesIO(b"untrusted peer response")
            error=HTTPError("http://127.0.0.1:12345",503,"offline",{},response)
            opener=Mock();opener.open.side_effect=error
            call=(opener,*args,None,"/v1/status") if transport is CompanionClient._transport else (*args,opener,None,"/v1/status")
            with self.subTest(transport=transport.__qualname__):
                with self.assertRaises(CompanionClientError):transport(*call)
                self.assertTrue(response.closed)

    def test_real_truncated_http_framing(self):
        from http.server import BaseHTTPRequestHandler,ThreadingHTTPServer
        from urllib.request import build_opener,ProxyHandler
        from companion.client import CompanionClient
        class Peer(BaseHTTPRequestHandler):
            def log_message(self,*args):pass
            def do_GET(self):
                self.send_response(200);self.send_header("Content-Type","application/json")
                if self.path=="/chunk":
                    self.send_header("Transfer-Encoding","chunked");self.end_headers()
                    self.wfile.write(b"20\r\n{\"ok\":true}")
                else:
                    self.send_header("Content-Length","100");self.end_headers()
                    self.wfile.write(b'{"ok":true}')
                self.close_connection=True
        server=ThreadingHTTPServer(("127.0.0.1",0),Peer)
        th=threading.Thread(target=server.serve_forever,daemon=True);th.start()
        opener=build_opener(ProxyHandler({}))
        try:
            for path in ("/chunk","/length"):
                for call in [
                    lambda: CompanionClient._transport(opener,server.server_port,None,path),
                    lambda: ConnectClient._transport("http://127.0.0.1:"+str(server.server_port),opener,None,path)]:
                    with self.subTest(path=path),self.assertRaises(CompanionClientError):call()
        finally:server.shutdown();server.server_close();th.join(3)

class ConnectTests(unittest.TestCase):
    def setUp(self):
        # Resolve the installed interpreter, not the Windows Store python3 alias.
        # Keep argv short enough for the watch approval scope; the bridge pins its real path.
        self.python_command="python3"
        if os.name=="nt":
            exe=pathlib.Path(sys.executable).resolve()
            self.python_command=exe.name
            env=patch.dict(os.environ,{"PATH":str(exe.parent)+os.pathsep+os.environ.get("PATH","")})
            env.start();self.addCleanup(env.stop)
        self.tmp=tempfile.TemporaryDirectory();self.root=pathlib.Path(self.tmp.name)
        self.project=self.root/"project";self.project.mkdir();self.bridge=Bridge(self.project)
        self.peer=server(self.bridge,port=0);self.bt=threading.Thread(target=self.peer.serve_forever,daemon=True);self.bt.start()
        self.url="http://127.0.0.1:"+str(self.peer.server_port)
        self.client=ConnectClient.pair(self.url,self.bridge.pair_code(),"Watch fixture")
        self.token=secrets.token_urlsafe(32)
        self.g=serve_connect(self.root/"gateway",self.token,self.client,port=0,step_delay=.001)
        self.gt=threading.Thread(target=self.g.serve_forever,daemon=True);self.gt.start()
        self.epoch=self.req("/v1/snapshot")[1]["session_epoch"]
        self.serial=0
    def tearDown(self):
        self.g.shutdown();self.g.server_close();self.bridge.close();self.peer.shutdown();self.peer.server_close()
        self.gt.join();self.bt.join();self.tmp.cleanup()
    def req(self,path,data=None,headers=None,raw=False):
        hdr={"Authorization":"Bearer "+self.token}
        if hasattr(self,"epoch"):hdr["X-RIO-Session"]=str(self.epoch)
        if data is not None:hdr["Content-Type"]="application/json"
        hdr.update(headers or {})
        with_conn=http.client.HTTPConnection("127.0.0.1",self.g.server_port,timeout=8)
        try:
            with_conn.request("GET" if data is None else "POST",path,None if data is None else json.dumps(data,ensure_ascii=False).encode(),hdr)
            r=with_conn.getresponse();b=r.read();return r.status,b if raw else json.loads(b)
        finally:with_conn.close()
    def raw_headers(self,path,payload,headers):
        conn=http.client.HTTPConnection("127.0.0.1",self.g.server_port,timeout=5)
        try:
            conn.putrequest("POST",path)
            for name,value in headers:conn.putheader(name,value)
            conn.endheaders(payload)
            response=conn.getresponse();return response.status,json.loads(response.read())
        finally:conn.close()
    def plan(self,kind,params,via_voice=False):
        self.serial+=1
        a={"request_id":f"plan-{self.serial}","session_epoch":self.epoch}
        if via_voice:
            path="/v1/plan";a["message"]="connect "+json.dumps({"kind":kind,"params":params},ensure_ascii=False)
        else:
            path="/v1/connect/proposals";a.update(kind=kind,params=params)
        status,obj=self.req(path,a);self.assertEqual(status,200,obj);self.assertTrue(obj["ok"])
        p=obj["proposal"];self.assertEqual(p["state"],"pending");self.assertEqual(len(p["digest"]),64);return p
    def approve(self,p,decision="approve"):
        body={"request_id":f"approve-{p['id']}","session_epoch":self.epoch,"digest":p["digest"],"decision":decision}
        status,res=self.req(f"/v1/proposals/{p['id']}/decision",body)
        self.assertEqual(status,200,res);return res["proposal"],body
    def local(self,approved,yes=True):
        ref=approved["companion_ref"]
        self.bridge.decide(ref["id"],ref["digest"],yes)
    def task(self,task_id):
        status,s=self.req("/v1/snapshot")
        self.assertEqual(status,200)
        return next(t for t in s["tasks"] if t["id"]==task_id)
    def wait_task(self,task_id,state=None,seconds=10):
        end=time.monotonic()+seconds
        while time.monotonic()<end:
            t=self.task(task_id)
            if t["state"] in ("completed","failed","cancelled"):
                if state:self.assertEqual(t["state"],state,t)
                return t
            time.sleep(.08)
        self.fail("task timeout")
    def raw(self,task_id,preview=False):
        status,s=self.req("/v1/snapshot");self.assertEqual(status,200)
        a=next(a for a in s["attachments"] if a["task_id"]==task_id)
        code,raw=self.req(f"/v1/tasks/{task_id}/attachments/{a['id']}"+("/preview" if preview else ""),raw=True)
        self.assertEqual(code,200)
        if not preview:self.assertEqual(hashlib.sha256(raw).hexdigest(),a["sha256"])
        return a,raw
    def test_truncated_real_http_poll_fails_task_without_execution(self):
        from http.server import BaseHTTPRequestHandler,ThreadingHTTPServer
        class Peer(BaseHTTPRequestHandler):
            def log_message(self,*args):pass
            def do_GET(self):
                self.send_response(200)
                self.send_header("Content-Type","application/json")
                self.send_header("Transfer-Encoding","chunked")
                self.end_headers()
                self.wfile.write(b'20\r\n{"ok":true}')
                self.close_connection=True
        bad_peer=ThreadingHTTPServer(("127.0.0.1",0),Peer)
        worker=threading.Thread(target=bad_peer.serve_forever,daemon=True);worker.start()
        try:
            proposal=self.plan("workspace.list",{"path":"."})
            # Forward only the status poll to a real truncated HTTP peer. The
            # actual proposal/approval grant remains with the paired bridge.
            original=self.client._transport
            def route(base,opener,secret,path,body=None,binary=None):
                if body is None and path.startswith("/v1/jobs/"):
                    base="http://127.0.0.1:"+str(bad_peer.server_port)
                return original(base,opener,secret,path,body,binary)
            with patch.object(self.client,"_transport",side_effect=route),patch.object(self.client,"execute",wraps=self.client.execute) as execute:
                approved,_=self.approve(proposal)
                task=self.wait_task(approved["task_id"],"failed",seconds=3)
                self.assertIn("before execution",task["subtitle"])
                tid=approved["task_id"]
                self.assertFalse(self.g.gateway.task_record(tid).get("outcome_unconfirmed",False))
                self.assertFalse(task.get("outcome_unconfirmed",False))
                self.assertEqual(self.g.gateway.planner._pi_outcome(tid),{"state":"failed","artifact_verified":False})
                self.assertEqual(self.bridge.jobs[approved["companion_ref"]["id"]].state,"pending")
                execute.assert_not_called()
                self.assertFalse(self.req("/v1/snapshot")[1]["attachments"])
        finally:bad_peer.shutdown();bad_peer.server_close();worker.join(3)

    def test_connect_execute_reply_lost_after_real_write_is_unconfirmed(self):
        from companion.connect.bridge import HTTP
        faults=[]
        class FaultHTTP(HTTP):
            def send(self,status,obj,content="application/json; charset=utf-8"):
                if status==200 and self.path.endswith("/execute"):
                    faults.append(self.path)
                    self.send_response(200);self.send_header("Content-Type","application/json")
                    self.send_header("Transfer-Encoding","chunked");self.end_headers()
                    self.wfile.write(b'20\r\n{"ok":true}');self.close_connection=True
                else:super().send(status,obj,content)
        self.peer.RequestHandlerClass=FaultHTTP
        manager=self.g.gateway.personal.automations
        for state in ("failed","cancelled"):
            manager.put({"id":"unknown-"+state,"title":"Not a verified terminal state","kind":"hook","event":state,"match":"workspace.write","confirm":True})
        p=self.plan("workspace.write",{"path":"fixture.txt","text":"synthetic one-time write","expected_sha256":None})
        approved,approval_body=self.approve(p);tid=approved["task_id"];job=self.bridge.jobs[approved["companion_ref"]["id"]]
        self.local(approved)
        task=self.wait_task(tid,"failed")
        end=time.monotonic()+3
        while job.state!="succeeded" and time.monotonic()<end:time.sleep(.01)
        self.assertEqual(job.state,"succeeded")
        self.assertEqual((self.project/"fixture.txt").read_text(),"synthetic one-time write")
        self.assertEqual(len(faults),1)
        self.assertIn("unconfirmed",task["subtitle"])
        self.assertFalse(self.req("/v1/snapshot")[1]["attachments"])
        outcomes={"hooks":[r["rule_id"] for r in manager.list()["recent"]],
                  "notices":[n["title"] for n in self.g.gateway.personal.reminders.notices() if n["source"]=="personal_task"]}
        self.assertEqual(self.g.gateway.planner._pi_outcome(tid),{"state":"unconfirmed","artifact_verified":False},outcomes)
        self.assertTrue(self.g.gateway.task_record(tid)["outcome_unconfirmed"])
        self.assertIs(task["outcome_unconfirmed"],True)
        self.assertFalse(task["can_resume"]);self.assertFalse(task["can_stop"])
        self.assertFalse(outcomes["hooks"])
        self.assertTrue(any(n.startswith("Unconfirmed:") for n in outcomes["notices"]))
        self.assertEqual(self.req("/v1/actions",{"request_id":"late-stop","session_epoch":self.epoch,"task_id":tid,"action":"cancel"})[0],409)
        status,replay=self.req(f"/v1/proposals/{p['id']}/decision",approval_body)
        self.assertEqual(status,200,replay)
        self.assertEqual(replay["proposal"]["task_id"],tid)
        self.assertFalse(self.g.gateway._publish_companion_task(tid,"completed","Stale result",100))
        self.assertEqual(len(faults),1)

    def test_connect_post_dispatch_status_loss_is_unconfirmed(self):
        from companion.connect.bridge import HTTP
        faults=[];executes=[]
        class FaultHTTP(HTTP):
            def send(self,status,obj,content="application/json; charset=utf-8"):
                if status==200 and self.path.endswith("/execute"):executes.append(self.path)
                if status==200 and self.path.endswith("/status") and isinstance(obj,dict) and obj.get("job",{}).get("state") in ("running","succeeded"):
                    faults.append(self.path)
                    self.send_response(200);self.send_header("Content-Type","application/json")
                    self.send_header("Transfer-Encoding","chunked");self.end_headers()
                    self.wfile.write(b'20\r\n{"ok":true}');self.close_connection=True
                else:super().send(status,obj,content)
        self.peer.RequestHandlerClass=FaultHTTP
        p=self.plan("terminal.run",{"argv":[self.python_command,"-c","import time;time.sleep(.6)"],"cwd":".","timeout":5})
        approved,_=self.approve(p);tid=approved["task_id"];job=self.bridge.jobs[approved["companion_ref"]["id"]]
        self.local(approved)
        task=self.wait_task(tid,"failed")
        end=time.monotonic()+3
        while job.state!="succeeded" and time.monotonic()<end:time.sleep(.01)
        self.assertEqual(job.state,"succeeded")
        self.assertEqual((len(executes),len(faults)),(1,1))
        self.assertIn("unconfirmed",task["subtitle"])
        self.assertIs(task["outcome_unconfirmed"],True)
        self.assertFalse(task["can_resume"]);self.assertFalse(task["can_stop"])
        self.assertEqual(self.g.gateway.planner._pi_outcome(tid),{"state":"unconfirmed","artifact_verified":False})
        self.assertFalse(self.req("/v1/snapshot")[1]["attachments"])

    def test_verified_success_without_complete_artifact_is_unconfirmed(self):
        from companion.connect.bridge import HTTP
        faults=[]
        class FaultHTTP(HTTP):
            def send(self,status,obj,content="application/json; charset=utf-8"):
                if status==200 and self.path.endswith("/file"):
                    faults.append(self.path)
                    self.send_response(200);self.send_header("Content-Type","application/octet-stream")
                    self.send_header("Content-Length",str(len(obj)));self.end_headers()
                    self.wfile.write(obj[:3]);self.close_connection=True
                else:super().send(status,obj,content)
        self.peer.RequestHandlerClass=FaultHTTP
        data=b"owner selected synthetic export"
        (self.project/"fixture.txt").write_bytes(data)
        p=self.plan("workspace.export",{"path":"fixture.txt"})
        approved,_=self.approve(p);tid=approved["task_id"];job=self.bridge.jobs[approved["companion_ref"]["id"]]
        self.local(approved)
        task=self.wait_task(tid,"failed")
        self.assertEqual(job.state,"succeeded")
        self.assertEqual(job.file,data)
        self.assertEqual(len(faults),1)
        self.assertIs(task["outcome_unconfirmed"],True)
        self.assertEqual(self.g.gateway.planner._pi_outcome(tid),{"state":"unconfirmed","artifact_verified":False})
        self.assertFalse(self.req("/v1/snapshot")[1]["attachments"])
        self.assertFalse(list((self.g.gateway.run/str(tid)).iterdir()))

    def test_connect_partial_export_never_publishes_completed(self):
        from gateway.test_lifecycle import partial_artifact_open
        manager=self.g.gateway.personal.automations
        for state in ("completed","failed","cancelled"):
            manager.put({"id":"disk-"+state,"title":"Only known terminal results","kind":"hook","event":state,"match":"workspace.export","confirm":True})
        data=b"owner selected synthetic export"
        (self.project/"fixture.txt").write_bytes(data)
        for mode in ("short","raise","corrupt"):
            with self.subTest(mode=mode):
                p=self.plan("workspace.export",{"path":"fixture.txt"})
                approved,_=self.approve(p);tid=approved["task_id"];job=self.bridge.jobs[approved["companion_ref"]["id"]]
                taskdir=self.g.gateway.run/str(tid);seen=[]
                with patch.object(pathlib.Path,"open",partial_artifact_open(pathlib.Path.open,taskdir,mode,seen)),patch.object(self.client,"execute",wraps=self.client.execute) as execute:
                    self.local(approved)
                    task=self.wait_task(tid)
                self.assertEqual((job.state,job.file,execute.call_count,len(seen)),("succeeded",data,1,1))
                status,_=self.req(f"/v1/tasks/{tid}/attachments/{tid}",raw=True)
                self.assertEqual((task["state"],task.get("outcome_unconfirmed",False),status,
                                  [p.name for p in taskdir.iterdir()],self.g.gateway.planner._pi_outcome(tid)),
                                 ("failed",True,404,[],{"state":"unconfirmed","artifact_verified":False}))
                self.assertFalse(self.req("/v1/snapshot")[1]["attachments"])
                self.assertFalse(manager.list()["recent"])
                self.assertTrue(any(n["title"].startswith("Unconfirmed:") for n in self.g.gateway.personal.reminders.notices()))

    def test_connect_failed_terminal_partial_output_preserves_failure(self):
        from gateway.test_lifecycle import partial_artifact_open
        p=self.plan("terminal.run",{"argv":[self.python_command,"-c","print('fixture');raise SystemExit(7)"],"cwd":".","timeout":5})
        approved,_=self.approve(p);tid=approved["task_id"];job=self.bridge.jobs[approved["companion_ref"]["id"]]
        taskdir=self.g.gateway.run/str(tid);seen=[]
        with patch.object(pathlib.Path,"open",partial_artifact_open(pathlib.Path.open,taskdir,"short",seen)):
            self.local(approved);task=self.wait_task(tid)
        self.assertEqual((job.state,len(seen)),("failed",1))
        self.assertEqual((task["state"],task.get("outcome_unconfirmed",False),
                          self.req(f"/v1/tasks/{tid}/attachments/{tid}",raw=True)[0],
                          [p.name for p in taskdir.iterdir()]),("failed",False,404,[]))
        self.assertIn("output unavailable",task["subtitle"])

    def test_connect_export_collision_preserves_existing_file(self):
        data=b"owner selected synthetic export"
        (self.project/"fixture.txt").write_bytes(data)
        p=self.plan("workspace.export",{"path":"fixture.txt"})
        approved,_=self.approve(p);tid=approved["task_id"]
        taskdir=self.g.gateway.run/str(tid);target=taskdir/"fixture.txt"
        target.write_bytes(b"existing owner file")
        self.local(approved);task=self.wait_task(tid)
        self.assertEqual((task["state"],task.get("outcome_unconfirmed",False)),("failed",True))
        self.assertEqual(target.read_bytes(),b"existing owner file")
        self.assertEqual(list(taskdir.iterdir()),[target])
        self.assertFalse(self.req("/v1/snapshot")[1]["attachments"])

    def test_lost_stop_response_does_not_claim_remote_cancel(self):
        from companion.connect.bridge import HTTP
        faults=[]
        class FaultHTTP(HTTP):
            def send(self,status,obj,content="application/json; charset=utf-8"):
                if status==200 and self.path.endswith("/stop"):
                    faults.append(self.path)
                    self.send_response(200);self.send_header("Content-Type","application/json")
                    self.send_header("Transfer-Encoding","chunked");self.end_headers()
                    self.wfile.write(b'20\r\n{"ok":true}');self.close_connection=True
                else:super().send(status,obj,content)
        self.peer.RequestHandlerClass=FaultHTTP
        manager=self.g.gateway.personal.automations
        for state in ("failed","cancelled"):
            manager.put({"id":"stop-"+state,"title":"Not a verified terminal state","kind":"hook","event":state,"match":"terminal.run","confirm":True})
        p=self.plan("terminal.run",{"argv":[self.python_command,"-c","import time;time.sleep(5)"],"cwd":".","timeout":8})
        approved,_=self.approve(p);tid=approved["task_id"];job=self.bridge.jobs[approved["companion_ref"]["id"]]
        self.local(approved)
        end=time.monotonic()+3
        while job.state!="running" and time.monotonic()<end:time.sleep(.01)
        self.assertEqual(job.state,"running")
        self.assertEqual(self.req("/v1/actions",{"request_id":"stop-lost","session_epoch":self.epoch,"task_id":tid,"action":"cancel"})[0],200)
        task=self.wait_task(tid,"failed")
        end=time.monotonic()+3
        while job.state!="cancelled" and time.monotonic()<end:time.sleep(.01)
        self.assertEqual(job.state,"cancelled")
        self.assertEqual(len(faults),1)
        self.assertIs(task["outcome_unconfirmed"],True)
        self.assertFalse(task["can_resume"]);self.assertFalse(task["can_stop"])
        self.assertEqual(self.g.gateway.planner._pi_outcome(tid),{"state":"unconfirmed","artifact_verified":False})
        self.assertFalse(manager.list()["recent"])
        self.assertFalse(self.req("/v1/snapshot")[1]["attachments"])

    def fault_terminal_output(self,terminal):
        from companion.connect.bridge import HTTP
        faults=[]
        class FaultHTTP(HTTP):
            def send(self,status,obj,content="application/json; charset=utf-8"):
                if status==200 and re.fullmatch(r"/v1/jobs/[a-f0-9]{12}",self.path) and isinstance(obj,dict) and obj.get("job",{}).get("state")==terminal:
                    faults.append(self.path)
                    self.send_response(200);self.send_header("Content-Type","application/json")
                    self.send_header("Transfer-Encoding","chunked");self.end_headers()
                    self.wfile.write(b'20\r\n{"ok":true}');self.close_connection=True
                else:super().send(status,obj,content)
        import re
        self.peer.RequestHandlerClass=FaultHTTP
        return faults

    def test_verified_failed_terminal_missing_output_is_known_failure(self):
        faults=self.fault_terminal_output("failed")
        manager=self.g.gateway.personal.automations
        for state in ("failed","cancelled"):
            manager.put({"id":"confirmed-"+state,"title":"Verified terminal","kind":"hook","event":state,"match":"terminal.run","confirm":True})
        p=self.plan("terminal.run",{"argv":[self.python_command,"-c","import time;time.sleep(.4);exit(7)"],"cwd":".","timeout":5})
        approved,_=self.approve(p);tid=approved["task_id"];job=self.bridge.jobs[approved["companion_ref"]["id"]]
        self.local(approved)
        t=self.wait_task(tid,"failed")
        self.assertEqual(job.state,"failed")
        self.assertEqual(len(faults),1)
        self.assertIn("output unavailable",t["subtitle"])
        self.assertFalse(self.g.gateway.task_record(tid).get("outcome_unconfirmed",False))
        self.assertFalse(t.get("outcome_unconfirmed",False))
        self.assertEqual(self.g.gateway.planner._pi_outcome(tid),{"state":"failed","artifact_verified":False})
        self.assertFalse(self.req("/v1/snapshot")[1]["attachments"])
        self.assertEqual([r["rule_id"] for r in manager.list()["recent"]],["confirmed-failed"])

    def test_verified_cancelled_terminal_missing_output_is_known_cancel(self):
        faults=self.fault_terminal_output("cancelled")
        manager=self.g.gateway.personal.automations
        for state in ("failed","cancelled"):
            manager.put({"id":"confirmed-"+state,"title":"Verified terminal","kind":"hook","event":state,"match":"terminal.run","confirm":True})
        p=self.plan("terminal.run",{"argv":[self.python_command,"-c","import time; time.sleep(5)"],"cwd":".","timeout":8})
        approved,_=self.approve(p);tid=approved["task_id"];job=self.bridge.jobs[approved["companion_ref"]["id"]]
        self.local(approved)
        end=time.monotonic()+3
        while job.state!="running" and time.monotonic()<end:time.sleep(.01)
        self.assertEqual(job.state,"running")
        self.assertEqual(self.req("/v1/actions",{"request_id":"cancel-fixture","session_epoch":self.epoch,"task_id":tid,"action":"cancel"})[0],200)
        end=time.monotonic()+4
        while self.g.gateway.task_record(tid)["state"] in ("queued","running","paused") and time.monotonic()<end:time.sleep(.02)
        t=self.g.gateway.task_record(tid)
        self.assertEqual((job.state,t["state"]),("cancelled","cancelled"))
        self.assertEqual(len(faults),1)
        self.assertIn("output unavailable",t["subtitle"])
        self.assertFalse(t.get("outcome_unconfirmed",False))
        self.assertFalse(self.task(tid).get("outcome_unconfirmed",False))
        self.assertEqual(self.g.gateway.planner._pi_outcome(tid),{"state":"cancelled","artifact_verified":False})
        self.assertFalse(self.req("/v1/snapshot")[1]["attachments"])
        self.assertEqual([r["rule_id"] for r in manager.list()["recent"]],["confirmed-cancelled"])

    def test_offline_plan_replay_keeps_authoritative_terminal_state(self):
        path="/v1/connect/proposals"
        body={"request_id":"weak-link","session_epoch":self.epoch,"kind":"workspace.list","params":{"path":"."}}
        status,first=self.req(path,body)
        self.assertEqual(status,200,first)
        self.approve(first["proposal"],"reject")
        with patch.object(self.client,"status_info",side_effect=CompanionClientError("offline")) as probe:
            status,replay=self.req(path,body)
            self.assertEqual(status,200,replay)
            self.assertEqual(replay["proposal"]["state"],"rejected")
            self.assertEqual(self.req(path,dict(body,kind="android.status",params={}))[0],409)
            self.assertEqual(probe.call_count,0)
            self.assertEqual(self.req(path,dict(body,request_id="fresh-offline"))[0],503)
            self.assertEqual(probe.call_count,1)

    def test_connect_cancel_while_status_probe_in_flight(self):
        path="/v1/connect/proposals"
        body={"request_id":"weak-cancel","session_epoch":self.epoch,"kind":"workspace.list","params":{"path":"."}}
        entered,release=threading.Event(),threading.Event()
        original=self.client.status_info
        results=[]
        def slow_probe():
            entered.set()
            if not release.wait(5):raise CompanionClientError("timeout")
            return original()
        with patch.object(self.client,"status_info",side_effect=slow_probe):
            worker=threading.Thread(target=lambda:results.append(self.req(path,body)))
            worker.start()
            try:
                self.assertTrue(entered.wait(3))
                # Only one probe may operate for the same watch request.
                status,duplicate=self.req(path,body)
                self.assertEqual(status,409,duplicate)
                status,cancel=self.req("/v1/plan/cancel",{"request_id":body["request_id"],"session_epoch":self.epoch})
                self.assertEqual(status,200,cancel)
                self.assertEqual(cancel["status"],"cancelled")
            finally:
                release.set();worker.join(7)
        self.assertEqual(results[0][0],409,results)
        self.assertEqual(results[0][1]["error"],"plan_cancelled")
        self.assertFalse(self.g.gateway.planner.proposals)
        self.assertFalse(self.bridge.jobs)

    def test_connect_json_routes_reject_ambiguous_http_framing(self):
        payload=b"{}";length=str(len(payload))
        fixed=[("Authorization","Bearer "+self.token),("X-RIO-Session",str(self.epoch))]
        cases=[
            ([('Content-Type','application/json'),('Content-Type','application/json'),('Content-Length',length)],415),
            ([('Content-Type','application/json'),('Content-Type','text/plain'),('Content-Length',length)],415),
            ([('Content-Type','application/json'),('Content-Length',length),('Content-Length',length)],400),
            ([('Content-Type','application/json'),('Content-Length',length),('Content-Length',str(len(payload)+1))],400),
            ([('Content-Length',length)],415),
            ([('Content-Type','application/json')],400),
            ([('Content-Type','application/json'),('Content-Length','1x')],400),
        ]
        for index,(framing,want) in enumerate(cases):
            with self.subTest(case=index):
                status,_=self.raw_headers("/v1/connect/proposals",payload,fixed+framing)
                self.assertEqual(status,want)

    def test_disconnect_fences_inflight_proposal_before_network_revocation(self):
        body={"request_id":"weak-revoke","session_epoch":self.epoch,"kind":"workspace.list","params":{"path":"."}}
        entered,release=threading.Event(),threading.Event()
        original=self.client.status_info
        results=[]
        def slow_probe():
            status=original()
            entered.set()
            if not release.wait(5):raise CompanionClientError("timeout")
            return status
        with patch.object(self.client,"status_info",side_effect=slow_probe):
            worker=threading.Thread(target=lambda:results.append(self.req("/v1/connect/proposals",body)))
            worker.start()
            try:
                self.assertTrue(entered.wait(3))
                # Network revoke need not have returned for local admission to close.
                self.g.gateway.planner.cancel_pending_connect()
                self.assertFalse(self.client._disconnected)
            finally:
                release.set();worker.join(7)
        self.assertEqual(results[0],(503,{"ok":False,"error":"connect_offline"}))
        self.assertFalse(self.g.gateway.planner.proposals)

    def test_async_exact_voice_connect_without_inference_provider(self):
        self.g.gateway.planner.provider=type("OfflineProvider",(),{"endpoint":""})()
        body={"request_id":"watch-voice-offline","session_epoch":self.epoch,"message":"list workspace"}
        status,result=self.req("/v1/plan/async",body)
        self.assertIn(status,(200,202),result)
        end=time.monotonic()+4
        while result["status"]=="accepted" and time.monotonic()<end:
            status,result=self.req("/v1/plan/async/watch-voice-offline")
            time.sleep(.02)
        self.assertEqual(result["status"],"completed",result)
        self.assertEqual(result["result"]["proposal"]["state"],"pending")
        self.assertEqual(self.req("/v1/plan/async",dict(body,request_id="ordinary",message="Discuss the weather"))[0],503)

    def test_async_connect_disconnect_retires_approval_notice(self):
        self.g.gateway.planner.provider=type("OfflineProvider",(),{"endpoint":""})()
        body={"request_id":"disconnect-notice","session_epoch":self.epoch,"message":"list workspace"}
        status,result=self.req("/v1/plan/async",body)
        self.assertIn(status,(200,202),result)
        end=time.monotonic()+4
        while result["status"]=="accepted" and time.monotonic()<end:
            time.sleep(.02);status,result=self.req("/v1/plan/async/disconnect-notice")
        self.assertEqual(result["status"],"completed",result)
        self.assertEqual(self.g.gateway.watch.notifications.snapshot()["unread"],1)
        self.assertEqual(self.req("/v1/connect/disconnect",{})[0],200)
        self.assertEqual(self.g.gateway.watch.notifications.snapshot()["unread"],0)
        self.assertEqual(self.req("/v1/plan/async/disconnect-notice")[1]["status"],"cancelled")

    def test_connect_rejects_reserved_personal_plan_identity(self):
        special="personal-"+"a"*48
        body={"session_epoch":self.epoch,"request_id":special}
        with patch.object(self.client,"status_info") as probe:
            status,res=self.req("/v1/connect/proposals",dict(body,kind="workspace.list",params={"path":"."}))
            self.assertEqual(status,400,res)
            self.assertEqual(res["error"],"reserved_personal_scope")
            status,res=self.req("/v1/plan",dict(body,request_id="fresh",conversation_id=special,message="list workspace"))
            self.assertEqual(status,400,res)
            self.assertEqual(res["error"],"reserved_personal_scope")
            self.assertEqual(probe.call_count,0)

    def test_real_terminal_double_approval_stdout_failure_replay(self):
        p=self.plan("terminal.run",{"argv":[self.python_command,"-c","print('actual Rio')"],"cwd":".","timeout":8},via_voice=True)
        self.assertFalse(self.bridge.jobs)
        self.assertEqual(self.req(f"/v1/proposals/{p['id']}/decision",{"request_id":"bad","session_epoch":self.epoch,"digest":"0"*64,"decision":"approve"})[0],409)
        z,body=self.approve(p);tid=z["task_id"]
        self.assertEqual(z["state"],"awaiting_operator");self.assertEqual(len(self.bridge.jobs),1)
        time.sleep(.4);self.assertEqual(self.task(tid)["state"],"queued")
        self.assertFalse(next(iter(self.bridge.jobs.values())).stdout)
        self.local(z);self.wait_task(tid,"completed")
        a,raw=self.raw(tid);result=json.loads(raw)
        self.assertEqual(result["result"]["exit_code"],0);self.assertEqual(result["stdout"],"actual Rio"+os.linesep);self.assertEqual(result["stderr"],"")
        # A late worker status/error cannot reopen a verified terminal task or detach its artifact.
        self.assertFalse(self.g.gateway._publish_companion_task(tid,"running","Late status"))
        self.assertFalse(self.g.gateway._publish_companion_task(tid,"failed","Late failure"))
        self.assertEqual(self.task(tid)["state"],"completed");self.assertEqual(self.raw(tid)[0]["sha256"],a["sha256"])
        status,again=self.req(f"/v1/proposals/{p['id']}/decision",body)
        self.assertEqual(status,200);self.assertEqual(again["proposal"]["task_id"],tid);self.assertEqual(len(self.bridge.jobs),1)
        p=self.plan("terminal.run",{"argv":[self.python_command,"-c","import sys;print('err',file=sys.stderr);sys.exit(7)"],"cwd":".","timeout":5})
        z,_=self.approve(p);self.local(z);self.wait_task(z["task_id"],"failed");a,raw=self.raw(z["task_id"])
        result=json.loads(raw);self.assertEqual(result["result"]["exit_code"],7);self.assertEqual(result["stderr"],"err"+os.linesep)
        self.assertEqual(self.task(z["task_id"])["subtitle"],"Exit 7; output ready")
    def test_cancel_wins_over_stale_companion_approval_poll(self):
        entered,release=threading.Event(),threading.Event()
        original=self.client.status
        def stale_approval(ref,*args,**kwargs):
            reply=original(ref,*args,**kwargs)
            if reply["status"]=="approved":
                entered.set()
                if not release.wait(5):raise CompanionClientError("fixture timeout")
            return reply
        with patch.object(self.client,"status",side_effect=stale_approval),patch.object(self.client,"execute",wraps=self.client.execute) as execute:
            approved,_=self.approve(self.plan("workspace.list",{"path":"."}))
            tid=approved["task_id"]
            self.local(approved)
            try:
                self.assertTrue(entered.wait(3))
                status,reply=self.req("/v1/actions",{"task_id":tid,"action":"cancel","request_id":"cancel-before-execute","session_epoch":self.epoch})
                self.assertEqual(status,200,reply)
                self.assertEqual(self.task(tid)["subtitle"],"Stop requested; awaiting companion")
            finally:release.set()
            self.wait_task(tid,"cancelled")
            execute.assert_not_called()
            self.assertFalse(self.req("/v1/snapshot")[1]["attachments"])

    def test_shutdown_drains_claimed_connect_result_before_peer_revoke(self):
        entered,release=threading.Event(),threading.Event()
        original=self.client.execute
        def blocked(ref):
            # Real paired bridge receives the already claimed execute request.
            result=original(ref);entered.set();release.wait(5);return result
        closer=None
        with patch.object(self.client,"execute",side_effect=blocked) as execute:
            approved,_=self.approve(self.plan("terminal.run",{"argv":[self.python_command,"-c","print('verified shutdown fixture')"],"cwd":".","timeout":5}))
            tid=approved["task_id"];self.local(approved)
            try:
                self.assertTrue(entered.wait(3))
                self.g.shutdown()
                closer=threading.Thread(target=self.g.server_close);closer.start()
                until=time.monotonic()+.5
                while closer.is_alive() and not getattr(self.g.gateway,"closing",False) and time.monotonic()<until:time.sleep(.005)
                release.set();closer.join(5)
                self.assertFalse(closer.is_alive())
            finally:
                release.set()
                if closer:closer.join(5)
            end=time.monotonic()+3
            while tid in self.g.gateway.live_workers and time.monotonic()<end:time.sleep(.01)
            self.assertNotIn(tid,self.g.gateway.live_workers)
            self.assertEqual(self.g.gateway.task_record(tid)["state"],"completed")
            a,raw=self.g.gateway.attachment(tid,tid)
            self.assertEqual(hashlib.sha256(raw).hexdigest(),a["sha256"])
            self.assertIn("verified shutdown fixture",json.loads(raw)["stdout"])
            self.assertEqual(execute.call_count,1)

    def test_disconnect_fences_active_and_late_registered_jobs(self):
        entered,release=threading.Event(),threading.Event()
        revoking,revoked=threading.Event(),threading.Event()
        original_status=self.client.status;original_disconnect=self.client.disconnect
        results=[]
        def stale_status(ref,*args,**kwargs):
            reply=original_status(ref,*args,**kwargs)
            if reply["status"]=="approved":
                entered.set()
                if not release.wait(5):raise CompanionClientError("fixture timeout")
            return reply
        def slow_disconnect():
            revoking.set()
            if not revoked.wait(7):raise CompanionClientError("fixture timeout")
            return original_disconnect()
        with patch.object(self.client,"status",side_effect=stale_status),patch.object(self.client,"execute",wraps=self.client.execute) as execute,patch.object(self.client,"disconnect",side_effect=slow_disconnect):
            approved,_=self.approve(self.plan("workspace.list",{"path":"."}))
            tid=approved["task_id"]
            self.local(approved)
            self.assertTrue(entered.wait(3))
            worker=threading.Thread(target=lambda:results.append(self.req("/v1/connect/disconnect",{})))
            worker.start()
            try:
                self.assertTrue(revoking.wait(3))
                self.assertEqual(self.task(tid)["subtitle"],"Stop requested; awaiting companion")
                with self.assertRaisesRegex(APIError,"companion_offline"):
                    self.g.gateway.register_companion(ConnectRef(approved["companion_ref"]["id"],approved["companion_ref"]["digest"],self.client._session),"workspace.list",self.client)
                release.set()
                self.wait_task(tid,"cancelled")
                execute.assert_not_called()
            finally:
                release.set();revoked.set();worker.join(8)
            self.assertEqual(results[0][0],200,results)

    def test_stale_running_poll_does_not_hide_pending_stop(self):
        approved,_=self.approve(self.plan("workspace.list",{"path":"."}))
        tid=approved["task_id"]
        # Make stop transport wait so the local snapshot can be inspected while
        # an older status reply is still being processed.
        entered,release=threading.Event(),threading.Event()
        original=self.client.stop
        def slow_stop(ref):
            entered.set()
            if not release.wait(5):raise CompanionClientError("fixture timeout")
            return original(ref)
        with patch.object(self.client,"stop",side_effect=slow_stop):
            status,reply=self.req("/v1/actions",{"task_id":tid,"action":"cancel","request_id":"stop-stale-state","session_epoch":self.epoch})
            self.assertEqual(status,200,reply)
            try:
                self.assertTrue(entered.wait(3))
                self.g.gateway._publish_companion_task(tid,"queued","Awaiting local operator approval")
                self.assertEqual(self.task(tid)["subtitle"],"Stop requested; awaiting companion")
            finally:release.set()
            self.wait_task(tid,"cancelled")

    def test_compact_live_terminal_status_and_cancel_output(self):
        p=self.plan("terminal.run",{"argv":[self.python_command,"-c","import time;print('a',flush=True);time.sleep(5)"],"cwd":".","timeout":8})
        z,_=self.approve(p);tid=z["task_id"]
        ref=ConnectRef(z["companion_ref"]["id"],z["companion_ref"]["digest"],self.client._session)
        self.assertNotIn("stdout",self.client.status(ref,summary=True))
        self.local(z)
        end=time.monotonic()+4
        while time.monotonic()<end:
            t=self.task(tid)
            if t["state"]=="running" and t["subtitle"].startswith("Output "):break
            time.sleep(.08)
        else:self.fail("Live output metadata not published")
        compact=self.client.status(ref,summary=True)
        self.assertNotIn("stdout",compact);self.assertNotIn("stderr",compact)
        self.assertGreater(compact["output_bytes"],0);self.assertGreaterEqual(compact["last_output_age_ms"],0)
        self.assertEqual(self.client.status(ref)["stdout"],"a"+os.linesep)
        self.assertEqual(self.req("/v1/actions",{"request_id":"stop-stream","session_epoch":self.epoch,"action":"cancel","task_id":tid})[0],200)
        t=self.wait_task(tid,"cancelled");self.assertEqual(t["subtitle"],"Cancelled; output ready")
        _,raw=self.raw(tid);result=json.loads(raw)
        self.assertEqual(result["state"],"cancelled");self.assertEqual(result["stdout"],"a"+os.linesep)
        # Existing bridge compatibility: no compact capability means original authenticated status.
        self.client._job_summary=False
        self.assertIn("stdout",self.client.status(ref,summary=True))
    def test_actual_selected_binary_export_read_hash_write_and_path(self):
        image=Image.new("RGB",(80,64),(25,77,121));image.save(self.project/"approved.pdf","PDF")
        raw=(self.project/"approved.pdf").read_bytes()
        p=self.plan("workspace.export",{"path":"approved.pdf"});z,_=self.approve(p)
        self.assertEqual(self.task(z["task_id"])["state"],"queued");self.assertFalse(next(iter(self.bridge.jobs.values())).file)
        self.local(z);self.wait_task(z["task_id"],"completed")
        meta,output=self.raw(z["task_id"]);self.assertEqual(output,raw);self.assertEqual(meta["name"],"approved.pdf")
        (self.project/"note.txt").write_text("exact text")
        z,_=self.approve(self.plan("workspace.read",{"path":"note.txt"}));self.local(z);self.wait_task(z["task_id"],"completed")
        self.assertEqual(self.raw(z["task_id"])[1],b"exact text")
        z,_=self.approve(self.plan("workspace.write",{"path":"new.txt","text":"ok","expected_sha256":None}));self.local(z);self.wait_task(z["task_id"],"completed")
        self.assertEqual((self.project/"new.txt").read_text(),"ok")
        self.assertEqual(self.req("/v1/connect/proposals",{"request_id":"badpath","session_epoch":self.epoch,"kind":"workspace.export","params":{"path":"../private.pdf"}})[0],400)
        # File changed between proposal and approval: fail rather than export a new target.
        z,_=self.approve(self.plan("workspace.export",{"path":"approved.pdf"}))
        (self.project/"approved.pdf").write_bytes(b"changed")
        self.local(z);self.wait_task(z["task_id"],"failed")
    def test_fixture_android_frame_preview_tap_approval_and_stale(self):
        # Fixed, explicitly enabled ADB fixture; no real Android device accessed.
        if os.name=="nt":self.skipTest("POSIX executable fixture")
        buf=io.BytesIO();Image.new("RGB",(1080,2400),(30,80,100)).save(buf,"PNG");source=buf.getvalue()
        png=self.root/"frame.png";png.write_bytes(source);log=self.root/"tap.log"
        adb=self.root/"adb-fixture"
        adb.write_text("#!"+sys.executable+"\nimport sys,pathlib\na=sys.argv[1:]\nassert a[:2]==['-s','OWNER-FIXTURE']\nif a[2:]==['get-state']:print('device')\nelif a[2:]==['exec-out','screencap','-p']:sys.stdout.buffer.write(pathlib.Path("+repr(str(png))+").read_bytes())\nelif a[2:]==['shell','input','tap','4','5']:pathlib.Path("+repr(str(log))+").write_text('approved tap')\nelse:sys.exit(99)\n")
        adb.chmod(0o700);self.bridge.adb=str(adb);self.bridge.serial="OWNER-FIXTURE"
        ts=self.req("/v1/plan",{"request_id":"screenshot-phrase","session_epoch":self.epoch,"message":"手机截图。"})
        self.assertEqual(ts[0],200,ts);p=ts[1]["proposal"]
        z,_=self.approve(p);self.local(z);self.wait_task(z["task_id"],"completed")
        a,preview=self.raw(z["task_id"]);self.assertTrue(a["is_image"]);self.assertTrue(a["scaled"]);self.assertEqual(a["source_sha256"],hashlib.sha256(source).hexdigest())
        self.assertEqual(len(self.raw(z["task_id"],preview=True)[1]),160*160*2)
        sid=z["companion_ref"]["id"]
        p=self.plan("android.tap",{"screenshot_id":sid,"x":4,"y":5});z,_=self.approve(p)
        time.sleep(.4);self.assertFalse(log.exists())
        self.local(z);self.wait_task(z["task_id"],"completed");self.assertEqual(log.read_text(),"approved tap")
        # Same frame ID may not be used after input.
        p=self.plan("android.tap",{"screenshot_id":sid,"x":4,"y":5})
        status,res=self.req(f"/v1/proposals/{p['id']}/decision",{"request_id":"bad-stale","session_epoch":self.epoch,"digest":p["digest"],"decision":"approve"})
        self.assertEqual(status,502)
    def test_opted_in_camera_shutter_exact_foreground_and_new_frame(self):
        if os.name=="nt":self.skipTest("POSIX executable fixture")
        # User explicitly selected this fixture's package in the companion setup;
        # no package autodetection, app launch or broad keyevent.
        package="org.owner.camera"
        png=self.root/"camera-frame.png";Image.new("RGB",(100,140),(40,80,130)).save(png)
        current=self.root/"foreground-package";current.write_text(package)
        taps=self.root/"shutter-count";adb=self.root/"camera-adb"
        adb.write_text("#!"+sys.executable+"\nimport sys,pathlib\na=sys.argv[1:]\nassert a[:2]==['-s','CAMERA-FIXTURE']\nif a[2:]==['get-state']:print('device')\nelif a[2:]==['shell','dumpsys','activity','activities']: print('topResumedActivity=ActivityRecord{fixture u0 '+pathlib.Path("+repr(str(current))+").read_text()+'/.MainActivity t1}')\nelif a[2:]==['exec-out','screencap','-p']:sys.stdout.buffer.write(pathlib.Path("+repr(str(png))+").read_bytes())\nelif a[2:]==['shell','input','tap','20','100']:\n p=pathlib.Path("+repr(str(taps))+");p.write_text(str(int(p.read_text())+1) if p.exists() else '1')\nelse:sys.exit(99)\n")
        adb.chmod(0o700);self.bridge.adb=str(adb);self.bridge.serial="CAMERA-FIXTURE"
        # Without explicit configured camera package the action isn't offered.
        self.assertEqual(self.req("/v1/plan",{"request_id":"unconfigured","session_epoch":self.epoch,"message":"手机相机截图"})[0],503)
        self.bridge.camera_package=package
        res=self.req("/v1/plan",{"request_id":"camera-preview","session_epoch":self.epoch,"message":"手机相机截图"})
        self.assertEqual(res[0],200,res);p=res[1]["proposal"];self.assertIn(package,p["scope"])
        z,_=self.approve(p);self.local(z);self.wait_task(z["task_id"],"completed")
        self.assertTrue(self.raw(z["task_id"])[0]["is_image"])
        frame=z["companion_ref"]["id"]
        shot=self.plan("android.camera_shutter",{"screenshot_id":frame,"x":20,"y":100})
        self.assertIn(package,shot["scope"])
        z,_=self.approve(shot);time.sleep(.3);self.assertFalse(taps.exists())
        # The camera app changed after the owner reviewed its screenshot: no tap.
        current.write_text("org.owner.other");self.local(z);self.wait_task(z["task_id"],"failed");self.assertFalse(taps.exists())
        # Owner brings the explicitly selected app back and approves a new frame.
        current.write_text(package);z,_=self.approve(self.plan("android.camera_screenshot",{}));self.local(z);self.wait_task(z["task_id"],"completed")
        z,_=self.approve(self.plan("android.camera_shutter",{"screenshot_id":z["companion_ref"]["id"],"x":20,"y":100}))
        changed=Image.new("RGB",(100,140),(40,80,130));changed.paste((255,0,0),(0,0,100,50));changed.save(png)
        self.local(z);self.wait_task(z["task_id"],"completed");self.assertEqual(taps.read_text(),"1")
        a,raw=self.raw(z["task_id"])
        self.assertIn("not verified",json.loads(raw)["note"])
        # A new camera frame captured, then the shutter patch itself changes:
        # reject the stale control even though the same camera app is foreground.
        z,_=self.approve(self.plan("android.camera_screenshot",{}));self.local(z);self.wait_task(z["task_id"],"completed")
        z,_=self.approve(self.plan("android.camera_shutter",{"screenshot_id":z["companion_ref"]["id"],"x":20,"y":100}))
        changed.paste((0,255,0),(0,80,40,120));changed.save(png)
        self.local(z);self.wait_task(z["task_id"],"failed");self.assertEqual(taps.read_text(),"1")
    def test_cancel_targeted_and_revocation(self):
        z,_=self.approve(self.plan("terminal.run",{"argv":[self.python_command,"-c","import time;time.sleep(20)"],"cwd":".","timeout":25}))
        self.local(z)
        end=time.monotonic()+5
        while self.task(z["task_id"])["state"]!="running" and time.monotonic()<end:time.sleep(.08)
        self.assertEqual(self.req("/v1/actions",{"request_id":"stop","session_epoch":self.epoch,"action":"cancel","task_id":z["task_id"]})[0],200)
        self.wait_task(z["task_id"],"cancelled")
        other=ConnectClient.pair(self.url,self.bridge.pair_code(),"Other owner")
        with self.assertRaises(CompanionClientError):other._call("/v1/jobs/"+z["companion_ref"]["id"])
        self.assertTrue(self.req("/v1/connect/status")[1]["connected"])
        self.assertEqual(self.req("/v1/connect/disconnect",{})[0],200)
        self.assertFalse(self.req("/v1/connect/status")[1]["connected"])
        self.assertEqual(self.req("/v1/connect/proposals",{"request_id":"after-revoke","session_epoch":self.epoch,"kind":"workspace.list","params":{"path":"."}})[0],503)
        other.disconnect()
    def test_external_developer_confirmation_not_gateway_local_approval(self):
        z,_=self.approve(self.plan("workspace.list",{"path":"."}));ref=z["companion_ref"]
        self.bridge.dev_lease(ref["session"],2)
        session=self.bridge.sessions[ref["session"]]
        # A development confirmation from the separate local companion client is
        # not accepted as the independent local approval on this gateway path.
        self.bridge.confirm_remote(session,ref["id"],ref["digest"])
        self.wait_task(z["task_id"],"failed")
        self.assertEqual(self.bridge.jobs[ref["id"]].state,"approved")
    def test_auth_scope_cross_origin_unsupported_and_limits(self):
        self.assertEqual(self.req("/v1/connect/status",headers={"Authorization":"Bearer bad"})[0],401)
        self.assertEqual(self.req("/v1/connect/status",headers={"Origin":"https://site.invalid"})[0],403)
        self.assertEqual(self.req("/v1/connect/status",headers={"X-RIO-Session":"0"})[0],409)
        self.assertEqual(self.req("/v1/connect/proposals",{"request_id":"badkind","session_epoch":self.epoch,"kind":"windows.screenshot","params":{}})[0],503)
        self.assertFalse(self.bridge.jobs)
        p={"request_id":"large","session_epoch":self.epoch,"kind":"terminal.run","params":{"argv":[self.python_command,"-c","x"*95],"cwd":".","timeout":8}}
        self.assertEqual(self.req("/v1/connect/proposals",p)[0],409)
        # Unverified model content cannot create explicit Connect requests.
        self.assertEqual(self.req("/v1/plan",{"request_id":"bad-direct","session_epoch":self.epoch,"message":"connect {\"kind\":\"terminal.run\",\"kind\":\"workspace.list\",\"params\":{}}"} )[0],400)
        self.assertFalse(self.bridge.jobs)
    def test_local_tls_trust_endpoint_validation_and_pairing(self):
        if not shutil.which("openssl"):self.skipTest("openssl unavailable")
        cert=self.root/"cert.pem";key=self.root/"key.pem"
        subprocess.run(["openssl","req","-x509","-newkey","rsa:2048","-nodes","-sha256","-days","1","-subj","/CN=127.0.0.1","-addext","subjectAltName=IP:127.0.0.1","-keyout",str(key),"-out",str(cert)],check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
        https=server(self.bridge,port=0,cert=str(cert),key=str(key));t=threading.Thread(target=https.serve_forever,daemon=True);t.start()
        try:
            url="https://127.0.0.1:"+str(https.server_port)
            code=self.bridge.pair_code()
            with self.assertRaises(CompanionClientError):ConnectClient.pair(url,code,"TLS denied")
            tlsclient=ConnectClient.pair(url,code,"TLS owner",str(cert))
            self.assertTrue(tlsclient.status_info()["connected"])
            with self.assertRaises(CompanionClientError):ConnectClient.pair(url,code,"Replay",str(cert))
            tlsclient.disconnect()
            for invalid in ("http://192.168.1.1:8767","https://8.8.8.8:8767","http://localhost:8767","http://127.0.0.1:8767/path"):
                with self.assertRaises(CompanionClientError):endpoint(invalid)
        finally:https.shutdown();https.server_close();t.join()
    def test_independent_install_layer(self):
        paired=ConnectClient.pair(self.url,self.bridge.pair_code(),"Layer fixture")
        s=serve(self.root/"layer",self.token,port=0);install(s,paired)
        th=threading.Thread(target=s.serve_forever,daemon=True);th.start()
        try:
            conn=http.client.HTTPConnection("127.0.0.1",s.server_port,timeout=5)
            conn.request("GET","/v1/connect/status",headers={"Authorization":"Bearer "+self.token,"X-RIO-Session":str(s.gateway.epoch)})
            r=conn.getresponse();self.assertEqual(r.status,200);self.assertTrue(json.loads(r.read())["connected"]);conn.close()
            z=s.gateway.planner.request_connect({"request_id":"x","session_epoch":s.gateway.epoch,"kind":"workspace.list","params":{"path":"."}})["proposal"]
            q=s.gateway.planner.decide(z["id"],{"request_id":"d","session_epoch":s.gateway.epoch,"digest":z["digest"],"decision":"approve"})["proposal"]
            self.bridge.decide(q["companion_ref"]["id"],q["companion_ref"]["digest"],True)
            end=time.monotonic()+5
            while s.gateway.tasks[q["task_id"]]["state"] not in ("completed","failed") and time.monotonic()<end:time.sleep(.08)
            self.assertEqual(s.gateway.tasks[q["task_id"]]["state"],"completed")
        finally:s.shutdown();s.server_close();th.join()
if __name__=="__main__":unittest.main()

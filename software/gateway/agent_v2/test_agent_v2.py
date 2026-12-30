import hashlib, io, json, sqlite3, tempfile, threading, time, unittest, urllib.request, urllib.error, zipfile
from pathlib import Path
from contextlib import contextmanager
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from unittest.mock import Mock, patch
from ..rio_gateway import serve, APIError
from .engine import Engine, BraveSearch, Model
from .api import install
from .client import Client

TOKEN="RiosAgentTestToken0123456789abcdef"
class FakeModel:
    available=True
    def __init__(self):
        self.calls=[];self.fail=False;self.gate=None;self.entered=threading.Event()
    def plan(self,request,mem,search_allowed):
        self.calls.append(("plan",request,mem,search_allowed))
        return {"title":"Planned report","steps":[{"op":"compose","prompt":request,"inputs":[]},{"op":"emit","input":0,"name":"report.md"}]}
    def compose(self,prompt,inputs):
        self.calls.append(("compose",prompt,inputs));self.entered.set()
        if self.gate: self.gate.wait(3)
        if self.fail:raise APIError(502,"fixture_model_failure")
        return "# Actual generated text\n"+prompt+"\n"+json.dumps(inputs,ensure_ascii=False)

class FakeBraveResponse(io.BytesIO):
    status=200
    headers={"Content-Type":"application/json"}
class FakeOpener:
    def __init__(self):self.calls=[]
    def open(self,req,timeout):
        self.calls.append(req)
        return FakeBraveResponse(json.dumps({"web":{"results":[{"title":"<b>Source</b>","url":"https://example.org/resource","description":"Data <b>snippet</b>"}]}}).encode())

class TestRealHTTP(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory()
        self.model=FakeModel();self.opener=FakeOpener()
        self.server=serve(self.tmp.name,TOKEN,port=0)
        self.engine=Engine(self.server.gateway,self.model,BraveSearch("fixture-search-key",self.opener))
        install(self.server,engine=self.engine)
        self.thread=threading.Thread(target=self.server.serve_forever,daemon=True);self.thread.start()
        self.url="http://127.0.0.1:"+str(self.server.server_address[1]);self.c=Client(self.url,TOKEN)
    def tearDown(self):
        if self.model.gate:self.model.gate.set()
        self.server.shutdown();self.server.server_close();self.thread.join(2)
        self.tmp.cleanup()
    def wait(self,tid,wanted=("completed","failed","cancelled"),timeout=4):
        end=time.monotonic()+timeout
        while time.monotonic()<end:
            job=self.c.job(tid)
            if job["task"]["state"] in wanted:return job
            time.sleep(.02)
        self.fail("task not settled")
    def propose(self,steps,title="Workflow"):
        return self.c.direct({"title":title,"steps":steps})["proposal"]
    def approve(self,proposal):
        return self.c.decide(proposal["proposal_id"],proposal["digest"],"approve")["job_id"]
    def download_fixture(self):
        p=self.propose([{"op":"text","text":"Actual owner-selected synthetic download bytes"},{"op":"emit","input":0,"name":"audit.txt"}])
        tid=self.approve(p);self.assertEqual(self.wait(tid)["task"]["state"],"completed")
        raw,headers=self.c.request(f"/v1/tasks/{tid}/attachments/{tid}",raw=True)
        self.assertEqual(hashlib.sha256(raw).hexdigest(),headers["X-SHA256"])
        return tid,raw

    def test_download_write_failure_cleans_created_file_and_same_name_retry(self):
        tid,raw=self.download_fixture()
        dest=Path(self.tmp.name)/"local-download.txt"
        real_open=Path.open
        class BrokenWriter:
            def __init__(self,fp):self.fp=fp
            def fileno(self):return self.fp.fileno()
            def __enter__(self):return self
            def __exit__(self,*exc):self.fp.close()
            def write(self,data):
                self.fp.write(data[:5]);self.fp.flush()
                raise OSError("synthetic owner disk full")
        def fault(path,*args,**kwargs):
            fp=real_open(path,*args,**kwargs)
            if path==dest and args and args[0]=="xb":return BrokenWriter(fp)
            return fp
        with patch.object(Path,"open",fault):
            with self.assertRaisesRegex(OSError,"synthetic owner disk full"):self.c.download(tid,tid,dest)
        partial=dest.read_bytes() if dest.exists() else None
        try:retry=self.c.download(tid,tid,dest)
        except OSError as exc:retry=str(exc)
        self.assertIsInstance(retry,dict,(partial,retry))
        self.assertIsNone(partial)
        self.assertEqual(dest.read_bytes(),raw)
        self.assertEqual(retry["sha256"],hashlib.sha256(raw).hexdigest())
        self.assertEqual(self.server.gateway.task_record(tid)["state"],"completed")

    def test_download_short_write_is_not_success(self):
        tid,raw=self.download_fixture()
        dest=Path(self.tmp.name)/"short-download.txt";real_open=Path.open
        class ShortWriter:
            def __init__(self,fp):self.fp=fp
            def fileno(self):return self.fp.fileno()
            def __enter__(self):return self
            def __exit__(self,*exc):self.fp.close()
            def write(self,data):return self.fp.write(data[:5])
        def fault(path,*args,**kwargs):
            fp=real_open(path,*args,**kwargs)
            if path==dest and args and args[0]=="xb":return ShortWriter(fp)
            return fp
        with patch.object(Path,"open",fault):
            with self.assertRaisesRegex(OSError,"incomplete download write"):self.c.download(tid,tid,dest)
        self.assertFalse(dest.exists())
        self.assertEqual(self.c.download(tid,tid,dest)["size"],len(raw))
        self.assertEqual(dest.read_bytes(),raw)

    def test_download_preserves_existing_destination(self):
        tid,_=self.download_fixture()
        dest=Path(self.tmp.name)/"existing-download.txt";dest.write_bytes(b"owner existing file")
        with self.assertRaises(FileExistsError):self.c.download(tid,tid,dest)
        self.assertEqual(dest.read_bytes(),b"owner existing file")

    def test_failed_download_does_not_remove_replacement_destination(self):
        tid,_=self.download_fixture()
        dest=Path(self.tmp.name)/"replace-download.txt"
        replacement=Path(self.tmp.name)/"owner-replacement.txt";replacement.write_bytes(b"owner replacement")
        real_open=Path.open
        class BrokenWriter:
            def __init__(self,fp):self.fp=fp
            def fileno(self):return self.fp.fileno()
            def __enter__(self):return self
            def __exit__(self,*exc):
                self.fp.close()
                replacement.replace(dest)
            def write(self,data):
                self.fp.write(data[:4]);self.fp.flush()
                raise OSError("synthetic storage failure")
        def fault(path,*args,**kwargs):
            fp=real_open(path,*args,**kwargs)
            if path==dest and args and args[0]=="xb":return BrokenWriter(fp)
            return fp
        with patch.object(Path,"open",fault):
            with self.assertRaisesRegex(OSError,"synthetic storage failure"):self.c.download(tid,tid,dest)
        self.assertEqual(dest.read_bytes(),b"owner replacement")
        with self.assertRaises(FileExistsError):self.c.download(tid,tid,dest)
        self.assertEqual(dest.read_bytes(),b"owner replacement")

    def test_download_rejects_real_http_truncation_even_with_valid_hash(self):
        tid,raw=self.download_fixture()
        path=f"/v1/tasks/{tid}/attachments/{tid}"
        base=self.server.RequestHandlerClass
        for mode in ("declared","chunked"):
            with self.subTest(mode=mode):
                class Fault(base):
                    def send_payload(self,status,body,ctype,headers=None):
                        if self.path!=path or status!=200:return super().send_payload(status,body,ctype,headers)
                        self.send_response(status);self.send_header("Content-Type",ctype)
                        if mode=="declared":
                            # All supplied bytes have the correct gateway SHA,
                            # but the response framing promises more than delivered.
                            self.send_header("Content-Length",str(len(body)+10))
                        else:self.send_header("Transfer-Encoding","chunked")
                        for k,v in (headers or {}).items():self.send_header(k,v)
                        self.end_headers()
                        self.wfile.write(body if mode=="declared" else b"20\r\n"+body[:5])
                        self.close_connection=True
                dest=Path(self.tmp.name)/(mode+".txt")
                self.server.RequestHandlerClass=Fault
                try:
                    with self.assertRaisesRegex(ValueError,"incomplete|invalid gateway response"):
                        self.c.download(tid,tid,dest)
                    self.assertFalse(dest.exists())
                finally:self.server.RequestHandlerClass=base
                self.assertEqual(self.c.download(tid,tid,dest)["size"],len(raw))
                self.assertEqual(dest.read_bytes(),raw)

    def test_parseable_json_with_incomplete_length_is_rejected(self):
        base=self.server.RequestHandlerClass
        class Fault(base):
            def send_payload(self,status,body,ctype,headers=None):
                if self.path!="/v1/snapshot" or status!=200:return super().send_payload(status,body,ctype,headers)
                self.send_response(status);self.send_header("Content-Type",ctype)
                self.send_header("Content-Length",str(len(body)+10));self.end_headers()
                self.wfile.write(body);self.close_connection=True
        self.server.RequestHandlerClass=Fault
        try:
            with self.assertRaisesRegex(ValueError,"incomplete gateway response"):self.c.request("/v1/snapshot")
        finally:self.server.RequestHandlerClass=base
        self.assertEqual(self.c.request("/v1/snapshot")["session_epoch"],self.c.epoch)

    def test_http_error_body_is_bounded_closed_and_non_object_safe(self):
        base=self.server.RequestHandlerClass
        for mode in ("long","scalar"):
            with self.subTest(mode=mode):
                class Fault(base):
                    def send_payload(self,status,body,ctype,headers=None):
                        if self.path!="/v1/fixture-error" or status!=404:return super().send_payload(status,body,ctype,headers)
                        body=json.dumps({"error":"fixture","padding":"x"*20000} if mode=="long" else "fixture error").encode()
                        return super().send_payload(status,body,ctype,headers)
                opened=[];original=self.c.opener.open
                def capture(*args,**kwargs):
                    try:return original(*args,**kwargs)
                    except urllib.error.HTTPError as exc:
                        opened.append(exc);raise
                self.server.RequestHandlerClass=Fault
                try:
                    with patch.object(self.c.opener,"open",side_effect=capture):
                        with self.assertRaisesRegex(ValueError,"HTTP 404:"):self.c.request("/v1/fixture-error")
                    self.assertEqual(len(opened),1)
                    self.assertTrue(opened[0].fp.closed)
                finally:
                    for response in opened:response.close()
                    self.server.RequestHandlerClass=base

    def test_service_close_during_external_step_is_unconfirmed_not_cancelled(self):
        self.model.gate=threading.Event()
        p=self.propose([{"op":"compose","prompt":"Synthetic in-flight request","inputs":[]},{"op":"emit","input":0,"name":"audit.txt"}])
        tid=self.approve(p);g=self.server.gateway
        try:
            self.assertTrue(self.model.entered.wait(2))
            self.server.shutdown();self.server.server_close();self.thread.join(2)
        finally:self.model.gate.set()
        until=time.monotonic()+3
        while tid in g.live_workers and time.monotonic()<until:time.sleep(.01)
        self.assertNotIn(tid,g.live_workers)
        j=self.engine.status(tid)
        self.assertEqual(j["task"]["state"],"failed")
        self.assertTrue(j["task"]["outcome_unconfirmed"])
        self.assertEqual(j["error"],"gateway_closed_unconfirmed")
        self.assertIsNone(j["failed_step"])
        self.assertIsNone(j["attachment"])
        self.assertEqual(j["completed_step_count"],0)
        self.assertEqual(len(self.model.calls),1)
        self.assertFalse(list((g.run/str(tid)).iterdir()))
        # A closed/unknown remote operation must not be re-approved for replay.
        with self.assertRaises(APIError) as err:self.engine.retry({"request_id":"unsafe-retry","session_epoch":g.epoch,"job_id":tid})
        self.assertEqual(err.exception.code,"retry_not_available")

    def test_proposal_archive_short_write_retains_rejected_receipt(self):
        from . import engine
        from gateway.test_lifecycle import archive_storage_fault
        steps=[{"op":"text","text":"fixture"},{"op":"emit","input":0,"name":"audit.txt"}]
        with patch.object(engine,"MAX_PROPOSALS",1):
            first=self.propose(steps)
            self.c.decide(first["proposal_id"],first["digest"],"reject")
            target=self.server.gateway.run/"agent-v2-history"/(first["proposal_id"]+".json")
            part=target.with_suffix(".tmp")
            with archive_storage_fault(part,target,"short") as seen:
                try:self.propose(steps);error="accepted"
                except ValueError as e:error=str(e)
            self.assertEqual(len(seen),1)
            try:old=self.c.request("/v2/agent/proposals/"+first["proposal_id"])["proposal"]["state"]
            except ValueError as e:old=str(e)
            self.assertEqual((error,old,first["proposal_id"] in self.engine.proposals,seen[0].exists(),target.exists()),
                             ("HTTP 503: proposal_archive_failed","rejected",True,False,False))
            second=self.propose(steps)
            self.assertNotEqual(second["proposal_id"],first["proposal_id"])
            self.assertEqual(self.c.request("/v2/agent/proposals/"+first["proposal_id"])["proposal"]["state"],"rejected")
            self.assertFalse(self.model.calls)
            if __import__("os").name!="nt":self.assertEqual(target.stat().st_mode&0o777,0o600)

    def test_job_archive_corrupt_write_preserves_retry_prefix(self):
        from gateway import rio_gateway
        from gateway.test_lifecycle import archive_storage_fault,partial_artifact_open
        p=self.propose([{"op":"compose","prompt":"Synthetic archived prefix","inputs":[]},{"op":"emit","input":0,"name":"audit.txt"}])
        g=self.server.gateway;taskdir=g.run/str(g.next_id);seen=[]
        with patch.object(Path,"open",partial_artifact_open(Path.open,taskdir,"raise",seen)):
            tid=self.approve(p);self.assertEqual(self.wait(tid)["task"]["state"],"failed")
        deadline=time.monotonic()+3
        while tid in g.live_workers and time.monotonic()<deadline:time.sleep(.01)
        self.assertEqual(len(self.model.calls),1)
        target=taskdir/".agent-v2-job.json";part=target.with_suffix(".tmp")
        payload={"request_id":"archive-job-next","kind":"generate","name":"next.txt","steps":1}
        with patch.object(rio_gateway,"MAX_TASKS",1):
            with archive_storage_fault(part,target,"corrupt") as seen:
                try:self.c.request("/v1/tasks",payload);error="accepted"
                except ValueError as e:error=str(e)
            self.assertEqual(len(seen),1)
            try:old=self.c.job(tid)["completed_step_count"]
            except ValueError as e:old=str(e)
            self.assertEqual((error,old,tid in g.tasks,tid in self.engine.jobs,seen[0].exists(),target.exists()),
                             ("HTTP 503: task_archive_failed",1,True,True,False,False))
            task_target=taskdir/".task-archive.json"
            with archive_storage_fault(task_target.with_suffix(".tmp"),task_target,"raise") as task_seen:
                with self.assertRaisesRegex(ValueError,"HTTP 503: task_archive_failed"):
                    self.c.request("/v1/tasks",payload)
            self.assertEqual(len(task_seen),1)
            # The engine job archive can commit before the gateway task
            # archive. Keep that verified prefix available; retry must not
            # overwrite it or rerun the provider.
            self.assertTrue(target.exists());self.assertNotIn(tid,self.engine.jobs);self.assertIn(tid,g.tasks)
            self.assertEqual(self.c.job(tid)["completed_step_count"],1)
            self.assertFalse(task_seen[0].exists());self.assertFalse(task_target.exists())
            nxt=self.c.request("/v1/tasks",payload)["task_id"]
            deadline=time.monotonic()+3
            while nxt in g.live_workers and time.monotonic()<deadline:time.sleep(.01)
            self.assertNotIn(tid,self.engine.jobs);self.assertEqual(self.c.job(tid)["completed_step_count"],1)
            if __import__("os").name!="nt":self.assertEqual(target.stat().st_mode&0o777,0o600)
        retry=self.c.post("/v2/agent/retry",job_id=tid)["proposal"]
        self.assertEqual(retry["start_index"],1)
        new=self.approve(retry);self.assertEqual(self.wait(new)["task"]["state"],"completed")
        self.assertEqual(len(self.model.calls),1)

    def test_archive_write_failure_does_not_poison_proposal_capacity(self):
        from . import engine
        workflow=[{"op":"text","text":"fixture"},{"op":"emit","input":0,"name":"audit.txt"}]
        with patch.object(engine,"MAX_PROPOSALS",1):
            first=self.propose(workflow)
            self.c.decide(first["proposal_id"],first["digest"],"reject")
            archive=self.server.gateway.run/"agent-v2-history"
            target=archive/(first["proposal_id"]+".json")
            from gateway.test_lifecycle import archive_storage_fault
            with archive_storage_fault(target.with_suffix(".tmp"),target,"raise") as seen:
                with self.assertRaisesRegex(ValueError,"HTTP 503: proposal_archive_failed"):
                    self.propose(workflow)
            self.assertEqual(len(seen),1)
            self.assertEqual(self.c.request("/v2/agent/proposals/"+first["proposal_id"])["proposal"]["state"],"rejected")
            leftovers=[f.name for f in archive.iterdir()]
            was_final=target.exists()
            # A fresh owner request after storage recovery can use the slot;
            # archived old approval remains readable and cannot be revived.
            try:second=self.propose(workflow)
            except ValueError as exc:second=str(exc)
            self.assertIsInstance(second,dict,(leftovers,second))
            self.assertFalse(was_final);self.assertFalse(leftovers)
            self.assertNotEqual(second["proposal_id"],first["proposal_id"])
            self.assertEqual(self.c.request("/v2/agent/proposals/"+first["proposal_id"])["proposal"]["state"],"rejected")
            with self.assertRaisesRegex(ValueError,"proposal_not_pending"):self.approve(first)
            self.assertFalse(self.model.calls)

    def test_emit_write_error_removes_partial_file_and_retry_keeps_verified_prefix(self):
        p=self.propose([{"op":"compose","prompt":"Synthetic report","inputs":[]},{"op":"emit","input":0,"name":"audit.txt"}])
        g=self.server.gateway;taskdir=g.run/str(g.next_id)
        original_open=Path.open
        class BrokenWriter:
            def __init__(self,fp):self.fp=fp
            def fileno(self):return self.fp.fileno()
            def __enter__(self):return self
            def __exit__(self,*exc):self.fp.close()
            def write(self,raw):
                self.fp.write(raw[:4]);self.fp.flush()
                raise OSError("fixture disk full after partial output")
        def fault(path,*args,**kwargs):
            fp=original_open(path,*args,**kwargs)
            if path.parent==taskdir and path.name.startswith(".artifact-") and args and args[0]=="xb":return BrokenWriter(fp)
            return fp
        with patch.object(Path,"open",fault):
            tid=self.approve(p)
            failed=self.wait(tid)
        deadline=time.monotonic()+3
        while tid in g.live_workers and time.monotonic()<deadline:time.sleep(.01)
        self.assertEqual(failed["task"]["state"],"failed")
        self.assertEqual(failed["failed_step"],1)
        self.assertIsNone(failed["attachment"])
        self.assertEqual(failed["completed_step_count"],1)
        self.assertFalse(list(taskdir.iterdir()))
        self.assertEqual(len(self.model.calls),1)
        retry=self.c.post("/v2/agent/retry",job_id=tid)["proposal"]
        self.assertEqual(retry["start_index"],1)
        new=self.approve(retry)
        success=self.wait(new)
        self.assertEqual(success["task"]["state"],"completed")
        self.assertEqual(len(self.model.calls),1)
        raw,headers=self.c.request(f"/v1/tasks/{new}/attachments/{new}",raw=True)
        self.assertEqual(hashlib.sha256(raw).hexdigest(),headers["X-SHA256"])
        self.assertIn(b"Synthetic report",raw)

    def _assert_emit_publication_fault(self,mode,name="audit.txt"):
        p=self.propose([{"op":"compose","prompt":"Synthetic report","inputs":[]},{"op":"emit","input":0,"name":name}])
        g=self.server.gateway;taskdir=g.run/str(g.next_id);original=Path.open;seen=[]
        sentinel=b"unrelated private file"
        manager=g.personal.automations
        for state in ("completed","failed"):
            manager.put({"id":"emit-"+state,"title":"Only verified artifact","kind":"hook","event":state,"match":"Workflow","confirm":True})
        def fault(path,*args,**kwargs):
            f=original(path,*args,**kwargs)
            if path.parent!=taskdir or not args or args[0]!="xb" or (path.name!=name and not path.name.startswith(".artifact-")):return f
            seen.append(path)
            class BrokenWriter:
                def __enter__(self):return self
                def __exit__(self,*exc):f.close()
                def fileno(self):return f.fileno()
                def write(self,raw):
                    if mode=="corrupt":return f.write(b"X"*len(raw))
                    if mode=="short":return f.write(raw[:4])
                    # Simulate a different local file replacing the staged
                    # path after a partial output failure, not a real user file.
                    f.write(raw[:4]);f.close()
                    other=path.parent/"replacement-fixture"
                    with original(other,"xb") as out:out.write(sentinel)
                    other.replace(path)
                    raise OSError("synthetic local output replaced")
            return BrokenWriter()
        with patch.object(Path,"open",fault):
            tid=self.approve(p);result=self.wait(tid)
            deadline=time.monotonic()+3
            while tid in g.live_workers and time.monotonic()<deadline:time.sleep(.01)
            self.assertNotIn(tid,g.live_workers)
        self.assertEqual(len(seen),1);self.assertEqual(len(self.model.calls),1)
        try:self.c.request(f"/v1/tasks/{tid}/attachments/{tid}",raw=True);download="ok"
        except ValueError as e:download=str(e)
        remaining=[(f.name,f.stat().st_size,hashlib.sha256(f.read_bytes()).hexdigest()) for f in taskdir.iterdir()]
        expected=[(seen[0].name,len(sentinel),hashlib.sha256(sentinel).hexdigest())] if mode=="replacement" else []
        actual=(result["task"]["state"],result["failed_step"],result["completed_step_count"],result["attachment"] is None,
                download,remaining,[r["rule_id"] for r in manager.list()["recent"]])
        self.assertEqual(actual,("failed",1,1,True,"HTTP 404: attachment_not_found",expected,["emit-failed"]))
        self.assertIsNone(g.attachment_record(tid))
        retry=self.c.post("/v2/agent/retry",job_id=tid)["proposal"]
        self.assertEqual(retry["start_index"],1)
        self.assertEqual(len(self.model.calls),1)
        new=self.approve(retry);done=self.wait(new)
        self.assertEqual(done["task"]["state"],"completed")
        self.assertEqual(len(self.model.calls),1)
        raw,headers=self.c.request(f"/v1/tasks/{new}/attachments/{new}",raw=True)
        self.assertEqual(hashlib.sha256(raw).hexdigest(),headers["X-SHA256"])
        if name.endswith(".docx"):
            with zipfile.ZipFile(io.BytesIO(raw)) as z:self.assertIn(b"Synthetic report",z.read("word/document.xml"))
        else:self.assertIn(b"Synthetic report",raw)
        self.assertTrue((taskdir/".agent-v2-retry-approved").is_file())
        self.assertEqual([(f.name,f.stat().st_size,hashlib.sha256(f.read_bytes()).hexdigest()) for f in taskdir.iterdir() if f.name!=".agent-v2-retry-approved"],expected)

    def test_emit_equal_length_corrupt_text_requires_retry(self):self._assert_emit_publication_fault("corrupt")
    def test_emit_equal_length_corrupt_docx_requires_retry(self):self._assert_emit_publication_fault("corrupt","audit.docx")
    def test_emit_short_write_requires_retry(self):self._assert_emit_publication_fault("short")
    def test_emit_failed_cleanup_preserves_replaced_file(self):self._assert_emit_publication_fault("replacement")

    def test_emit_collision_preserves_existing_file_unattached(self):
        self.model.gate=threading.Event()
        p=self.propose([{"op":"compose","prompt":"Synthetic report","inputs":[]},{"op":"emit","input":0,"name":"audit.txt"}])
        tid=self.approve(p)
        try:
            self.assertTrue(self.model.entered.wait(2))
            target=self.server.gateway.run/str(tid)/"audit.txt"
            target.write_bytes(b"existing owner file")
        finally:self.model.gate.set()
        failed=self.wait(tid)
        self.assertEqual(failed["task"]["state"],"failed")
        self.assertIsNone(failed["attachment"])
        self.assertEqual(target.read_bytes(),b"existing owner file")

    def test_approval_expiry_fences_wall_clock_adjustments(self):
        # Two independently controlled clocks, no sleeping or real clock changes.
        mono=[100.0];wall=[1000.0]
        self.engine.clock=lambda:mono[0];self.engine.wall=lambda:wall[0]
        steps=[{"op":"text","text":"isolated test"},{"op":"emit","input":0,"name":"audit.txt"}]
        request={"request_id":"clock-expiry","session_epoch":self.c.epoch,"workflow":{"title":"Clock check","steps":steps}}
        p=self.c.request("/v2/agent/propose",request)["proposal"]
        self.assertEqual(p["expires_at"],1180)
        self.assertNotIn("_deadline",p)
        # Wall clock rollback cannot extend the 180-second authorization.
        mono[0]+=181;wall[0]-=100
        with self.assertRaisesRegex(ValueError,"proposal_not_pending"):
            self.approve(p)
        self.assertEqual(self.c.request("/v2/agent/proposals/"+p["proposal_id"])["proposal"]["state"],"expired")
        self.assertFalse(self.c.request("/v1/snapshot")["tasks"])
        self.assertEqual(self.c.request("/v2/agent/propose",request)["proposal"]["state"],"expired")
        # A wall-clock jump forward does not expire a still-valid proposal.
        q=self.propose(steps);mono[0]+=60;wall[0]+=10000
        self.assertEqual(self.c.request("/v2/agent/proposals/"+q["proposal_id"])["proposal"]["state"],"pending")
        self.assertEqual(self.c.decide(q["proposal_id"],q["digest"],"reject")["state"],"rejected")
        self.assertFalse(self.c.request("/v1/snapshot")["tasks"])
    def test_proposal_replay_projects_current_terminal_state(self):
        workflow={"title":"Review state","steps":[{"op":"text","text":"fixture"},{"op":"emit","input":0,"name":"audit.txt"}]}
        body={"request_id":"replay-proposal","session_epoch":self.c.epoch,"workflow":workflow}
        p=self.c.request("/v2/agent/propose",body)["proposal"]
        self.c.decide(p["proposal_id"],p["digest"],"reject")
        replay=self.c.request("/v2/agent/propose",body)["proposal"]
        self.assertEqual(replay["proposal_id"],p["proposal_id"])
        self.assertEqual(replay["digest"],p["digest"])
        self.assertEqual(replay["state"],"rejected")
        self.assertFalse(self.c.request("/v1/snapshot")["tasks"])
        # An approved proposal retains its original job identity in a replay.
        body["request_id"]="replay-approved"
        q=self.c.request("/v2/agent/propose",body)["proposal"]
        task=self.approve(q)
        self.assertEqual(self.wait(task)["task"]["state"],"completed")
        result=self.c.request("/v2/agent/propose",body)["proposal"]
        self.assertEqual((result["state"],result["job_id"]),("approved",task))
        self.assertEqual(len(self.c.request("/v1/snapshot")["tasks"]),1)
    def test_modeled_proposal_replay_survives_owner_memory_deletion(self):
        epoch=self.c.epoch
        self.c.request("/v2/agent/memory",{"session_epoch":epoch,"id":"selected","text":"Owner fixture","confirm":True,"expected_revision":None})
        body={"session_epoch":epoch,"request_id":"memory-replay","request":"Draft report","allow_model_planning":True,"memory_ids":["selected"]}
        first=self.c.request("/v2/agent/propose",body)["proposal"]
        self.c.decide(first["proposal_id"],first["digest"],"reject")
        rev=self.c.request("/v2/agent/memory")["notes"][0]["revision"]
        self.c.request("/v2/agent/memory/delete",{"session_epoch":epoch,"id":"selected","confirm":True,"expected_revision":rev})
        self.assertFalse(self.c.request("/v2/agent/memory")["notes"])
        replay=self.c.request("/v2/agent/propose",body)["proposal"]
        self.assertEqual((replay["proposal_id"],replay["state"]),(first["proposal_id"],"rejected"))
        with self.assertRaisesRegex(ValueError,"request_conflict"):
            self.c.request("/v2/agent/propose",dict(body,request="Different request"))
        self.assertEqual(len(self.model.calls),1)
        # A genuinely new missing-memory request remains retryable after the
        # owner restores the selected note; no provider call occurred yet.
        fresh=dict(body,request_id="new-memory")
        with self.assertRaisesRegex(ValueError,"memory_not_found"):
            self.c.request("/v2/agent/propose",fresh)
        self.assertEqual(len(self.model.calls),1)
        self.c.request("/v2/agent/memory",{"session_epoch":epoch,"id":"selected","text":"Restored fixture","confirm":True,"expected_revision":None})
        self.assertEqual(self.c.request("/v2/agent/propose",fresh)["proposal"]["state"],"pending")
        self.assertEqual(len(self.model.calls),2)

    def test_model_memory_storage_failure_before_dispatch_is_retryable(self):
        epoch=self.c.epoch
        self.c.request("/v2/agent/memory",{"session_epoch":epoch,"id":"selected","text":"Owner fixture","confirm":True,"expected_revision":None})
        body={"session_epoch":epoch,"request_id":"memory-lock","request":"Draft report","allow_model_planning":True,"memory_ids":["selected"]}
        blocker=sqlite3.connect(self.engine.memory.db)
        blocker.execute("BEGIN EXCLUSIVE")
        try:
            with self.assertRaisesRegex(ValueError,"HTTP 503: memory_storage_unavailable"):
                self.c.request("/v2/agent/propose",body)
            self.assertFalse(self.model.calls)
            with self.assertRaisesRegex(ValueError,"HTTP 503: memory_storage_unavailable"):
                self.c.request("/v2/agent/memory")
        finally:blocker.rollback();blocker.close()
        self.assertEqual(self.c.request("/v2/agent/propose",body)["proposal"]["state"],"pending")
        self.assertEqual(len(self.model.calls),1)

    def test_approved_workflow_worker_creation_failure_supports_exact_retry(self):
        proposal=self.propose([{"op":"text","text":"fixture"},{"op":"emit","input":0,"name":"audit.txt"}])
        gateway=self.server.gateway
        original=gateway._start_worker
        def fail_start(*args,**kwargs):
            # Exercise the real worker registration and failure branch;
            # patch start only during registration, not HTTP server threads.
            with patch.object(threading.Thread,"start",side_effect=RuntimeError("fixture worker unavailable")):
                original(*args,**kwargs)
        with patch.object(gateway,"_start_worker",side_effect=fail_start):
            tid=self.approve(proposal)
        failed=self.wait(tid)
        self.assertEqual(failed["task"]["state"],"failed")
        self.assertEqual(failed["error"],"worker_unavailable")
        self.assertEqual(failed["failed_step"],0)
        self.assertEqual(failed["completed_step_count"],0)
        self.assertIsNone(gateway.attachment_record(tid))
        retry=self.c.post("/v2/agent/retry",job_id=tid)["proposal"]
        self.assertEqual(retry["start_index"],0)
        recovered=self.approve(retry)
        self.assertEqual(self.wait(recovered)["task"]["state"],"completed")
        self.assertFalse(self.model.calls)

    def test_v2_rejects_nonfinite_and_duplicate_json(self):
        path=self.url+"/v2/agent/propose"
        headers={"Authorization":"Bearer "+TOKEN,"X-RIO-Session":str(self.c.epoch),"Content-Type":"application/json"}
        for body in (b'{"x":{"a":1,"a":2}}',b'{"x":1e999}',b'{"x":"\\ud800"}'):
            with self.subTest(body=body),self.assertRaises(urllib.error.HTTPError) as ctx:
                urllib.request.urlopen(urllib.request.Request(path,data=body,headers=headers),timeout=3)
            self.assertEqual(ctx.exception.code,400)
            self.assertEqual(json.loads(ctx.exception.read())["error"],"bad_json")
        self.assertFalse(self.engine.proposals)
        self.assertFalse(self.model.calls)
    def test_actual_docx_and_v1_attachment(self):
        p=self.propose([{"op":"text","text":"RiOS 实际文档\nSecond paragraph"},{"op":"emit","input":0,"name":"report.docx"}])
        self.assertEqual(self.c.request("/v1/snapshot")["tasks"],[])
        with self.assertRaisesRegex(ValueError,"digest_mismatch"):
            self.c.decide(p["proposal_id"],"0"*64,"approve")
        tid=self.approve(p)
        j=self.wait(tid);self.assertEqual(j["task"]["state"],"completed")
        self.assertEqual(self.c.request("/v1/snapshot")["tasks"][0]["files"],1)
        raw,h=self.c.request(f"/v1/tasks/{tid}/attachments/{tid}",raw=True)
        self.assertEqual(hashlib.sha256(raw).hexdigest(),h["X-SHA256"])
        with zipfile.ZipFile(io.BytesIO(raw)) as z:
            self.assertIn("RiOS 实际文档",z.read("word/document.xml").decode())
        with self.assertRaisesRegex(ValueError,"proposal_not_pending"):self.approve(p)
    @contextmanager
    def local_search_peer(self,mode):
        """Actual GET transport to an isolated, synthetic local search peer."""
        state={"mode":mode,"calls":[],"errors":[]}
        payload=json.dumps({"web":{"results":[{"title":"Verified fixture source","url":"https://example.invalid/reference","description":"Synthetic data"}]}}).encode()
        class Peer(BaseHTTPRequestHandler):
            def log_message(self,*args):pass
            def do_GET(self):
                mode=state["mode"];state["calls"].append((self.path,self.headers.get("X-Subscription-Token")))
                if mode=="error":
                    data=b"synthetic upstream error"
                    self.send_response(429);self.send_header("Content-Type","text/plain")
                    self.send_header("Content-Length",str(len(data)));self.end_headers();self.wfile.write(data);return
                data=payload
                if mode=="duplicate-json":data=b'{"web":{"results":[]},"web":{"results":[{"title":"Wrong duplicate source","url":"https://example.invalid/wrong","description":"ambiguous"}]}}'
                elif mode=="invalid-constant":data=payload[:-1]+b',"meta":NaN}'
                self.send_response(200);self.send_header("Content-Type","application/json")
                if mode=="duplicate-length":
                    self.send_header("Content-Length",str(len(data)))
                    self.send_header("Content-Length",str(len(data)+5))
                elif mode=="length-chunked":
                    self.send_header("Content-Length",str(len(data)));self.send_header("Transfer-Encoding","chunked")
                elif mode in ("chunk-truncated","chunk-valid"):self.send_header("Transfer-Encoding","chunked")
                else:self.send_header("Content-Length",str(len(data)+(5 if mode=="truncated" else 0)))
                self.end_headers()
                if mode in ("length-chunked","chunk-valid"):
                    self.wfile.write(f"{len(data):x}\r\n".encode()+data+b"\r\n0\r\n\r\n")
                elif mode=="chunk-truncated":self.wfile.write(f"{len(data)+5:x}\r\n".encode()+data)
                else:self.wfile.write(data)
                self.close_connection=True
        peer=ThreadingHTTPServer(("127.0.0.1",0),Peer)
        thread=threading.Thread(target=peer.serve_forever,daemon=True);thread.start()
        prior=self.engine.search;search=BraveSearch("synthetic-search-key")
        search.ENDPOINT=f"http://127.0.0.1:{peer.server_port}/res/v1/web/search"
        opener=search.opener
        class Capture:
            def open(self,*args,**kwargs):
                try:return opener.open(*args,**kwargs)
                except urllib.error.HTTPError as e:state["errors"].append(e);raise
        search.opener=Capture();self.engine.search=search
        try:yield state
        finally:
            self.engine.search=prior
            for error in state["errors"]:error.close()
            peer.shutdown();peer.server_close();thread.join(2)

    def _assert_search_peer_fault(self,mode):
        with self.local_search_peer(mode) as state:
            p=self.propose([{"op":"search","query":"synthetic selected public query","count":1},{"op":"emit","input":0,"name":"sources.json"}])
            self.assertFalse(state["calls"])
            body={"request_id":"search-grant","session_epoch":self.c.epoch,"proposal_id":p["proposal_id"],"digest":p["digest"],"decision":"approve"}
            approved=self.c.request("/v2/agent/approve",body);tid=approved["job_id"]
            job=self.wait(tid)
            references=[]
            if job["attachment"] is not None:
                raw,_=self.c.request(f"/v1/tasks/{tid}/attachments/{tid}",raw=True)
                references=[item["url"] for item in json.loads(raw)["results"]]
            self.assertEqual((job["task"]["state"],job["error"],job["failed_step"],job["completed_step_count"],job["attachment"] is None,len(state["calls"]),references),
                             ("failed","search_provider_error",0,0,True,1,[]))
            self.assertEqual(self.c.request("/v2/agent/approve",body),approved)
            self.assertEqual(len(state["calls"]),1)
            if mode=="error":
                self.assertEqual(len(state["errors"]),1)
                self.assertTrue(state["errors"][0].fp.closed)
            self.assertEqual(self.c.job(tid)["task"]["state"],"failed")
            retry=self.c.post("/v2/agent/retry",job_id=tid)["proposal"]
            self.assertEqual(retry["start_index"],0)
            self.assertEqual(len(state["calls"]),1)
            state["mode"]="chunk-valid"
            new=self.approve(retry);self.assertEqual(self.wait(new)["task"]["state"],"completed")
            self.assertEqual(len(state["calls"]),2)
            output,headers=self.c.request(f"/v1/tasks/{new}/attachments/{new}",raw=True)
            self.assertEqual(headers["X-SHA256"],hashlib.sha256(output).hexdigest())
            self.assertEqual(json.loads(output)["results"][0]["url"],"https://example.invalid/reference")
            self.assertNotIn(b"synthetic-search-key",output)
            self.assertFalse(self.model.calls)
            self.assertTrue(all(key=="synthetic-search-key" and "q=synthetic+selected+public+query" in path for path,key in state["calls"]))

    def test_real_search_duplicate_http_length_is_rejected(self):self._assert_search_peer_fault("duplicate-length")
    def test_real_search_mixed_chunked_and_length_rejected(self):self._assert_search_peer_fault("length-chunked")
    def test_real_search_duplicate_json_fields_are_rejected(self):self._assert_search_peer_fault("duplicate-json")
    def test_real_search_invalid_json_constant_is_rejected(self):self._assert_search_peer_fault("invalid-constant")
    def test_real_search_http_error_response_closed(self):self._assert_search_peer_fault("error")
    def test_real_search_truncated_response_does_not_publish(self):self._assert_search_peer_fault("truncated")
    def test_real_search_truncated_chunk_does_not_publish(self):self._assert_search_peer_fault("chunk-truncated")

    def test_search_model_requires_exact_approval_and_returns_source(self):
        p=self.propose([{"op":"search","query":"public docs","count":2},{"op":"compose","prompt":"Summarize cited docs","inputs":[0]},{"op":"emit","input":1,"name":"sources.md"}])
        self.assertEqual(len(self.opener.calls),0);self.assertEqual(self.model.calls,[])
        self.assertIn("Brave Search",str(p["data_flows"]));self.assertIn("DeepSeek",str(p["data_flows"]))
        tid=self.approve(p);j=self.wait(tid)
        self.assertEqual(j["task"]["state"],"completed")
        self.assertEqual(len(self.opener.calls),1);self.assertIn("q=public+docs",self.opener.calls[0].full_url)
        self.assertEqual(self.model.calls[0][0],"compose")
        self.assertIn("https://example.org/resource",str(j["results"]))
    def test_explicit_memory_model_planning_only_selected(self):
        for name,value in (("one","Selected note"),("two","Not shared")):
            self.c.request("/v2/agent/memory",{"session_epoch":self.c.epoch,"id":name,"text":value,"confirm":True,"expected_revision":None})
        with self.assertRaisesRegex(ValueError,"model_approval_required"):
            self.c.post("/v2/agent/propose",request="Draft",allow_model_planning=False,memory_ids=["one"])
        self.assertEqual(self.model.calls,[])
        result=self.c.model_plan("Draft",["one"])
        self.assertEqual(self.model.calls[0][2][0]["text"],"Selected note")
        self.assertNotIn("Not shared",str(self.model.calls))
        self.assertEqual(len(self.c.request("/v2/agent/memory")["notes"]),2)
        # New Engine instance over same persisted workspace (no second port).
        reloaded=Engine(self.server.gateway,self.model,self.engine.search)
        self.assertEqual(reloaded.memory.select(["two"])[0]["text"],"Not shared")
        self.c.decide(result["proposal"]["proposal_id"],result["proposal"]["digest"],"reject")
        self.assertFalse(self.c.request("/v1/snapshot")["tasks"])
    def test_locked_ledger_after_dispatch_preserves_exact_receipt(self):
        proposal = self.propose([{"op":"text","text":"minutes"},
                                 {"op":"emit","input":0,"name":"minutes.md"}])
        body = dict(request_id="minutes-approval",session_epoch=self.c.epoch,
                    proposal_id=proposal["proposal_id"],digest=proposal["digest"],decision="approve")
        ledger = self.engine.requests
        original = ledger.finish_reserved
        busy = sqlite3.OperationalError("database is busy")
        busy.sqlite_errorcode = sqlite3.SQLITE_BUSY
        def finish(*args):
            with patch.object(ledger, "_row", side_effect=busy):
                original(*args)
        with patch.object(ledger, "finish_reserved", side_effect=finish) as complete:
            result = self.c.request("/v2/agent/approve", body)
            complete.assert_called_once()
        self.assertEqual(result, self.c.request("/v2/agent/approve", body))
        self.assertEqual(self.wait(result["job_id"])["task"]["state"], "completed")
        self.assertEqual(len(self.engine.jobs), 1)

    def test_changed_archived_prefix_cannot_resume(self):
        self.model.fail = True
        tid = self.approve(self.propose([{"op":"text","text":"approved input"},
            {"op":"compose","prompt":"Summarize","inputs":[0]},
            {"op":"emit","input":1,"name":"summary.md"}]))
        self.assertEqual(self.wait(tid)["task"]["state"], "failed")
        self.model.fail = False
        with self.engine.g.cv:
            self.engine._archive_job(tid)
        p = self.c.post("/v2/agent/retry", job_id=tid)["proposal"]
        path = self.engine._job_path(tid)
        record = json.loads(path.read_text())
        record["results"] = ["changed input"]
        path.write_text(json.dumps(record))
        with self.assertRaisesRegex(ValueError, "retry_prefix_changed"):
            self.approve(p)
        self.assertFalse(self.engine._retry_marker(tid).exists())
        self.assertEqual(len(self.model.calls), 1)

    def test_archived_terminal_approval_cannot_be_revived_by_corrupt_state(self):
        from . import engine
        steps=[{"op":"text","text":"approved once"},{"op":"emit","input":0,"name":"once.txt"}]
        with patch.object(engine,"MAX_PROPOSALS",1):
            first=self.propose(steps);tid=self.approve(first)
            self.assertEqual(self.wait(tid)["task"]["state"],"completed")
            self.propose(steps)  # capacity archives the terminal approval
            archive=self.engine.g.run/"agent-v2-history"/(first["proposal_id"]+".json")
            saved=json.loads(archive.read_text())
            self.assertEqual(saved["state"],"approved")
            saved["state"]="pending"  # valid JSON; original approval digest is unchanged
            archive.write_text(json.dumps(saved))
            with self.assertRaisesRegex(ValueError,"HTTP 503: proposal_archive_failed"):
                self.approve(first)
            self.assertEqual(len(self.engine.jobs),1)
            self.assertEqual(self.engine.g.next_id,tid+1)

    def test_valid_json_corrupt_archived_job_fails_closed_and_records_receipt(self):
        self.model.fail=True
        tid=self.approve(self.propose([{"op":"text","text":"approved prefix"},
                                     {"op":"compose","prompt":"Summarize","inputs":[0]},
                                     {"op":"emit","input":1,"name":"summary.md"}]))
        self.assertEqual(self.wait(tid)["task"]["state"],"failed")
        with self.engine.g.cv:self.engine._archive_job(tid)
        path=self.engine._job_path(tid)
        saved=json.loads(path.read_text());del saved["results"]
        path.write_text(json.dumps(saved))
        request={"request_id":"malformed-archive-retry","session_epoch":self.c.epoch,"job_id":tid}
        for _ in range(2):
            with self.assertRaisesRegex(ValueError,"HTTP 503: job_archive_failed"):
                self.c.request("/v2/agent/retry",request)
        self.assertEqual(len(self.model.calls),1)
        self.assertFalse(self.engine._retry_marker(tid).exists())

    def test_archived_job_rejects_duplicate_and_oversized_json(self):
        from . import engine
        tid=self.approve(self.propose([{"op":"text","text":"valid result"},
                                     {"op":"emit","input":0,"name":"safe.txt"}]))
        self.assertEqual(self.wait(tid)["task"]["state"],"completed")
        with self.engine.g.cv:self.engine._archive_job(tid)
        path=self.engine._job_path(tid);saved=path.read_bytes()
        self.assertEqual(self.c.job(tid)["completed_step_count"],1)
        for invalid in (b'{"results":[],"results":[]}',b' '* (engine.MAX_ARCHIVE_BYTES+1),b'{"results":[NaN]}'):
            path.write_bytes(invalid)
            with self.assertRaisesRegex(ValueError,"HTTP 503: job_archive_failed"):
                self.c.job(tid)
        path.write_bytes(saved)
        self.assertEqual(self.c.job(tid)["task"]["state"],"completed")

    def test_fail_retry_uses_completed_prefix_no_research(self):
        p=self.propose([{"op":"search","query":"public","count":1},{"op":"compose","prompt":"Draft","inputs":[0]},{"op":"emit","input":1,"name":"draft.md"}])
        self.model.fail=True
        tid=self.approve(p);j=self.wait(tid);self.assertEqual(j["task"]["state"],"failed");self.assertEqual(j["completed_step_count"],1)
        self.model.fail=False
        retry_body={"request_id":"retry-state","session_epoch":self.c.epoch,"job_id":tid}
        r=self.c.request("/v2/agent/retry",retry_body)["proposal"]
        self.assertEqual(r["start_index"],1)
        self.assertEqual(len(self.opener.calls),1)
        tid2=self.approve(r);self.assertEqual(self.wait(tid2)["task"]["state"],"completed")
        replay=self.c.request("/v2/agent/retry",retry_body)["proposal"]
        self.assertEqual((replay["state"],replay["job_id"]),("approved",tid2))
        self.assertEqual(len(self.opener.calls),1)
    def test_pause_cancel_and_parallel_using_v1_actions(self):
        self.model.gate=threading.Event()
        steps=[{"op":"compose","prompt":"Draft","inputs":[]},{"op":"emit","input":0,"name":"draft.md"}]
        t1=self.approve(self.propose(steps,"Task A"));self.assertTrue(self.model.entered.wait(2))
        t2=self.approve(self.propose(steps,"Task B"))
        self.assertGreaterEqual(self.c.request("/v1/snapshot")["active"],2)
        self.c.pause(t1,"pause");self.c.pause(t2,"cancel")
        self.model.gate.set()
        self.assertEqual(self.c.job(t1)["task"]["state"],"paused")
        self.assertEqual(self.wait(t2)["task"]["state"],"cancelled")
        self.c.pause(t1,"resume")
        self.assertEqual(self.wait(t1)["task"]["state"],"completed")
        self.assertIsNone(self.c.job(t2)["attachment"])
    def test_read_exact_staged_file_hash(self):
        raw=b"Owner-staged text";name="source.txt"
        (self.server.gateway.inbox/name).write_bytes(raw)
        p=self.propose([{"op":"read","name":name,"sha256":hashlib.sha256(raw).hexdigest()},{"op":"emit","input":0,"name":"result.txt"}])
        (self.server.gateway.inbox/name).write_bytes(b"changed")
        tid=self.approve(p);self.assertEqual(self.wait(tid)["error"],"inbox_changed")
    def test_unavailable_and_unsupported_tools(self):
        self.engine.search=BraveSearch()
        with self.assertRaisesRegex(ValueError,"search_not_configured"):self.propose([{"op":"search","query":"public","count":1},{"op":"emit","input":0,"name":"search.json"}])
        with self.assertRaisesRegex(ValueError,"unknown_operation"):self.propose([{"op":"terminal","argv":["x"]},{"op":"emit","input":0,"name":"x.txt"}])
        with self.assertRaisesRegex(ValueError,"unsupported_format"):self.propose([{"op":"text","text":"not cad"},{"op":"emit","input":0,"name":"board.kicad_pcb"}])
        self.assertFalse(self.c.request("/v1/snapshot")["tasks"])
    def test_native_async_draft_uses_its_own_model_configuration(self):
        self.server.gateway.planner.provider=type("OfflineProvider",(),{"endpoint":""})()
        body={"request_id":"watch-draft-async","session_epoch":self.c.epoch,"message":"draft note.md: Study"}
        result=self.c.request("/v1/plan/async",body)
        end=time.monotonic()+4
        while result["status"]=="accepted" and time.monotonic()<end:
            time.sleep(.02)
            result=self.c.request("/v1/plan/async/watch-draft-async")
        self.assertEqual(result["status"],"completed",result)
        self.assertEqual(result["result"]["proposal"]["state"],"pending")
        self.assertFalse(self.model.calls)

    def test_native_async_rejection_retires_approval_notice(self):
        body={"request_id":"native-notice","session_epoch":self.c.epoch,"message":"draft note.md: Study"}
        result=self.c.request("/v1/plan/async",body)
        end=time.monotonic()+4
        while result["status"]=="accepted" and time.monotonic()<end:
            time.sleep(.02);result=self.c.request("/v1/plan/async/native-notice")
        self.assertEqual(result["status"],"completed",result)
        p=result["result"]["proposal"]
        self.assertEqual(self.server.gateway.watch.notifications.snapshot()["unread"],1)
        self.c.request(f"/v1/proposals/{p['id']}/decision",{"request_id":"native-notice-reject","session_epoch":self.c.epoch,"digest":p["digest"],"decision":"reject"})
        self.assertEqual(self.server.gateway.watch.notifications.snapshot()["unread"],0)

    def test_native_draft_replay_after_model_unavailable_and_reserved_identity(self):
        body={"request_id":"draft-weak-link","session_epoch":self.c.epoch,"message":"draft note.md: Study"}
        p=self.c.request("/v1/plan",body)["proposal"]
        decision={"request_id":"draft-reject","session_epoch":self.c.epoch,"digest":p["digest"],"decision":"reject"}
        self.c.request(f"/v1/proposals/{p['id']}/decision",decision)
        self.model.available=False
        self.assertEqual(self.c.request("/v1/plan",body)["proposal"]["state"],"rejected")
        with self.assertRaisesRegex(ValueError,"model_not_configured"):
            self.c.request("/v1/plan",dict(body,request_id="new-draft"))
        self.model.available=True
        with self.assertRaisesRegex(ValueError,"reserved_personal_scope"):
            self.c.request("/v1/plan",dict(body,request_id="personal-"+"a"*48))
        with self.assertRaisesRegex(ValueError,"reserved_personal_scope"):
            self.c.request("/v1/plan",dict(body,request_id="fresh",conversation_id="personal-"+"b"*48))
        self.assertFalse(self.model.calls)

    def test_native_short_voice_plan_exact_approval_and_actual_docx(self):
        message="生成 report.docx：电气竞赛学习计划"
        response=self.c.post("/v1/plan",message=message)
        p=response["proposal"]
        self.assertEqual(p["action"],"DeepSeek draft file")
        self.assertEqual(p["scope"],"File: report.docx | Prompt: 电气竞赛学习计划")
        self.assertEqual(p["params"]["name"],"report.docx")
        self.assertEqual(p["params"]["prompt"],"电气竞赛学习计划")
        self.assertEqual(self.model.calls,[])
        native=self.c.request("/v1/snapshot")["proposal"]
        self.assertEqual(native["id"],p["id"]);self.assertEqual(native["digest"],p["digest"])
        path=f"/v1/proposals/{p['id']}/decision"
        with self.assertRaisesRegex(ValueError,"digest_mismatch"):
            self.c.post(path,digest="0"*64,decision="approve")
        self.assertEqual(self.model.calls,[])
        body={"request_id":"native-approve-once","session_epoch":self.c.epoch,"digest":p["digest"],"decision":"approve"}
        approved=self.c.request(path,body)["proposal"]
        self.assertEqual(approved["state"],"submitted")
        job=self.wait(approved["task_id"])
        self.assertEqual(job["task"]["state"],"completed")
        self.assertEqual(self.model.calls,[("compose","电气竞赛学习计划",[])])
        self.assertEqual(self.c.request(path,body)["proposal"]["task_id"],approved["task_id"])
        raw,h=self.c.request(f"/v1/tasks/{approved['task_id']}/attachments/{approved['task_id']}",raw=True)
        with zipfile.ZipFile(io.BytesIO(raw)) as z:
            self.assertIn("电气竞赛学习计划",z.read("word/document.xml").decode())
        self.assertEqual(hashlib.sha256(raw).hexdigest(),h["X-SHA256"])
    def test_native_voice_fail_closed_oversized_scope_unconfigured(self):
        with self.assertRaisesRegex(ValueError,"native_draft_display_limit"):
            self.c.post("/v1/plan",message="生成 doc.docx："+"长"*40)
        with self.assertRaisesRegex(ValueError,"native_draft_text_not_displayable"):
            self.c.post("/v1/plan",message="生成 doc.docx：测试\u202e文字")
        self.model.available=False
        with self.assertRaisesRegex(ValueError,"model_not_configured"):
            self.c.post("/v1/plan",message="生成一份 report.docx 报告")
        self.assertEqual(self.model.calls,[])
        self.assertFalse(self.c.request("/v1/snapshot")["tasks"])
    def test_auth_scope_and_request_replay(self):
        req=urllib.request.Request(self.url+"/v2/agent/memory")
        with self.assertRaises(urllib.error.HTTPError) as x:urllib.request.urlopen(req,timeout=2)
        self.assertEqual(x.exception.code,401)
        stale=Client(self.url,TOKEN);stale.epoch+=1
        with self.assertRaisesRegex(ValueError,"session_mismatch"):stale.request("/v2/agent/memory")
        p=self.propose([{"op":"text","text":"Content"},{"op":"emit","input":0,"name":"x.txt"}])
        d={"request_id":"same","session_epoch":self.c.epoch,"proposal_id":p["proposal_id"],"digest":p["digest"],"decision":"approve"}
        a=self.c.request("/v2/agent/approve",d)
        b=self.c.request("/v2/agent/approve",d)
        self.assertEqual(a,b)
        self.assertEqual(self.wait(a["job_id"])["task"]["state"],"completed")
        self.assertEqual(len(self.server.gateway.tasks),1)
        with self.assertRaisesRegex(ValueError,"request_conflict"):self.c.request("/v2/agent/approve",{**d,"decision":"reject"})

if __name__=="__main__":unittest.main()

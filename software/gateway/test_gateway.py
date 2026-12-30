import hashlib
import http.client
import socket
import sqlite3
import io
import wave
import subprocess
import sys
import json
import os
import tempfile
import threading
import time
import unittest
import urllib.request
import urllib.error
from contextlib import contextmanager
from unittest.mock import patch
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from rio_gateway import serve, Provider, DeepSeekProvider, APIError, wav_from_pcm, safe_open

TOKEN="test-only-local-token-xxxxxxxx"
class GatewayTest(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory()
        self.s=serve(self.tmp.name,TOKEN,port=0,step_delay=.08)
        self.thread=threading.Thread(target=self.s.serve_forever,daemon=True)
        self.thread.start()
        self.base=f"http://127.0.0.1:{self.s.server_address[1]}"
    def tearDown(self):
        self.s.shutdown(); self.s.server_close(); self.thread.join()
        self.tmp.cleanup()
    def req(self,path,data=None,token=TOKEN,epoch=None):
        headers={"Authorization":"Bearer "+token,"X-RIO-Session":str(self.s.gateway.epoch if epoch is None else epoch)}
        if data is not None:
            headers["Content-Type"]="application/json"
        r=urllib.request.Request(self.base+path,headers=headers,data=None if data is None else json.dumps(data).encode())
        try:
            with urllib.request.urlopen(r,timeout=3) as resp:
                b=resp.read(); return resp.status, (json.loads(b) if resp.headers["Content-Type"]=="application/json" else b), resp.headers
        except urllib.error.HTTPError as e:
            return e.code,json.loads(e.read()),e.headers
    def raw_post(self,path,raw,headers=(),declared=None):
        # Use a real TCP connection, ending the request body explicitly. This
        # also exercises short bodies and duplicate framing headers.
        length=len(raw) if declared is None else declared
        sock=socket.create_connection(("127.0.0.1",self.s.server_port),timeout=3)
        try:
            request=(f"POST {path} HTTP/1.0\r\nHost: 127.0.0.1\r\n"
                     f"Authorization: Bearer {TOKEN}\r\nX-RIO-Session: {self.s.gateway.epoch}\r\n"
                     f"Content-Type: application/json\r\nContent-Length: {length}\r\n"
                     +"".join(f"{k}: {v}\r\n" for k,v in headers)+"\r\n")
            sock.sendall(request.encode("ascii")+raw);sock.shutdown(socket.SHUT_WR)
            response=http.client.HTTPResponse(sock);response.begin()
            return response.status,json.loads(response.read())
        finally:sock.close()
    def test_task_workspace_failure_is_clean_http_retry(self):
        g=self.s.gateway
        blocked=g.run/str(g.next_id)
        blocked.write_bytes(b"existing owner file")
        body={"request_id":"workspace-blocked","kind":"generate","name":"audit.txt","steps":1}
        first=None
        try:
            try:first=self.req("/v1/tasks",body)[:2]
            except http.client.RemoteDisconnected:first=("connection_lost",None)
            self.assertFalse(g.tasks);self.assertFalse(g.live_workers)
            # After safe pre-dispatch failure, the same identity is retryable.
            status,accepted,_=self.req("/v1/tasks",body)
            self.assertEqual((first,status),((503,{"ok":False,"error":"task_workspace_unavailable"}),201),accepted)
            tid=accepted["task_id"]
            deadline=time.monotonic()+3
            while tid in g.live_workers and time.monotonic()<deadline:time.sleep(.01)
            self.assertEqual(g.task_record(tid)["state"],"completed")
            self.assertIn(b"RiOS task",g.attachment(tid,tid)[1])
            self.assertEqual(self.req("/v1/tasks",body)[1],accepted)
            self.assertEqual(len(g.tasks),1)
            self.assertEqual(blocked.read_bytes(),b"existing owner file")
        finally:blocked.unlink(missing_ok=True)

    def test_snapshot_sequence_advances_when_approval_head_expires(self):
        class Fixture:
            endpoint="fixture-only"
            def choose(self,messages):
                return {"tool":"gateway_generate","args":{"name":"audit.txt","steps":1}}
        planner=self.s.gateway.planner
        clock=[100.0];planner.clock=lambda:clock[0];planner.ttl=10
        planner.provider=Fixture()
        epoch=self.s.gateway.epoch
        body={"session_epoch":epoch,"message":"Generate audit.txt"}
        c,first,_=self.req("/v1/plan",dict(body,request_id="first-expiry",conversation_id="one"))
        self.assertEqual(c,200,first)
        clock[0]=105
        c,second,_=self.req("/v1/plan",dict(body,request_id="second-expiry",conversation_id="two"))
        self.assertEqual(c,200,second)
        self.assertTrue(second["approval_queued"])
        before=self.snap()
        self.assertEqual(before["proposal"]["id"],first["proposal"]["id"])
        clock[0]=109
        self.assertEqual(self.snap()["seq"],before["seq"])
        clock[0]=111
        # A separate lookup may retire an approval before the watch polls.
        retired=planner.get(first["proposal"]["id"],epoch)
        self.assertEqual(retired["proposal"]["state"],"expired")
        after=self.snap()
        self.assertGreater(after["seq"],before["seq"])
        self.assertNotEqual(after["proposal"]["id"],first["proposal"]["id"])
        clock[0]=116
        final=self.snap()
        self.assertGreater(final["seq"],after["seq"])
        self.assertIsNone(final["proposal"])

    def test_expired_async_approval_retires_notice_and_releases_provider(self):
        began,release,finished=threading.Event(),threading.Event(),threading.Event()
        calls=[]
        class Fixture:
            endpoint="fixture-only"
            model_provider="fixture"
            def choose_scoped(self,messages,**kwargs):
                return {"tool":"gateway_generate","args":{"name":"audit.txt","steps":1}}
            def cancel_request(self,rid):
                calls.append(rid);began.set();release.wait(5);finished.set();return True
            def settle_verified(self,*a,**kw):
                raise AssertionError("expired approval must never settle")
        planner=self.s.gateway.planner
        clock=[100.0];planner.clock=lambda:clock[0];planner.ttl=10;planner.provider=Fixture()
        body={"session_epoch":self.s.gateway.epoch,"message":"Generate audit.txt","request_id":"expire-async"}
        c,res,_=self.req("/v1/plan/async",body)
        self.assertIn(c,(200,202))
        deadline=time.monotonic()+3
        while res["status"]=="accepted" and time.monotonic()<deadline:
            time.sleep(.02)
            c,res,_=self.req("/v1/plan/async/expire-async")
        self.assertEqual(res["status"],"completed",res)
        self.assertEqual(self.s.gateway.watch.notifications.snapshot()["unread"],1)
        clock[0]=111
        try:
            self.assertIsNone(self.snap()["proposal"])
            self.assertTrue(began.wait(1),"expired provider was not released")
            self.assertEqual(planner.pi_run_status("expire-async",self.s.gateway.epoch)["run"]["state"],"expired")
            self.assertEqual(self.s.gateway.watch.notifications.snapshot()["unread"],0)
            # Repeated snapshots while release is blocked remain responsive.
            self.assertIsNone(self.snap()["proposal"])
            self.assertEqual(calls,["expire-async"])
        finally:
            release.set()
            if began.is_set():self.assertTrue(finished.wait(2))

    def test_async_approval_notice_is_read_on_rejection(self):
        class Fixture:
            endpoint="fixture-only"
            def choose(self,messages):
                return {"tool":"gateway_generate","args":{"name":"audit.txt","steps":1}}
        self.s.gateway.planner.provider=Fixture()
        body={"session_epoch":self.s.gateway.epoch,"message":"Generate audit.txt","request_id":"notice-reject"}
        c,res,_=self.req("/v1/plan/async",body)
        self.assertIn(c,(200,202))
        deadline=time.monotonic()+3
        while res["status"]=="accepted" and time.monotonic()<deadline:
            time.sleep(.02);c,res,_=self.req("/v1/plan/async/notice-reject")
        self.assertEqual(res["status"],"completed",res)
        proposal=res["result"]["proposal"]
        self.assertEqual(self.s.gateway.watch.notifications.snapshot()["unread"],1)
        c,decision,_=self.req(f"/v1/proposals/{proposal['id']}/decision",{"session_epoch":self.s.gateway.epoch,"request_id":"reject-notice","digest":proposal["digest"],"decision":"reject"})
        self.assertEqual(c,200,decision)
        self.assertEqual(self.s.gateway.watch.notifications.snapshot()["unread"],0)
        c,replay,_=self.req("/v1/plan/async",body)
        self.assertEqual(replay["result"]["proposal"]["state"],"rejected")
        self.assertEqual(self.s.gateway.watch.notifications.snapshot()["unread"],0)

    def test_late_async_completion_does_not_resurrect_rejected_notice(self):
        class Fixture:
            endpoint="fixture-only"
            def choose(self,messages):
                return {"tool":"gateway_generate","args":{"name":"audit.txt","steps":1}}
        planner=self.s.gateway.planner;planner.provider=Fixture()
        began,release=threading.Event(),threading.Event()
        original=planner.plan
        def slow_return(data):
            result=original(data);began.set();release.wait(5);return result
        planner.plan=slow_return
        body={"session_epoch":self.s.gateway.epoch,"message":"Generate audit.txt","request_id":"late-review"}
        c,res,_=self.req("/v1/plan/async",body)
        self.assertIn(c,(200,202))
        try:
            self.assertTrue(began.wait(3))
            proposal=self.snap()["proposal"]
            c,decision,_=self.req(f"/v1/proposals/{proposal['id']}/decision",{"session_epoch":self.s.gateway.epoch,"request_id":"reject-late-review","digest":proposal["digest"],"decision":"reject"})
            self.assertEqual(c,200,decision)
        finally:release.set()
        deadline=time.monotonic()+3
        while res["status"]=="accepted" and time.monotonic()<deadline:
            time.sleep(.02);c,res,_=self.req("/v1/plan/async/late-review")
        self.assertEqual(res["status"],"completed",res)
        self.assertEqual(res["result"]["proposal"]["state"],"rejected")
        self.assertEqual(self.s.gateway.watch.notifications.snapshot()["unread"],0)

    def test_legacy_companion_cancel_wins_over_delayed_approval(self):
        entered,release=threading.Event(),threading.Event()
        executed=[]
        class Fixture:
            def status(self,ref):
                entered.set()
                if not release.wait(5):raise OSError("fixture timeout")
                return {"status":"approved"}
            def stop(self,ref):
                return {"status":"cancelled"}
            def execute(self,ref):
                executed.append(ref)
                return {"status":"succeeded","action":{"kind":"pc.list_text_files"},"result":{}}
        gateway=self.s.gateway
        tid=gateway.register_companion("fixture","pc.list_text_files",Fixture())
        try:
            self.assertTrue(entered.wait(3))
            status,reply,_=self.req("/v1/actions",{"request_id":"stop-legacy","session_epoch":gateway.epoch,"task_id":tid,"action":"cancel"})
            self.assertEqual(status,200,reply)
        finally:release.set()
        self.wait_state(tid,"cancelled")
        self.assertEqual(executed,[])

    def test_reject_ambiguous_approval_json(self):
        class Fixture:
            endpoint="fixture-only"
            def choose(self,messages):
                return {"tool":"gateway_generate","args":{"name":"audit.txt","steps":1}}
        self.s.gateway.planner.provider=Fixture()
        proposal=self.req("/v1/plan",dict(request_id="plan-safe",session_epoch=self.s.gateway.epoch,message="Generate audit.txt"))[1]["proposal"]
        data=dict(request_id="decision-safe",session_epoch=self.s.gateway.epoch,digest=proposal["digest"],decision="reject")
        ambiguous=json.dumps(data).encode()[:-1]+b',"decision":"approve"}'
        path=f"/v1/proposals/{proposal['id']}/decision"
        self.assertEqual(self.raw_post(path,ambiguous),(400,{"ok":False,"error":"bad_json"}))
        self.assertFalse(self.s.gateway.tasks)
        self.assertEqual(self.s.gateway.planner.get(proposal["id"],self.s.gateway.epoch)["proposal"]["state"],"pending")
        self.assertEqual(self.req(path,data)[1]["proposal"]["state"],"rejected")
    def test_reject_short_and_ambiguous_framing(self):
        raw=json.dumps(dict(request_id="framing",kind="generate",name="audit.txt",steps=1)).encode()
        for headers,declared in [([],len(raw)+7),([("Content-Length",str(len(raw)))],None),([("Transfer-Encoding","")],None)]:
            with self.subTest(headers=headers,declared=declared):
                status,_=self.raw_post("/v1/tasks",raw,headers,declared)
                self.assertIn(status,(400,415))
        self.assertFalse(self.s.gateway.tasks)
        self.assertEqual(self.req("/v1/tasks",json.loads(raw))[0],201)
    def test_reject_malformed_json_everywhere(self):
        for raw in (b'{"x":{"a":1,"a":2}}',b'{"x":NaN}',b'{"x":1e999}',b'{"x":"\\ud800"}',b'['+b'['*1100+b']'*1101):
            with self.subTest(raw=raw[:40]):
                self.assertEqual(self.raw_post("/v1/tasks",raw),(400,{"ok":False,"error":"bad_json"}))
        self.assertFalse(self.s.gateway.tasks)
    def submit(self,name,rid,steps=20,kind="generate"):
        c,b,_=self.req("/v1/tasks",dict(name=name,kind=kind,steps=steps,request_id=rid))
        self.assertEqual(c,201); return b["task_id"]
    def action(self,task,action,rid):
        return self.req("/v1/actions",dict(task_id=task,action=action,request_id=rid,session_epoch=self.s.gateway.epoch))
    def snap(self):
        c,b,_=self.req("/v1/snapshot"); self.assertEqual(c,200); return b
    def task(self,task):
        return next(t for t in self.snap()["tasks"] if t["id"]==task)
    def wait_state(self,task,state):
        end=time.monotonic()+4
        while time.monotonic()<end:
            if self.task(task)["state"]==state: return
            time.sleep(.025)
        self.fail("state not reached "+str(self.task(task)))
    def test_auth_offline_and_scope(self):
        self.assertEqual(self.req("/v1/snapshot",token="wrong")[0],401)
        self.assertEqual(self.req("/v1/chat",dict(request_id="chat",message="hello"))[:2],(503,{"ok":False,"error":"provider_offline"}))
        self.assertEqual(self.req("/v1/tasks",dict(request_id="bad",kind="generate",name="../bad",steps=2))[0],400)
        self.assertEqual(self.req("/v1/tasks",dict(request_id="bad",kind="shell",name="abc",steps=2))[0],400)
        self.assertEqual(self.req("/v1/tasks",dict(request_id="bad",kind="hash",name="missing",steps=2))[0],404)
        # Symlink in inbox is not an approved source file.
        with self.subTest("symlink scope"):
            with tempfile.NamedTemporaryFile() as outside:
                try:
                    (Path(self.tmp.name)/"inbox"/"link").symlink_to(outside.name)
                except OSError as exc:
                    if os.name=="nt" and getattr(exc,"winerror",None)==1314:
                        self.skipTest("symlink creation requires privilege on this host")
                    raise
                self.assertEqual(self.req("/v1/tasks",dict(request_id="bad",kind="hash",name="link",steps=2))[0],404)
        self.assertEqual(self.req("/v1/actions",dict(request_id="bad",task_id=1,action="approve",session_epoch=self.s.gateway.epoch))[0],400)
        epoch=self.snap()["session_epoch"]; self.assertGreater(epoch,0); self.assertEqual(epoch,self.snap()["session_epoch"])
    def test_restart_rejects_stale_task_submission(self):
        old_epoch=self.s.gateway.epoch
        body=dict(request_id="restart-task",kind="generate",name="audit.txt",steps=1)
        status,first,_=self.req("/v1/tasks",body)
        self.assertEqual(status,201)
        self.wait_state(first["task_id"],"completed")
        self.s.shutdown();self.s.server_close();self.thread.join()
        self.s=serve(self.tmp.name,TOKEN,port=0,step_delay=.01)
        self.thread=threading.Thread(target=self.s.serve_forever,daemon=True)
        self.thread.start()
        self.base=f"http://127.0.0.1:{self.s.server_port}"
        self.assertNotEqual(self.s.gateway.epoch,old_epoch)
        self.assertEqual(self.req("/v1/tasks",body,epoch=old_epoch)[:2],(409,{"ok":False,"error":"session_mismatch"}))
        self.assertFalse(self.s.gateway.tasks)
        # Missing and ambiguous session headers must fail closed as well.
        req=urllib.request.Request(self.base+"/v1/tasks",data=json.dumps(body).encode(),
            headers={"Authorization":"Bearer "+TOKEN,"Content-Type":"application/json"})
        with self.assertRaises(urllib.error.HTTPError) as err:urllib.request.urlopen(req,timeout=3)
        self.assertEqual(err.exception.code,409)
        self.assertEqual(self.raw_post("/v1/tasks",json.dumps(body).encode(),
            [("X-RIO-Session",str(old_epoch))])[0],409)
        self.assertFalse(self.s.gateway.tasks)
        # An explicitly fresh submission under the new session remains possible.
        self.assertEqual(self.req("/v1/tasks",dict(body,request_id="fresh-task"))[0],201)

    def test_failure_replays_preserve_status_even_when_provider_offline(self):
        class Failing:
            endpoint="fixture-only"
            calls=0
            def chat(self,messages):
                self.calls+=1
                raise APIError(503,"provider_offline")
        provider=Failing()
        self.s.gateway.provider=provider
        data={"request_id":"chat-failure","message":"hello"}
        first=self.req("/v1/chat",data)[:2]
        self.assertEqual(first,(503,{"ok":False,"error":"provider_offline"}))
        self.assertEqual(self.req("/v1/chat",data)[:2],first)
        self.assertEqual(provider.calls,1)
        provider.endpoint=""
        self.assertEqual(self.req("/v1/chat",dict(data,message="changed"))[0],409)
        self.assertEqual(provider.calls,1)

    def test_voice_error_replay_is_not_rebilled(self):
        class FailingVoice:
            calls=0
            online=True
            def callback(self,operation,provider):
                if not self.online:return None
                def fn(*args):
                    self.calls+=1
                    raise APIError(429,"provider_call_limit")
                return fn
        voice=FailingVoice();self.s.gateway.voice_provider=voice
        body=dict(request_id="voice-failure",session_epoch=self.s.gateway.epoch,text="hello",voice_id="stella",format="pcm")
        first=self.req("/v1/tts",body)[:2]
        self.assertEqual(first,(429,{"ok":False,"error":"provider_call_limit"}))
        self.assertEqual(self.req("/v1/tts",body)[:2],first)
        voice.online=False
        self.assertEqual(self.req("/v1/tts",body)[:2],first)
        self.assertEqual(self.req("/v1/tts",dict(body,text="changed"))[0],409)
        self.assertEqual(voice.calls,1)

    def test_parallel_pause_resume_cancel_and_artifact(self):
        a=self.submit("one.txt","a"); b=self.submit("two.txt","b")
        self.wait_state(a,"running"); self.wait_state(b,"running")
        before=self.snap()
        self.assertEqual(before["active"],2)
        self.assertEqual(self.action(a,"pause","p")[0],200)
        p=self.task(a)["progress"]; time.sleep(.25)
        self.assertEqual(self.task(a)["progress"],p)
        self.assertGreater(self.task(b)["progress"],0)
        self.assertEqual(self.action(b,"cancel","can")[0],200)
        self.wait_state(b,"cancelled")
        self.assertEqual(self.action(a,"resume","r")[0],200)
        self.wait_state(a,"completed")
        now=self.snap(); self.assertGreater(now["seq"],before["seq"]); self.assertEqual(now["active"],0)
        att=now["attachments"][0]
        self.assertEqual(att["task_id"],a)
        path=f"/v1/tasks/{a}/attachments/{att['id']}"
        c,raw,headers=self.req(path)
        self.assertEqual(c,200); self.assertEqual(len(raw),att["size"])
        self.assertEqual(hashlib.sha256(raw).hexdigest(),att["sha256"]); self.assertEqual(headers["X-SHA256"],att["sha256"])
        self.assertIn(b"RiOS task",raw)
        self.assertEqual(self.req(f"/v1/tasks/{b}/attachments/{att['id']}")[0],404)
        self.assertEqual(self.req(path,token="bad")[0],401)
        self.assertEqual(self.req(path,epoch=0)[0],409)
        self.assertEqual(self.req("/v1/actions",dict(task_id=a,action="cancel",request_id="stale",session_epoch=0))[0],409)
        self.assertEqual(self.action(a,"resume","r")[0],200) # identical idempotent retry
        self.assertEqual(self.action(a,"cancel","r")[0],409) # different intent
        self.assertEqual(self.action(a,"pause","new")[0],409) # terminal immutable
    def test_hash_and_idempotency(self):
        raw=b"actual input bytes\x00\x01"*8192
        (Path(self.tmp.name)/"inbox"/"sample.bin").write_bytes(raw)
        a=self.submit("sample.bin","same",steps=4,kind="hash")
        self.assertEqual(a,self.submit("sample.bin","same",steps=4,kind="hash"))
        self.assertEqual(self.req("/v1/tasks",dict(name="other",kind="generate",steps=1,request_id="same"))[0],409)
        self.wait_state(a,"completed"); att=self.snap()["attachments"][0]
        c,body,_=self.req(f"/v1/tasks/{a}/attachments/{att['id']}")
        self.assertEqual(c,200); self.assertEqual(body,(hashlib.sha256(raw).hexdigest()+"  sample.bin\n").encode())
        # Detect modified bytes instead of returning unverified content.
        (self.s.gateway.run/str(a)/att["name"]).write_bytes(b"tampered")
        self.assertEqual(self.req(f"/v1/tasks/{a}/attachments/{att['id']}")[0],409)
    def test_bounded_context_isolation_and_retry(self):
        class FixtureProvider:
            endpoint="fixture-only"
            def __init__(self):
                self.calls=[]
            def chat(self,messages):
                self.calls.append([dict(m) for m in messages])
                return "Fixture response "+str(len(self.calls))
        provider=FixtureProvider()
        self.s.gateway.provider=provider
        def chat(rid,cid,message):
            return self.req("/v1/chat",dict(request_id=rid,conversation_id=cid,message=message))
        self.assertEqual(chat("r1","a","First")[0],200)
        self.assertEqual(chat("r2","b","Separate")[0],200)
        self.assertEqual(chat("r3","a","Next")[0],200)
        self.assertEqual([m["content"] for m in provider.calls[2]],["First","Fixture response 1","Next"])
        self.assertEqual(len(provider.calls[1]),1)
        old=chat("r3","a","Next")
        self.assertEqual(old[0],200); self.assertEqual(len(provider.calls),3)
        self.assertEqual(chat("r3","a","Changed")[0],409)
        for i in range(12):
            self.assertEqual(chat("more"+str(i),"a","Turn "+str(i))[0],200)
        self.assertLessEqual(len(provider.calls[-1]),15)
        self.assertNotIn("First",[m["content"] for m in provider.calls[-1]])
        self.assertNotIn("Separate",[m["content"] for m in provider.calls[-1]])
    def test_import_png_and_actual_preview(self):
        try:
            from PIL import Image
        except ImportError:
            self.skipTest("optional Pillow not installed")
        source=Path(self.tmp.name)/"inbox"/"frame.png"
        fixture=os.getenv("RIO_TEST_FRAME")
        if fixture:
            source.write_bytes(Path(fixture).read_bytes())
        else:
            Image.new("RGB",(466,466),(0,255,0)).save(source)
        a=self.submit("frame.png","image",kind="image")
        self.wait_state(a,"completed")
        self.assertEqual(self.task(a)["shots"],1)
        att=self.snap()["attachments"][0]; self.assertTrue(att["is_image"])
        path=f"/v1/tasks/{a}/attachments/{att['id']}"
        self.assertEqual(self.req(path)[1],source.read_bytes())
        c,raw,h=self.req(path+"/preview")
        self.assertEqual(c,200); self.assertEqual(len(raw),51200)
        self.assertEqual(h["X-Width"],"160"); self.assertEqual(h["X-Height"],"160")
        self.assertEqual(hashlib.sha256(raw).hexdigest(),h["X-SHA256"])
        if not fixture:
            self.assertEqual(raw,b"\xe0\x07"*25600)
        self.assertEqual(self.req(path+"/preview",epoch=0)[0],409)
        self.assertEqual(self.req("/v1/tasks/99/attachments/"+str(att["id"])+"/preview")[0],404)
    @contextmanager
    def local_voice_peer(self,mode):
        """Real urllib transport to an owner-local synthetic speech peer."""
        import rio_gateway
        from local_voice import voice_from_environment
        state={"mode":mode,"calls":[],"errors":[],"entered":threading.Event(),"release":threading.Event()}
        pcm=b"\x00\x00\x01\x00"
        class Peer(BaseHTTPRequestHandler):
            def log_message(self,*args):pass
            def do_POST(self):
                self.rfile.read(int(self.headers["Content-Length"]));state["calls"].append(self.path)
                mode=state["mode"]
                if mode in ("asr-block","asr-block-surrogate"):
                    state["entered"].set();state["release"].wait(5)
                if self.path.endswith("/asr"):
                    transcripts={"asr-surrogate":"\ud800","asr-block-surrogate":"\ud800","asr-nul":"first\x00second","asr-overlong":"测"*1365+"ab",
                                 "asr-limit":"测"*1365+"a","asr-chinese":"你好，完整的中文语音"}
                    if mode=="asr-duplicate":
                        payload=b'{"request_id":"synthetic","text":"first","text":"second","duration_ms":200}'
                    else:payload=json.dumps({"request_id":"synthetic","text":transcripts.get(mode,"fixture speech"),"duration_ms":200}).encode()
                    self.send_response(200);self.send_header("Content-Type","application/json")
                    self.send_header("Content-Length",str(len(payload)));self.end_headers();self.wfile.write(payload);return
                if mode=="error":
                    payload=b"synthetic upstream rate limit"
                    self.send_response(429);self.send_header("Content-Type","text/plain")
                    self.send_header("Content-Length",str(len(payload)));self.end_headers();self.wfile.write(payload);return
                self.send_response(200);self.send_header("Content-Type","audio/pcm")
                if mode=="duplicate":
                    self.send_header("Content-Length",str(len(pcm)));self.send_header("Content-Length",str(len(pcm)+2))
                elif mode=="length-chunked":
                    self.send_header("Content-Length",str(len(pcm)));self.send_header("Transfer-Encoding","chunked")
                elif mode in ("chunk-truncated","chunk-valid"):
                    self.send_header("Transfer-Encoding","chunked")
                else:self.send_header("Content-Length",str(len(pcm)+(2 if mode=="truncated" else 0)))
                self.end_headers()
                if mode in ("length-chunked","chunk-valid"):self.wfile.write(b"4\r\n"+pcm+b"\r\n0\r\n\r\n")
                elif mode=="chunk-truncated":self.wfile.write(b"6\r\n"+pcm)
                else:self.wfile.write(pcm)
                self.close_connection=True
        peer=ThreadingHTTPServer(("127.0.0.1",0),Peer)
        th=threading.Thread(target=peer.serve_forever,daemon=True);th.start()
        try:
            with patch.object(rio_gateway,"DS_BASE","http://127.0.0.1:"+str(peer.server_port)):
                provider=DeepSeekProvider("fixture-voice-token")
                original=provider.opener
                class Capture:
                    def open(self,*args,**kwargs):
                        try:return original.open(*args,**kwargs)
                        except urllib.error.HTTPError as e:state["errors"].append(e);raise
                provider.opener=Capture()
                self.s.gateway.provider=provider
                self.s.gateway.voice_provider=voice_from_environment({"RIO_ASR_PROVIDER":"deepseek","RIO_TTS_PROVIDER":"deepseek"})
                yield state
        finally:
            state["release"].set()
            for response in state["errors"]:response.close()
            peer.shutdown();peer.server_close();th.join(2)

    def voice_asr_raw(self,rid,conn=None):
        import http.client
        connection=conn or http.client.HTTPConnection("127.0.0.1",self.s.server_port,timeout=3)
        raw=wav_from_pcm(b"\x00\x00"*4800)
        connection.request("POST","/v1/asr",raw,{"Authorization":"Bearer "+TOKEN,"X-RIO-Session":str(self.s.gateway.epoch),
                                                "Content-Type":"audio/wav","X-Request-ID":rid})
        if conn is not None:return
        try:
            r=connection.getresponse();return r.status,json.loads(r.read())
        except http.client.RemoteDisconnected:return 0,{"error":"remote_disconnected"}
        finally:connection.close()

    def voice_tts_payload(self,rid):
        return {"request_id":rid,"session_epoch":self.s.gateway.epoch,"text":"fixture speech","voice_id":"stella","format":"pcm"}

    def test_real_voice_asr_invalid_unicode_has_terminal_error_receipt(self):
        with self.local_voice_peer("asr-surrogate") as state:
            first=self.voice_asr_raw("asr-bad")
            replay=self.voice_asr_raw("asr-bad")
            self.assertEqual((first,replay,len(state["calls"])),((502,{"ok":False,"error":"provider_error"}),(502,{"ok":False,"error":"provider_error"}),1))
            state["mode"]="valid"
            code,result=self.voice_asr_raw("asr-fresh")
            self.assertEqual((code,result["text"],len(state["calls"])),(200,"fixture speech",2))

    def _assert_asr_invalid_native_text(self,mode):
        with self.local_voice_peer(mode) as state:
            rid="voice-"+mode
            first=self.voice_asr_raw(rid);again=self.voice_asr_raw(rid)
            self.assertEqual((first,again,len(state["calls"])),
                             ((502,{"ok":False,"error":"provider_error"}),(502,{"ok":False,"error":"provider_error"}),1))
            state["mode"]="asr-chinese"
            status,reply=self.voice_asr_raw(rid+"-fresh")
            self.assertEqual((status,reply["text"],len(state["calls"])),(200,"你好，完整的中文语音",2))
            self.assertEqual(self.voice_asr_raw(rid+"-fresh"),(status,reply))
            self.assertEqual(len(state["calls"]),2)

    def test_real_asr_duplicate_text_fields_are_rejected(self):self._assert_asr_invalid_native_text("asr-duplicate")
    def test_real_asr_nul_text_is_rejected(self):self._assert_asr_invalid_native_text("asr-nul")
    def test_real_asr_over_native_utf8_byte_limit_is_rejected(self):self._assert_asr_invalid_native_text("asr-overlong")

    def test_real_asr_exact_native_utf8_byte_limit_is_preserved(self):
        with self.local_voice_peer("asr-limit") as state:
            code,reply=self.voice_asr_raw("asr-limit")
            text="测"*1365+"a"
            self.assertEqual(len(text.encode("utf-8")),4096)
            self.assertEqual((code,reply["text"]),(200,text))
            self.assertEqual(self.voice_asr_raw("asr-limit"),(code,reply))
            self.assertEqual(len(state["calls"]),1)

    def test_real_voice_tts_http_error_response_is_closed_and_not_replayed(self):
        with self.local_voice_peer("error") as state:
            p=self.voice_tts_payload("tts-error")
            first=self.req("/v1/tts",p)[:2];again=self.req("/v1/tts",p)[:2]
            self.assertEqual((first,again,len(state["calls"]),len(state["errors"])),
                             ((502,{"ok":False,"error":"provider_error"}),(502,{"ok":False,"error":"provider_error"}),1,1))
            self.assertTrue(state["errors"][0].fp.closed)

    def _assert_tts_bad_framing(self,mode):
        with self.local_voice_peer(mode) as state:
            p=self.voice_tts_payload("tts-"+mode)
            first=self.req("/v1/tts",p)[:2];again=self.req("/v1/tts",p)[:2]
            self.assertEqual((first,again,len(state["calls"])),
                             ((502,{"ok":False,"error":"provider_error"}),(502,{"ok":False,"error":"provider_error"}),1))
            state["mode"]="valid"
            status,raw,headers=self.req("/v1/tts",self.voice_tts_payload("tts-recovered"))
            self.assertEqual((status,len(raw),len(state["calls"])),(200,4,2))
            self.assertEqual(headers["X-SHA256"],hashlib.sha256(raw).hexdigest())

    def test_real_voice_tts_duplicate_length_is_rejected(self):self._assert_tts_bad_framing("duplicate")
    def test_real_voice_tts_ambiguous_length_and_chunked_rejected(self):self._assert_tts_bad_framing("length-chunked")
    def test_real_voice_tts_truncated_body_is_not_replayed(self):self._assert_tts_bad_framing("truncated")
    def test_real_voice_tts_truncated_chunk_is_not_replayed(self):self._assert_tts_bad_framing("chunk-truncated")

    def test_real_voice_tts_unambiguous_chunked_response_remains_supported(self):
        with self.local_voice_peer("chunk-valid") as state:
            p=self.voice_tts_payload("valid-chunk")
            status,raw,headers=self.req("/v1/tts",p)
            self.assertEqual((status,raw),(200,b"\x00\x00\x01\x00"))
            self.assertEqual(headers["X-SHA256"],hashlib.sha256(raw).hexdigest())
            self.assertEqual(self.req("/v1/tts",p)[:2],(200,raw))
            self.assertEqual(state["calls"],["/v1/tools/tts"])

    def test_real_voice_client_disconnect_preserves_exact_single_provider_call(self):
        with self.local_voice_peer("asr-block") as state:
            connection=http.client.HTTPConnection("127.0.0.1",self.s.server_port,timeout=3)
            self.voice_asr_raw("drop-client",connection)
            try:self.assertTrue(state["entered"].wait(3))
            finally:connection.close()
            try:
                # Dropping the local HTTP request cannot recall an upstream
                # ASR operation. Exact replay must not send another one.
                self.assertEqual(self.voice_asr_raw("drop-client")[0],409)
                self.assertEqual(state["calls"],["/v1/tools/asr"])
            finally:state["release"].set()
            until=time.monotonic()+3
            while self.s.gateway.voice_active and time.monotonic()<until:time.sleep(.01)
            code,result=self.voice_asr_raw("drop-client")
            self.assertEqual((code,result["text"],state["calls"]),(200,"fixture speech",["/v1/tools/asr"]))

    def _voice_terminal_receipt_under_sqlite_lock(self,mode,expected):
        with self.local_voice_peer(mode) as state:
            conn=http.client.HTTPConnection("127.0.0.1",self.s.server_port,timeout=12)
            db=sqlite3.connect(self.s.gateway.requests.path,timeout=2)
            try:
                self.voice_asr_raw("locked-finish",conn)
                self.assertTrue(state["entered"].wait(3))
                db.execute("BEGIN EXCLUSIVE")
                state["release"].set()
                try:
                    r=conn.getresponse();first=(r.status,json.loads(r.read()))
                except http.client.RemoteDisconnected:first=(0,{"error":"remote_disconnected"})
            finally:
                db.rollback();db.close();state["release"].set();conn.close()
            replay=self.voice_asr_raw("locked-finish")
            self.assertEqual((first,replay,len(state["calls"])),(expected,expected,1))
            state["mode"]="valid"
            self.assertEqual(self.voice_asr_raw("locked-fresh")[0],200)
            self.assertEqual(len(state["calls"]),2)

    def test_real_voice_success_receipt_survives_transient_sqlite_lock(self):
        self._voice_terminal_receipt_under_sqlite_lock("asr-block",(200,{"ok":True,"text":"fixture speech","duration_ms":200}))

    def test_real_voice_error_receipt_survives_transient_sqlite_lock(self):
        self._voice_terminal_receipt_under_sqlite_lock("asr-block-surrogate",(502,{"ok":False,"error":"provider_error"}))

    def test_reserved_finish_never_overwrites_conflicting_or_cancelled_identity(self):
        g=self.s.gateway
        ledger=g.requests
        with g.cv:
            ledger["same"]=("original",None)
            ledger["cancelled"]=("original",None)
            ledger.cancel("cancelled")
            db=sqlite3.connect(ledger.path,timeout=2)
            try:
                db.execute("BEGIN EXCLUSIVE")
                with self.assertRaises(APIError) as caught:
                    ledger.finish_reserved("same","different","invalid")
                self.assertEqual(caught.exception.code,"request_conflict")
                self.assertEqual(ledger.peek("same"),("original",None))
                ledger.finish_reserved("same","original","terminal")
                with self.assertRaises(APIError) as caught:
                    ledger.finish_reserved("same","original","replacement")
                self.assertEqual(caught.exception.code,"request_not_reserved")
            finally:db.rollback();db.close()
            for rid,code in (("cancelled","plan_cancelled"),("missing","request_not_reserved")):
                with self.assertRaises(APIError) as caught:
                    ledger.finish_reserved(rid,"original","invalid")
                self.assertEqual(caught.exception.code,code)
                self.assertIsNone(ledger.peek(rid))
            with self.assertRaises(APIError) as caught:
                ledger.lookup("cancelled","original")
            self.assertEqual(caught.exception.code,"plan_cancelled")
            self.assertEqual(ledger.lookup("same","original"),("original","terminal"))

    @contextmanager
    def local_chat_peer(self,mode):
        """Synthetic loopback DeepSeek chat response; record actual context."""
        import rio_gateway
        state={"mode":mode,"calls":[],"entered":threading.Event(),"release":threading.Event()}
        class Peer(BaseHTTPRequestHandler):
            def log_message(self,*args):pass
            def do_POST(self):
                request=json.loads(self.rfile.read(int(self.headers["Content-Length"])))
                state["calls"].append(request["messages"])
                mode=state["mode"]
                if mode.startswith("block"):
                    state["entered"].set();state["release"].wait(5)
                if mode=="duplicate":
                    payload=b'{"choices":[{"message":{"content":"first","content":"second"},"finish_reason":"stop"}]}'
                elif mode=="duplicate-choices":
                    payload=b'{"choices":[],"choices":[{"message":{"content":"second"},"finish_reason":"stop"}]}'
                elif mode=="nonfinite":
                    payload=b'{"choices":[{"message":{"content":"fixture chat"},"finish_reason":"stop"}],"usage":{"total_tokens":NaN}}'
                else:
                    txt={"nul":"prefix\x00suffix","surrogate":"\ud800","block-invalid":"\ud800","chinese":"你好，完整回答","blank":" \r\n\t","limit":"测"*1365+"a","overlong":"测"*1365+"ab"}.get(mode,"fixture chat")
                    payload=json.dumps({"choices":[{"message":{"content":txt},"finish_reason":"stop"}]}).encode()
                self.send_response(200);self.send_header("Content-Type","application/json")
                self.send_header("Content-Length",str(len(payload)));self.end_headers();self.wfile.write(payload)
        peer=ThreadingHTTPServer(("127.0.0.1",0),Peer)
        th=threading.Thread(target=peer.serve_forever,daemon=True);th.start()
        try:
            with patch.object(rio_gateway,"DS_BASE","http://127.0.0.1:"+str(peer.server_port)):
                self.s.gateway.provider=DeepSeekProvider("fixture-chat-token")
                yield state
        finally:
            state["release"].set();peer.shutdown();peer.server_close();th.join(2)

    def _chat_terminal_receipt_under_sqlite_lock(self,mode,expected):
        with self.local_chat_peer(mode) as state:
            conn=http.client.HTTPConnection("127.0.0.1",self.s.server_port,timeout=12)
            db=sqlite3.connect(self.s.gateway.requests.path,timeout=2)
            data={"request_id":"locked-chat","message":"first","conversation_id":"locked"}
            try:
                conn.request("POST","/v1/chat",json.dumps(data),{"Authorization":"Bearer "+TOKEN,"X-RIO-Session":str(self.s.gateway.epoch),"Content-Type":"application/json"})
                self.assertTrue(state["entered"].wait(3))
                db.execute("BEGIN EXCLUSIVE");state["release"].set()
                r=conn.getresponse();first=(r.status,json.loads(r.read()))
            finally:db.rollback();db.close();state["release"].set();conn.close()
            replay=self.req("/v1/chat",data)[:2]
            calls=len(state["calls"])
            state["mode"]="valid"
            self.assertEqual(self.req("/v1/chat",dict(data,request_id="next-chat",message="next"))[0],200)
            messages=[m["content"] for m in state["calls"][-1]]
            self.assertEqual((first,replay,calls,messages),(expected,expected,1,["first","fixture chat","next"] if expected[0]==200 else ["next"]))

    def test_real_chat_success_receipt_survives_sqlite_lock(self):
        self._chat_terminal_receipt_under_sqlite_lock("block",(200,{"ok":True,"text":"fixture chat"}))

    def test_real_chat_error_receipt_survives_sqlite_lock(self):
        self._chat_terminal_receipt_under_sqlite_lock("block-invalid",(502,{"ok":False,"error":"provider_error"}))

    def _check_chat_invalid_response(self,mode):
        with self.local_chat_peer(mode) as state:
            data={"request_id":"bad-chat","message":"bad","conversation_id":"strict"}
            expected=(502,{"ok":False,"error":"provider_error"})
            first=self.req("/v1/chat",data)[:2]
            replay=self.req("/v1/chat",data)[:2]
            calls=len(state["calls"])
            state["mode"]="chinese"
            fresh=self.req("/v1/chat",dict(data,request_id="fresh-chat",message="next"))[:2]
            self.assertEqual((first,replay,calls,fresh,state["calls"][-1]),(expected,expected,1,(200,{"ok":True,"text":"你好，完整回答"}),[{"role":"user","content":"next"}]))

    def test_real_chat_duplicate_content_rejected(self):self._check_chat_invalid_response("duplicate")
    def test_real_chat_duplicate_choices_rejected(self):self._check_chat_invalid_response("duplicate-choices")
    def test_real_chat_nonfinite_json_rejected(self):self._check_chat_invalid_response("nonfinite")
    def test_real_chat_nul_response_rejected(self):self._check_chat_invalid_response("nul")
    def test_real_chat_surrogate_response_rejected(self):self._check_chat_invalid_response("surrogate")

    def _native_plan_text_boundary(self,mode):
        from agent_planner import DeepSeekPlanProvider
        with self.local_chat_peer(mode) as state:
            self.s.gateway.planner.provider=DeepSeekPlanProvider(self.s.gateway.provider)
            data={"request_id":"native-plan-bad","session_epoch":self.s.gateway.epoch,"message":"Explain basic electricity","conversation_id":"rio-1234abcd-00000001"}
            expected=(502,{"ok":False,"error":"invalid_tool_plan"})
            first=self.req("/v1/plan",data)[:2]
            replay=self.req("/v1/plan",data)[:2]
            calls=len(state["calls"])
            state["mode"]="limit"
            fresh=self.req("/v1/plan",dict(data,request_id="native-plan-fresh",message="Explain voltage"))[:2]
            # The exact native byte boundary must be accepted, with no
            # malformed prior answer retained in the model's history.
            def receipt(pair):
                return (pair[0],pair[1].get("error"),len(pair[1].get("text","").encode("utf-8")))
            self.assertEqual(fresh,(200,{"ok":True,"text":"测"*1365+"a","proposal":None}))
            self.assertEqual((receipt(first),receipt(replay),calls,len(state["calls"][-1])),
                             (receipt(expected),receipt(expected),1,2))  # system + fresh user
            self.assertEqual((first,replay),(expected,expected))
            self.assertEqual(state["calls"][-1][-1:],[{"role":"user","content":"Explain voltage"}])
            self.assertEqual(self.req("/v1/plan",dict(data,request_id="native-plan-fresh",message="Explain voltage"))[:2],fresh)

    def test_native_voice_plan_nul_reply_rejected(self):self._native_plan_text_boundary("nul")
    def test_native_voice_plan_blank_reply_rejected(self):self._native_plan_text_boundary("blank")
    def test_native_voice_plan_4097_utf8_reply_rejected(self):self._native_plan_text_boundary("overlong")
    def test_native_voice_plan_surrogate_reply_rejected(self):self._native_plan_text_boundary("surrogate")

    def test_native_voice_plan_limit_does_not_change_non_native_scope(self):
        from agent_planner import DeepSeekPlanProvider
        with self.local_chat_peer("overlong") as state:
            self.s.gateway.planner.provider=DeepSeekPlanProvider(self.s.gateway.provider)
            data={"request_id":"legacy-plan-long","session_epoch":self.s.gateway.epoch,"message":"Explain basic electricity","conversation_id":"desktop"}
            expected=(200,{"ok":True,"text":"测"*1365+"ab","proposal":None})
            self.assertEqual(self.req("/v1/plan",data)[:2],expected)
            self.assertEqual(self.req("/v1/plan",data)[:2],expected)
            self.assertEqual(len(state["calls"]),1)

    def test_real_voice_shutdown_fences_new_partial_http_request(self):
        import rio_gateway
        with self.local_voice_peer("valid") as state:
            old=self.voice_asr_raw("before-close")
            self.assertEqual(old[0],200)
            raw=wav_from_pcm(b"\x00\x00"*4800)
            entered=threading.Event();original=rio_gateway.Handler.wav_data
            def reading(handler):
                entered.set();return original(handler)
            sock=socket.create_connection(("127.0.0.1",self.s.server_port),timeout=3)
            try:
                head=(f"POST /v1/asr HTTP/1.0\r\nHost: 127.0.0.1:{self.s.server_port}\r\n"
                      f"Authorization: Bearer {TOKEN}\r\nX-RIO-Session: {self.s.gateway.epoch}\r\n"
                      f"X-Request-ID: late-body\r\nContent-Type: audio/wav\r\nContent-Length: {len(raw)}\r\n\r\n").encode("ascii")
                with patch.object(rio_gateway.Handler,"wav_data",reading):
                    sock.sendall(head+raw[:44])
                    self.assertTrue(entered.wait(2))
                    self.s.gateway.begin_shutdown()
                    sock.sendall(raw[44:])
                    response=http.client.HTTPResponse(sock);response.begin()
                    received=(response.status,json.loads(response.read()))
            finally:sock.close()
            self.assertEqual((received,state["calls"]),((503,{"ok":False,"error":"gateway_closing"}),["/v1/tools/asr"]))
            # An already-known receipt is still authoritative; closing
            # prevents only admission of a new voice provider operation.
            self.assertEqual(self.voice_asr_raw("before-close"),old)
            self.assertEqual(self.req("/v1/tts",self.voice_tts_payload("close-tts"))[0],503)
            self.assertEqual(state["calls"],["/v1/tools/asr"])

    def test_real_voice_claimed_before_shutdown_preserves_verified_receipt(self):
        with self.local_voice_peer("asr-block") as state:
            conn=http.client.HTTPConnection("127.0.0.1",self.s.server_port,timeout=5)
            try:
                self.voice_asr_raw("claimed-before-close",conn)
                self.assertTrue(state["entered"].wait(3))
                self.s.gateway.begin_shutdown()
                state["release"].set()
                r=conn.getresponse();reply=(r.status,json.loads(r.read()))
            finally:state["release"].set();conn.close()
            self.assertEqual((reply[0],reply[1]["text"]), (200,"fixture speech"))
            self.assertEqual(self.voice_asr_raw("claimed-before-close"),reply)
            self.assertEqual(state["calls"],["/v1/tools/asr"])

    def test_ds_voice_full_http_cli_and_wire_fixture(self):
        class Response(io.BytesIO):
            def __init__(self,data,ctype):
                super().__init__(data); self.status=200; self.headers={"Content-Type":ctype}
        class Opener:
            def __init__(self): self.calls=[]
            def open(self,req,timeout):
                self.calls.append(req)
                self.assert_request(req,timeout)
                if req.full_url.endswith("/v1/tools/asr"):
                    assert b'name="file"' in req.data and b"RIFF" in req.data
                    return Response(json.dumps({"request_id":"fixture","text":"本地协议测试","duration_ms":200}).encode(),"application/json")
                if req.full_url.endswith("/chat/completions"):
                    payload=json.loads(req.data)
                    assert payload["model"]=="deepseek-flash" and payload["thinking"]=={"type":"disabled"}
                    assert payload["messages"][-1]["content"]=="本地协议测试"
                    return Response(json.dumps({"choices":[{"message":{"content":"测试回复"},"finish_reason":"stop"}]}).encode(),"application/json")
                assert req.full_url.endswith("/v1/tools/tts")
                assert json.loads(req.data)=={"text":"测试回复","voice_id":"stella","format":"pcm","filter_markdown":True}
                return Response(b"\x00\x00"*4800,"audio/pcm")
            def assert_request(self,req,timeout):
                assert req.get_header("Authorization")=="Bearer fixture-secret" and timeout==20
        # No network opener is used; only real client<->local gateway HTTP sockets.
        opener=Opener()
        self.s.gateway.provider=DeepSeekProvider("fixture-secret",opener=opener)
        from local_voice import voice_from_environment
        self.s.gateway.voice_provider=voice_from_environment({"RIO_ASR_PROVIDER":"deepseek","RIO_TTS_PROVIDER":"deepseek"})
        source=Path(self.tmp.name)/"silence.wav"; target=Path(self.tmp.name)/"speech.wav"
        source.write_bytes(wav_from_pcm(b"\x00\x00"*4800))
        cmd=[sys.executable,str(Path(__file__).with_name("rio_cli.py")),"--port",str(self.s.server_address[1]),"--conversation","wire","voice","--input",str(source),"--output",str(target)]
        result=subprocess.run(cmd,env=dict(os.environ,RIO_GATEWAY_TOKEN=TOKEN,PYTHONDONTWRITEBYTECODE="1"),capture_output=True,text=True,timeout=10)
        self.assertEqual(result.returncode,0,result.stderr)
        self.assertEqual(len(opener.calls),3)
        with wave.open(str(target),"rb") as f:
            self.assertEqual((f.getframerate(),f.getnchannels(),f.getsampwidth(),f.getnframes()),(24000,1,2,4800))
        result=subprocess.run(cmd,env=dict(os.environ,RIO_GATEWAY_TOKEN=TOKEN,PYTHONDONTWRITEBYTECODE="1"),capture_output=True,text=True,timeout=10)
        self.assertEqual(result.returncode,1); self.assertEqual(len(opener.calls),3)
        # TTS replay never repeats provider charges.
        body={"request_id":"repeat","session_epoch":self.s.gateway.epoch,"text":"测试回复","voice_id":"stella","format":"pcm"}
        a=self.req("/v1/tts",body); b=self.req("/v1/tts",body)
        self.assertEqual(a[0],200); self.assertEqual(a[1],b[1]); self.assertEqual(len(opener.calls),4)
        self.assertEqual(a[2]["X-SHA256"],hashlib.sha256(a[1]).hexdigest())
        self.assertEqual(self.req("/v1/tts",dict(body,text="changed"))[0],409)
        self.assertEqual(self.req("/v1/chat",dict(request_id="old",message="old"),epoch=0)[0],409)
        self.assertEqual(self.req("/v1/tts",dict(body,session_epoch=0))[0],409)
        self.assertEqual(len(opener.calls),4)

    def test_voice_offline_malformed_and_limits(self):
        def asr(raw,epoch=None):
            headers={"Authorization":"Bearer "+TOKEN,"X-Request-ID":"voice1","X-RIO-Session":str(self.s.gateway.epoch if epoch is None else epoch),"Content-Type":"audio/wav"}
            request=urllib.request.Request(self.base+"/v1/asr",headers=headers,data=raw)
            try:
                with urllib.request.urlopen(request,timeout=3) as r: return r.status,json.loads(r.read())
            except urllib.error.HTTPError as e: return e.code,json.loads(e.read())
        raw=wav_from_pcm(b"\x00\x00"*4800)
        self.assertEqual(asr(raw),(503,{"ok":False,"error":"provider_offline"}))
        self.assertEqual(asr(b"invalid"*10)[0],400)
        data=dict(request_id="t",session_epoch=self.s.gateway.epoch,text="test",voice_id="stella",format="wav")
        self.assertEqual(self.req("/v1/tts",data)[0],503)
        self.assertEqual(self.req("/v1/tts",dict(data,text="a"*513))[0],400)
        self.assertEqual(self.req("/v1/tts",data,token="wrong")[0],401)
        with self.assertRaises(ValueError): DeepSeekProvider("key","not-a-model")
        class BadOpener:
            def open(self,*args,**kwargs): raise AssertionError("offline or exhausted provider must not call")
        p=DeepSeekProvider("fixture",opener=BadOpener(),max_calls=0)
        with self.assertRaises(APIError) as e: p.tts("x","stella","pcm")
        self.assertEqual(e.exception.status,429)
        p=DeepSeekProvider("",opener=BadOpener())
        with self.assertRaises(APIError) as e: p.chat([])
        self.assertEqual(e.exception.status,503)

    def test_provider_config_validation_no_network(self):
        with self.assertRaises(ValueError): Provider("http://example.com/v1/chat/completions","model","token")
        with self.assertRaises(ValueError): Provider("https://example.com/a","model","token")
        with self.assertRaises(ValueError): Provider("https://example.com/v1/chat/completions","model","")

    def test_lone_surrogate_does_not_deadlock_chat_or_crash_tts(self):
        class OkProvider:
            endpoint = "https://example.invalid/v1/chat/completions"
            def chat(self, messages): return "ok"
        self.s.gateway.provider = OkProvider()
        code, res, _ = self.req("/v1/chat", {"request_id": "c1", "message": "hello"})
        self.assertEqual(code, 200, res)
        raw = b'{"request_id":"c2","conversation_id":"default","message":"\\ud800"}'
        headers = {"Authorization": "Bearer " + TOKEN, "X-RIO-Session": str(self.s.gateway.epoch), "Content-Type": "application/json"}
        req = urllib.request.Request(self.base + "/v1/chat", data=raw, headers=headers)
        try:
            with urllib.request.urlopen(req, timeout=3) as r: code, body = r.status, json.loads(r.read())
        except urllib.error.HTTPError as e: code, body = e.code, json.loads(e.read())
        self.assertEqual((code, body.get("error")), (400, "bad_message"))
        code3, res3, _ = self.req("/v1/chat", {"request_id": "c3", "message": "still alive"})
        self.assertEqual(code3, 200, res3)
        tts_raw = json.dumps({"request_id": "t1", "session_epoch": self.s.gateway.epoch, "text": "x", "voice_id": "stella", "format": "pcm"}).replace('"x"', '"\\ud800"').encode("ascii")
        req_tts = urllib.request.Request(self.base + "/v1/tts", data=tts_raw, headers=headers)
        try:
            with urllib.request.urlopen(req_tts, timeout=3) as r: tcode, tbody = r.status, json.loads(r.read())
        except urllib.error.HTTPError as e: tcode, tbody = e.code, json.loads(e.read())
        self.assertEqual((tcode, tbody.get("error")), (400, "bad_voice"))

    def test_voice_unexpected_exception_releases_voice_active(self):
        calls = [0]
        class FlakyVoice:
            def callback(self, op, provider):
                def fn(*args):
                    calls[0] += 1
                    if calls[0] == 1:
                        raise RuntimeError("boom")
                    return b"RIFF" + b"\x00" * 40
                return fn
        self.s.gateway.voice_provider = FlakyVoice()
        c1, _, _ = self.req("/v1/tts", {"request_id": "v1", "session_epoch": self.s.gateway.epoch, "text": "hi", "voice_id": "stella", "format": "pcm"})
        self.assertEqual(c1, 502)
        c2, _, _ = self.req("/v1/tts", {"request_id": "v2", "session_epoch": self.s.gateway.epoch, "text": "hi", "voice_id": "stella", "format": "pcm"})
        self.assertEqual(c2, 200)

    def test_safe_open_rejects_symlink(self):
        inbox = Path(self.tmp.name) / "inbox"
        inbox.mkdir(exist_ok=True)
        outside = Path(self.tmp.name) / "secret.txt"
        outside.write_bytes(b"secret")
        link = inbox / "link.txt"
        try:
            link.symlink_to(outside)
        except OSError:
            self.skipTest("symlink creation requires privilege on this host")
        with self.assertRaises(APIError) as ctx:
            safe_open(inbox, "link.txt")
        self.assertEqual(ctx.exception.status, 404)
if __name__=="__main__": unittest.main(verbosity=2)

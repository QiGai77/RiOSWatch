"""End-to-end: actual localhost HTTP service + actual LVGL watch host.
No real provider key, no shell/device control, only temporary workspace.
"""
import hashlib
import json
import os
import secrets
import subprocess
import sys
import tempfile
import threading
import time
import urllib.request
import urllib.error
import shutil
import wave
import socket
from pathlib import Path

ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT))
sys.path.insert(0,str(ROOT/"gateway"))
from rio_gateway import serve, Provider, APIError
from agent_planner import DeepSeekPlanProvider
from gateway.connectors import ConnectorRegistry
from gateway.connectors.tests.test_registry import FakeTransport, GITHUB, TOKEN

host=Path(sys.argv[1]).resolve()
class ModelPlanFixture:
    endpoint="injected-protocol-test"
    def choose(self,messages):
        content=messages[-1]["content"]
        if "hello chat" in content:
            time.sleep(.3)
            return {"text":"Hello from the local fixture gateway. Your RiOS plan is ready."}
        if "context check" in content:
            assert any(m.get("role")=="user" and "hello chat" in m.get("content","") for m in messages[:-1]),messages
            return {"text":"Context retained"}
        if "long reply" in content:return {"text":"a"*254+"中文内容"}
        if "cancel delayed" in content:
            time.sleep(.7)
            return {"tool":"gateway_generate","args":{"name":"cancelled-plan.txt","steps":2}}
        if "approved.txt" in content:return {"tool":"gateway_generate","args":{"name":"approved.txt","steps":2}}
        if "rejected.txt" in content:return {"tool":"gateway_generate","args":{"name":"rejected.txt","steps":2}}
        raise APIError(503,"provider_offline")

with tempfile.TemporaryDirectory(prefix="rios-gateway-acceptance-") as temp:
    root=Path(temp)
    skill_root=root/"skills";(skill_root/"pcb").mkdir(parents=True)
    (skill_root/"pcb"/"SKILL.md").write_text("Fixture skill guidance",encoding="utf-8")
    os.environ["RIO_SKILLS_DIR"]=str(skill_root)
    token=secrets.token_urlsafe(32)
    server=serve(root/"work",token,port=0,step_delay=.35,provider=Provider(),planner_provider=ModelPlanFixture())
    connector_fixture=FakeTransport([])
    server.gateway.connector_registry=ConnectorRegistry({GITHUB:TOKEN},transport=connector_fixture)
    server.gateway.personal.automations.put({"id":"fixture-schedule","kind":"schedule","title":"Future reminder","interval_s":3600,"first_due":int(time.time())+3600,"action":{"kind":"reminder"},"confirm":True})
    server.gateway.personal.automations.put({"id":"fixture-hook","kind":"hook","title":"Fixture hook","event":"completed","match":"never_matched_fixture","confirm":True})
    # A decision can fail before it reaches the planner, leaving the exact
    # authenticated proposal pending. A malformed acknowledgement is also not
    # proof of acceptance. Only explicit re-review may send another decision.
    decision_attempts=[];handler=server.RequestHandlerClass
    hold_weather=threading.Event();weather_entered=threading.Event();weather_release=threading.Event();weather_calls=[];weather_before_stop=[];priority_task=[0];weather_lock=threading.Lock()
    image_path=[None];image_entered=threading.Event();image_release=threading.Event();bad_image_path=[None];bad_image_bytes=[b""];lost_stop_task=[0];lost_stop_receipts=[]
    class DecisionFault(handler):
        def send_json(self,status,value):
            if self.path=="/v1/actions" and status==200 and value.get("task_id")==lost_stop_task[0]:
                lost_stop_receipts.append(value);self.close_connection=True;self.connection.shutdown(socket.SHUT_RDWR);return
            return super().send_json(status,value)
        def route(self,method):
            if method=="GET" and self.path==bad_image_path[0]:
                raw=bad_image_bytes[0];return self.send_payload(200,raw,"application/octet-stream",{"X-SHA256":hashlib.sha256(raw).hexdigest(),"X-Width":"160junk","X-Height":"160"})
            if method=="GET" and self.path==image_path[0]:
                image_entered.set();image_release.wait(5)
            if method=="POST" and self.path=="/v1/watch/weather/refresh" and hold_weather.is_set():
                self.data()
                with weather_lock:
                    weather_calls.append(time.monotonic());first=len(weather_calls)==1
                    if weather_release.is_set() and server.gateway.task_record(priority_task[0])["state"]!="cancelled":weather_before_stop.append(len(weather_calls))
                if first:weather_entered.set();weather_release.wait(5)
                return self.send_json(200,{"ok":True})
            if method=="POST" and self.path=="/v1/proposals/2/decision":
                decision_attempts.append(self.path)
                if len(decision_attempts)==1:
                    self.data();return self.send_json(503,{"ok":False,"error":"fixture_lost_decision"})
                if len(decision_attempts)==2:
                    self.data();return self.send_json(200,{"ok":True,"proposal":{"id":2,"session_epoch":server.gateway.epoch,"digest":"0"*64,"state":"rejected"}})
            return super().route(method)
    server.RequestHandlerClass=DecisionFault
    worker=threading.Thread(target=server.serve_forever,daemon=True)
    worker.start()
    endpoint=f"http://127.0.0.1:{server.server_address[1]}"
    env=dict(os.environ,RIO_GATEWAY_TOKEN=token)
    def req(path,data=None,epoch=None):
        h={"Authorization":"Bearer "+token}
        if data is not None:h["Content-Type"]="application/json"
        if epoch is not None:h["X-RIO-Session"]=str(epoch)
        with urllib.request.urlopen(urllib.request.Request(endpoint+path,headers=h,data=None if data is None else json.dumps(data).encode()),timeout=4) as r:
            b=r.read()
            return json.loads(b) if r.headers["Content-Type"].startswith("application/json") else b
    def state(task):
        return next(t for t in req("/v1/snapshot")["tasks"] if t["id"]==task)["state"]
    def wait(task,target):
        deadline=time.monotonic()+15
        while time.monotonic()<deadline:
            if state(task)==target:return
            time.sleep(.05)
        raise AssertionError((task,target,state(task)))
    def run(lines,name,token_override=None):
        script=root/f"{name}.txt";script.write_text("\n".join(lines)+"\nquit\n")
        e=dict(env)
        if token_override:e["RIO_GATEWAY_TOKEN"]=token_override
        r=subprocess.run([str(host),"--gateway",endpoint,"--script",str(script)],env=e,cwd=root,text=True,capture_output=True,timeout=45)
        if r.returncode:raise AssertionError(r.stdout+"\n"+r.stderr)
        assert token not in r.stdout+r.stderr
        return r.stdout
    try:
        epoch=req("/v1/snapshot")["session_epoch"]
        run(["assert-online 1","assert-connector 0 unverified","assert-connector 1 not_configured","assert-connector 2 not_configured","assert-connector 3 not_configured","assert-connector 4 not_configured","hold 233 180 700","assert-page APPS","tap 302 421","tap 321 345","assert-page APP_DETAIL","assert-app CONNECTORS","snapshot native-connectors.png","tap 233 381","assert-page TYPE"],"connectors")
        assert (root/"native-connectors.png").stat().st_size>1000
        assert not connector_fixture.calls
        run(["assert-online 1","assert-skill pcb","hold 233 180 700","assert-page APPS","tap 302 421","tap 302 421","tap 302 421","tap 321 345","assert-page APP_DETAIL","assert-app SKILLS","snapshot native-skills.png","tap 233 381","assert-page TYPE"],"skills")
        assert (root/"native-skills.png").stat().st_size>1000
        run(["assert-online 1","assert-automations 1 1","hold 233 180 700","assert-page APPS","tap 302 421","tap 302 421","tap 302 421","tap 302 421","tap 321 255","assert-page APP_DETAIL","assert-app AUTOMATIONS","snapshot native-automations.png"],"automations")
        assert (root/"native-automations.png").stat().st_size>1000
        a=req("/v1/tasks",{"name":"report.txt","kind":"generate","steps":20,"request_id":"task-a"},epoch=epoch)["task_id"]
        b=req("/v1/tasks",{"name":"cancel.txt","kind":"generate","steps":20,"request_id":"task-b"},epoch=epoch)["task_id"]
        req("/v1/actions",{"request_id":"pause-a","session_epoch":epoch,"task_id":a,"action":"pause"})
        wait(a,"paused")
        run(["assert-online 1","assert-tasks 2",f"assert-task-state {a} PAUSED","dispatch TASKS",f"dispatch SELECT_TASK {a}","plus","gateway-sync","gateway-sync",f"assert-task-state {a} RUNNING",f"dispatch SELECT_TASK {b}","minus","gateway-sync","gateway-sync",f"assert-task-state {b} CANCELLED","snapshot native-tasks.png"],"control")
        wait(a,"completed")
        assert state(b)=="cancelled"
        # Hold one real auxiliary HTTP request, then fill the ordinary native
        # queue. Stop must reach the real local Gateway before further weather
        # refreshes. No external weather provider or unrelated task is used.
        server.gateway.delay=.5;priority_task[0]=req("/v1/tasks",{"name":"priority.txt","kind":"generate","steps":20,"request_id":"priority-test"},epoch=epoch)["task_id"]
        wait(priority_task[0],"running");hold_weather.set();marker=root/"priority-queued.png"
        process=subprocess.Popen([str(host),"--panel-pixels","--gateway",endpoint,"--interactive"],cwd=root,env=env,stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
        try:
            tid=priority_task[0];process.stdin.write(f"assert-online 1\nassert-task-state {tid} RUNNING\ndispatch DETAIL 1\ndispatch APP_ACTION 65537\n");process.stdin.flush();assert weather_entered.wait(5),"weather did not start"
            process.stdin.write("\n".join(["dispatch APP_ACTION 65537"]*16+["dispatch TASKS",f"dispatch SELECT_TASK {tid}",f"dispatch STOP {tid}",f"snapshot {marker.name}"])+"\n");process.stdin.flush()
            deadline=time.monotonic()+2
            while not marker.exists() and process.poll() is None and time.monotonic()<deadline:time.sleep(.01)
            assert marker.exists(),"queued control marker missing";deadline=time.monotonic()+.9
            while state(tid)!="cancelled" and time.monotonic()<deadline:time.sleep(.025)
            assert state(tid)=="cancelled" and not weather_release.is_set(),"in-flight weather request starved actual task Stop"
            weather_release.set()
            assert not weather_before_stop,weather_before_stop
            stdout,stderr=process.communicate(f"gateway-sync\nassert-task-state {tid} CANCELLED\nquit\n",timeout=10);assert process.returncode==0,stdout+stderr
            print("PASS actual native Stop wins over saturated auxiliary weather queue")
        finally:
            weather_release.set();hold_weather.clear();server.gateway.delay=.35
            if process.poll() is None:process.kill();process.communicate()
        snap=req("/v1/snapshot")
        attachment=next(x for x in snap["attachments"] if x["task_id"]==a)
        raw=req(f"/v1/tasks/{a}/attachments/{attachment['id']}",epoch=epoch)
        assert hashlib.sha256(raw).hexdigest()==attachment["sha256"]
        assert (root/"native-tasks.png").stat().st_size>1000
        # Actual LVGL frame from the above run (not a captured private desktop).
        png=root/"work"/"inbox"/"watch.png"
        png.write_bytes((root/"native-tasks.png").read_bytes())
        img=req("/v1/tasks",{"name":"watch.png","kind":"image","steps":1,"request_id":"image"},epoch=epoch)["task_id"]
        wait(img,"completed")
        shot=next(x for x in req("/v1/snapshot")["attachments"] if x["task_id"]==img)
        preview=req(f"/v1/tasks/{img}/attachments/{shot['id']}/preview",epoch=epoch)
        assert len(preview)==51200
        lines=["assert-online 1",f"assert-task-state {img} DONE","dispatch TASKS",f"dispatch SELECT_TASK {img}",f"dispatch SHOTS {img}",f"dispatch OPEN_ATTACHMENT {shot['id']}","gateway-sync","gateway-sync","assert-preview 2","snapshot native-preview.png"]
        run(lines,"preview")
        assert (root/"native-preview.png").stat().st_size>1000
        # A malformed legacy image header must not be accepted by stoul
        # prefix parsing, nor leave the owner looking at Waiting forever.
        bad_image_path[0]=f"/v1/tasks/{img}/attachments/{shot['id']}/preview";bad_image_bytes[0]=preview
        process=subprocess.Popen([str(host),"--panel-pixels","--gateway",endpoint,"--interactive"],cwd=root,env=env,stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
        try:
            marker=root/"native-preview-unavailable.png"
            commands=["assert-online 1","dispatch TASKS",f"dispatch SELECT_TASK {img}",f"dispatch SHOTS {img}",f"dispatch OPEN_ATTACHMENT {shot['id']}","gateway-sync","gateway-sync","gateway-sync","assert-preview 3",f"snapshot {marker.name}"]
            process.stdin.write("\n".join(commands)+"\n");process.stdin.flush();deadline=time.monotonic()+5
            while not marker.exists() and process.poll() is None and time.monotonic()<deadline:time.sleep(.025)
            assert marker.exists(),"explicit legacy preview error not shown"
            bad_image_path[0]=None
            stdout,stderr=process.communicate("tap 206 269\ngateway-sync\ngateway-sync\ngateway-sync\nassert-preview 2\nsnapshot native-preview-retry.png\nquit\n",timeout=12)
            assert process.returncode==0,stdout+stderr
            print("PASS malformed legacy image header rejected; actual 412 retry restores verified preview")
        finally:
            bad_image_path[0]=None
            if process.poll() is None:process.kill();process.communicate()
        # Legacy image attachment previews share the document worker too.
        # This real gateway image conversion must not hold the task Stop lane.
        server.gateway.delay=.5;slow_image_task=req("/v1/tasks",{"name":"slow-preview-cancel.txt","kind":"generate","steps":20,"request_id":"slow-image-control"},epoch=epoch)["task_id"]
        wait(slow_image_task,"running");image_path[0]=f"/v1/tasks/{img}/attachments/{shot['id']}/preview"
        process=subprocess.Popen([str(host),"--panel-pixels","--gateway",endpoint,"--interactive"],cwd=root,env=env,stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
        try:
            process.stdin.write(f"assert-online 1\nassert-task-state {slow_image_task} RUNNING\ndispatch TASKS\ndispatch SELECT_TASK {img}\ndispatch SHOTS {img}\ndispatch OPEN_ATTACHMENT {shot['id']}\n");process.stdin.flush()
            assert image_entered.wait(5),"actual image preview HTTP did not start"
            process.stdin.write(f"dispatch BACK\ndispatch TASKS\ndispatch SELECT_TASK {slow_image_task}\ndispatch STOP {slow_image_task}\n");process.stdin.flush()
            deadline=time.monotonic()+.9
            while state(slow_image_task)!="cancelled" and time.monotonic()<deadline:time.sleep(.02)
            assert state(slow_image_task)=="cancelled" and not image_release.is_set(),"legacy image preview starved task stop"
            image_release.set();stdout,stderr=process.communicate(f"gateway-sync\ngateway-sync\nassert-task-state {slow_image_task} CANCELLED\nquit\n",timeout=10)
            assert process.returncode==0,stdout+stderr
            print("PASS actual legacy image attachment request held; task Stop reaches real Gateway before preview release")
        finally:
            image_release.set();image_path[0]=None;server.gateway.delay=.35
            if process.poll() is None:process.kill();process.communicate()
        # Gateway actually applied Stop before its HTTP receipt was lost.
        # UI may not call this "rejected"; authoritative snapshot confirms the
        # task's real terminal state and no automatic duplicate command.
        server.gateway.delay=.5;lost_stop_task[0]=req("/v1/tasks",{"name":"lost-task-ack.txt","kind":"generate","steps":20,"request_id":"lost-stop-ack"},epoch=epoch)["task_id"]
        wait(lost_stop_task[0],"running");tid=lost_stop_task[0]
        run(["assert-online 1",f"assert-task-state {tid} RUNNING","dispatch TASKS",f"dispatch SELECT_TASK {tid}",f"dispatch STOP {tid}","gateway-sync","gateway-sync",f"assert-task-state {tid} CANCELLED",'assert-status "Task state confirmed"'],"lost-stop-ack")
        assert state(tid)=="cancelled" and len(lost_stop_receipts)==1
        lost_stop_task[0]=0;server.gateway.delay=.35
        print("PASS real stop committed with lost HTTP receipt; one request and authoritative state confirmed, not rejected")
        run(["assert-online 0","assert-tasks 0","assert-state OFFLINE"],"denied",secrets.token_urlsafe(32))
        # Personal Agent task alerts from the two completed tasks are now real
        # persistent notices. Verify them and acknowledge before the independent
        # notification fixture; a cancelled task MUST NOT produce an alert.
        task_notices=req("/v1/watch/notifications",epoch=epoch)["items"]
        assert len(task_notices)==2 and all(n["source"]=="personal_task" and not n["read"] for n in task_notices),task_notices
        for n in task_notices:req("/v1/watch/notifications/read",{"id":n["id"]},epoch=epoch)
        # Explicitly submitted local test notification (not a phone notification).
        req("/v1/watch/notifications/push",{"id":"test-note","app":"RiOS test","title":"Integration notification","body":"Local authenticated test"},epoch=epoch)
        # Test-client measurement fixture, not actual battery sensor.
        req("/v1/watch/device/report",{"device_id":"test-client","observed_at":int(time.time()),"values":{"battery_pct":73,"charging":False}},epoch=epoch)
        # Explicitly registered silence WAV. No copyrighted music, no actual audio device needed.
        with wave.open(str(root/"work"/"media"/"test.wav"),"wb") as w:
            w.setnchannels(1);w.setsampwidth(2);w.setframerate(16000);w.writeframes(bytes(32000))
        req("/v1/watch/music/add",{"id":"test-track","name":"test.wav","title":"Test silence","artist":"Local fixture"},epoch=epoch)
        run(["assert-online 1","assert-unread 1","assert-tracks 1","assert-watch-battery 73","dispatch DETAIL 10","snapshot native-notices.png","tap 233 218","gateway-sync","assert-unread 1","tap 317 307","gateway-sync","gateway-sync","assert-unread 0"],"services")
        # The card body is read-only. The explicit Mark read tap must persist
        # the exact notice's acknowledgement at the authenticated gateway.
        notice=next(n for n in req("/v1/watch/notifications",epoch=epoch)["items"] if n["id"]=="test-note")
        assert notice["read"],notice
        # Model planner wire fixture is not a real model call; the proposal/approval
        # and subsequent file generation use the actual HTTP and LVGL paths.
        run(["assert-online 1",'gateway-chat "Generate approved.txt"',"gateway-chat-sync","gateway-sync","assert-approval 1","dispatch TASKS","dispatch APPROVAL_VIEW 1","assert-page APPROVAL_DETAIL","snapshot native-approval.png","dispatch APPROVE 1","gateway-sync","gateway-sync","assert-approval 0"],"approve")
        approved=next(t for t in req("/v1/snapshot")["tasks"] if t["title"]=="Generate approved.txt")
        wait(approved["id"],"completed")
        run(["assert-online 1",'gateway-chat "Generate rejected.txt"',"gateway-chat-sync","gateway-sync","assert-approval 2","dispatch TASKS","dispatch APPROVAL_VIEW 2","dispatch REJECT 2","gateway-sync","gateway-sync","assert-approval 2","snapshot decision-unconfirmed.png","dispatch APPROVAL_VIEW 2","dispatch REJECT 2","gateway-sync","gateway-sync","assert-approval 2","dispatch APPROVAL_VIEW 2","dispatch REJECT 2","gateway-sync","gateway-sync","assert-approval 0"],"reject")
        assert len(decision_attempts)==3,decision_attempts
        assert not any("rejected.txt" in t["title"] for t in req("/v1/snapshot")["tasks"])
        # DOT-inspired type page: real Seed tap, user bubble, real /v1/plan text reply, keyboard, provider failure.
        run(["assert-online 1","tap 233 180","assert-page TYPE","chat-type \"hello chat\"","chat-send","assert-chat 1 1","assert-chat-last 0 \"hello chat\"","snapshot type-thinking.png","gateway-chat-sync",
             "assert-chat-last 1 \"Hello from the local fixture gateway. Your RiOS plan is ready.\"","snapshot native-type-chat.png",
             'chat-type "Another question from Seed"','snapshot native-type-typing.png',"crown","snapshot native-type-keyboard.png",
             'chat-send',"gateway-chat-sync","assert-chat-last 2 \"Model not configured\"","dispatch BACK","assert-page HOME"],"chat-page")
        assert all((root/n).stat().st_size>1000 for n in ("type-thinking.png","native-type-chat.png","native-type-typing.png","native-type-keyboard.png"))
        run(["assert-online 1",'gateway-chat "hello chat"',"gateway-chat-sync",'gateway-chat "context check"',"gateway-chat-sync",
             'assert-chat-last 1 "Context retained"','gateway-chat "long reply"',"gateway-chat-sync",
             'assert-chat-last 1 "'+"a"*252+'..."'],"context-and-utf8")
        run(["assert-online 1",'gateway-chat "cancel delayed"',"dispatch STOP 0",
             'assert-chat-last 2 "Stopped by user"']+["gateway-sync"]*5+["assert-approval 0"],"cancel-delayed-plan")
        assert not any("cancelled-plan.txt" in t["title"] for t in req("/v1/snapshot")["tasks"])
        # Sequential visible notifications from an authenticated fixture. Each
        # poll introduces a new remote ID, so the old 128-entry host map would
        # stop displaying notifications. Other watch services remain alive.
        notices=server.gateway.watch.notifications
        original_snapshot=notices.snapshot
        serial=[0]
        def rotating_notice():
            serial[0]+=1
            return {"status":"available","source":"authenticated_client_push","unread":1,
                    "items":[{"id":f"rotation-{serial[0]}","app":"Test","title":"New notification","body":"Fixture","received_at":int(time.time()),"read":False}]}
        notices.snapshot=rotating_notice
        try:
            run(["assert-online 1"]+["gateway-sync","assert-notifications 1","assert-unread 1"]*140,"notification-lifecycle")
            assert serial[0]>=140
        finally:notices.snapshot=original_snapshot
        # Default DS intentionally unconfigured; no network call or fabricated transcript.
        server.gateway.planner.provider=DeepSeekPlanProvider(server.gateway.provider)
        run(["assert-online 1",'gateway-chat "hello"',"gateway-chat-sync","snapshot provider-offline.png"],"no-provider")
        if os.getenv("RIO_EVIDENCE_DIR"):
            evidence=Path(os.environ["RIO_EVIDENCE_DIR"]);evidence.mkdir(parents=True,exist_ok=True)
            for name in ("native-tasks.png","native-preview.png","native-notices.png","native-approval.png","native-type-chat.png","native-type-typing.png","native-type-keyboard.png","provider-offline.png"):
                shutil.copyfile(root/name,evidence/name)
        print("PASS: actual HTTP + native LVGL, 2 parallel tasks, watch + resume / - cancel, output SHA, PNG preview, watch services, exact model-plan fixture approval and rejection, Seed type chat real reply and provider-offline notice, denied token, explicit DS offline.")
    finally:
        server.shutdown();server.server_close();worker.join()

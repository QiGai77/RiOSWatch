"""Actual native notification inbox with owner-scheduled reminder and persistent read receipt."""
import os,sys,time,threading,tempfile,subprocess,secrets,socket
from pathlib import Path
root=Path(__file__).resolve().parents[1];sys.path.insert(0,str(root))
from gateway.rio_gateway import serve
host=Path(sys.argv[1]).resolve()
out=Path(sys.argv[2]).resolve() if len(sys.argv)>2 else None
with tempfile.TemporaryDirectory() as tmp:
    root=Path(tmp);token=secrets.token_urlsafe(32);srv=serve(root/"work",token,port=0)
    # Let the real gateway commit the first owner action, then lose its reply.
    # The next Save must reuse its identity, not create a second reminder.
    base=srv.RequestHandlerClass;actions=[];receipts=[];plan_receipts=[];lock=threading.Lock();reconnect_mode=threading.Event();offline=threading.Event();reconnect_commit=threading.Event()
    class LoseScheduleReceipt(base):
        def route(self,method):
            if self.path=="/v1/snapshot" and offline.is_set():
                time.sleep(2.2);self.close_connection=True;return
            return super().route(method)
        def data(self):
            data=super().data()
            if self.path=="/v1/watch/action":
                with lock:actions.append((data["request_id"],data["conversation_id"],data["message"]))
            return data
        def send_json(self,status,value):
            if self.path=="/v1/plan" and status==200:
                with lock:plan_receipts.append(value)
                self.close_connection=True;self.connection.shutdown(socket.SHUT_RDWR);return
            if self.path=="/v1/watch/action" and status==200:
                with lock:
                    receipts.append(value);first=len(receipts)==1
                if reconnect_mode.is_set() and not reconnect_commit.is_set():
                    offline.set();reconnect_commit.set();self.close_connection=True;self.connection.shutdown(socket.SHUT_RDWR);return
                if first:
                    self.close_connection=True;self.connection.shutdown(socket.SHUT_RDWR);return
            return super().send_json(status,value)
    srv.RequestHandlerClass=LoseScheduleReceipt
    t=threading.Thread(target=srv.serve_forever,daemon=True);t.start()
    server_stopped=False
    try:
        srv.gateway.personal.reminders.put("test","Review circuit notes",int(time.time())-1)
        lines=["assert-online 1","assert-unread 1","dispatch DETAIL 10","assert-unread 1","snapshot "+str(root/"personal-reminder.png"),"tap 317 307","gateway-sync","gateway-sync","assert-unread 0","quit"]
        script=root/"steps.txt";script.write_text("\n".join(lines)+"\n")
        env=dict(os.environ,RIO_GATEWAY_TOKEN=token,NO_PROXY="localhost,127.0.0.1",no_proxy="localhost,127.0.0.1")
        proc=subprocess.run([str(host),"--gateway",f"http://127.0.0.1:{srv.server_address[1]}","--script",str(script)],cwd=root,env=env,capture_output=True,text=True,timeout=25)
        if proc.returncode:raise AssertionError(proc.stdout+proc.stderr)
        assert srv.gateway.personal.reminders.list()[0]["read_at"] is not None
        if out:
            from PIL import Image
            out.mkdir(parents=True,exist_ok=True)
            Image.open(root/"personal-reminder.png").convert("RGB").save(out/"personal-reminder.png",optimize=True)
        print("PASS native notification: due personal reminder delivered by existing gateway, acknowledged by LVGL action and persisted")
        # Same physical 412 touch sequence sends a manual retry after a real
        # gateway commit with a missing HTTP response, without a new request ID.
        schedule=root/"schedule-steps.txt"
        schedule.write_text("\n".join(["assert-online 1","dispatch APPS","dispatch DETAIL 27","gateway-sync","gateway-sync","tap 206 318","tap 265 329","gateway-chat-sync","gateway-sync","snapshot schedule-unconfirmed.png","tap 265 329","gateway-chat-sync","gateway-sync","snapshot schedule-recovered.png","quit"])+"\n")
        repeated=subprocess.run([str(host),"--panel-pixels","--gateway",f"http://127.0.0.1:{srv.server_address[1]}","--script",str(schedule)],cwd=root,env=env,capture_output=True,text=True,timeout=40)
        assert repeated.returncode==0,repeated.stdout+repeated.stderr
        assert len(actions)==2 and actions[0]==actions[1] and len(receipts)==2,actions
        assert len(srv.gateway.personal.automations.list()["rules"])==1
        print("PASS native 412 reminder: actual gateway commit, lost response, same request identity, one durable rule")
        # Same authenticated remote reconnects after a committed Save whose
        # receipt and next snapshot were lost. Keep only retry identity, not
        # the old scope's sensitive service data.
        reconnect_mode.set()
        native=subprocess.Popen([str(host),"--panel-pixels","--gateway",f"http://127.0.0.1:{srv.server_address[1]}","--interactive"],cwd=root,env=env,stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
        def send(lines):
            native.stdin.write("\n".join(lines)+"\n");native.stdin.flush()
        def stage(name,lines):
            marker=root/name;send(lines+["snapshot "+str(marker)]);end=time.monotonic()+10
            while not marker.exists() and native.poll() is None and time.monotonic()<end:time.sleep(.02)
            assert marker.exists(),name
        try:
            send(["assert-online 1","dispatch APPS","dispatch DETAIL 27","gateway-sync","gateway-sync","tap 206 318","tap 206 109","tap 265 329"])
            assert reconnect_commit.wait(5),"initial reconnect commit missing"
            stage("schedule-offline.png",["gateway-check","assert-online 0"]);offline.clear()
            stage("schedule-reconnected.png",["gateway-sync","gateway-sync","assert-online 1"])
            send(["tap 265 329","gateway-chat-sync","gateway-sync","quit"])
            stdout,stderr=native.communicate(timeout=15);assert native.returncode==0,stdout+stderr
            assert len(actions)==4 and actions[2]==actions[3] and len(receipts)==4,actions
            assert len(srv.gateway.personal.automations.list()["rules"])==2
        finally:
            offline.clear();reconnect_mode.clear()
            if native.poll() is None:native.kill();native.communicate(timeout=5)
        print("PASS native 412 reminder: lost receipt + transport reconnect + exact request replay, one new durable rule")
        # A free-form plan can execute a real quick reminder before losing
        # the response. The watch must not misreport model failure or replay it.
        plan=root/"lost-plan.txt";plan.write_text('assert-online 1\ngateway-chat "remind me in 1 min to voice-link fixture"\ngateway-chat-sync\ngateway-sync\nassert-chat-last 2 "Plan outcome unconfirmed; check Tasks or schedules"\nsnapshot plan-unconfirmed.png\nquit\n')
        lost=subprocess.run([str(host),"--panel-pixels","--gateway",f"http://127.0.0.1:{srv.server_address[1]}","--script",str(plan)],cwd=root,env=env,capture_output=True,text=True,timeout=35)
        assert lost.returncode==0,lost.stdout+lost.stderr
        assert len(plan_receipts)==1 and len([r for r in srv.gateway.personal.reminders.list() if r["title"]=="voice-link fixture"])==1
        if out:
            import shutil
            shutil.copyfile(root/"plan-unconfirmed.png",out/"plan-unconfirmed.png")
        print("PASS native 412 chat: actual quick reminder committed before lost response, explicit unconfirmed notice without replay")
        # Real localhost connection loss. Only the opted-in opaque cue survives the
        # ordinary epoch-scoped service data wipe. Clock progression is native simulated
        # elapsed time, not a claim about an asleep physical watch.
        srv.gateway.personal.reminders.put("offline","Private offline title",int(time.time())+15,True)
        native=subprocess.Popen([str(host),"--gateway",f"http://127.0.0.1:{srv.server_address[1]}","--interactive"],cwd=root,env=env,stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
        try:
            ready=root/"offline-ready.png"
            native.stdin.write("gateway-sync\nassert-online 1\nassert-offline-cues 1\nsnapshot "+str(ready)+"\n")
            native.stdin.flush();deadline=time.monotonic()+8
            while not ready.exists() and native.poll() is None and time.monotonic()<deadline:time.sleep(.05)
            assert ready.exists(),"native offline cue prefetch not observed"
            srv.shutdown();t.join(3);srv.server_close();server_stopped=True
            time.sleep(.7)
            stdout,stderr=native.communicate("gateway-check\nassert-online 0\nassert-notifications 0\nassert-offline-cues 1\nwait 18000\nassert-offline-alert 1\nsnapshot "+str(root/"offline-cue.png")+"\ntap 233 315\nassert-offline-alert 0\nquit\n",timeout=20)
            assert native.returncode==0,stdout+stderr
            assert (root/"offline-cue.png").is_file()
            if out:
                import shutil
                shutil.copyfile(root/"offline-cue.png",out/"offline-cue.png")
            print("PASS actual native HTTP prefetch + observed connection loss + generic offline cue + touch dismissal")
        finally:
            if native.poll() is None:native.kill();native.communicate(timeout=5)
    finally:
        if not server_stopped:srv.shutdown();t.join(3);srv.server_close()

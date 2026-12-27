"""Actual native notification inbox with owner-scheduled reminder and persistent read receipt."""
import os,sys,time,threading,tempfile,subprocess,secrets
from pathlib import Path
root=Path(__file__).resolve().parents[1];sys.path.insert(0,str(root))
from gateway.rio_gateway import serve
host=Path(sys.argv[1]).resolve()
out=Path(sys.argv[2]).resolve() if len(sys.argv)>2 else None
with tempfile.TemporaryDirectory() as tmp:
    root=Path(tmp);token=secrets.token_urlsafe(32);srv=serve(root/"work",token,port=0)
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

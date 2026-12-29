"""Run a real file hash on the local gateway and verify its native notification."""
import os,sys,time,threading,tempfile,subprocess,secrets,hashlib
from pathlib import Path
root=Path(__file__).resolve().parents[1];sys.path.insert(0,str(root))
from gateway.rio_gateway import serve
host=Path(sys.argv[1]).resolve()
out=Path(sys.argv[2]).resolve() if len(sys.argv)>2 else None
with tempfile.TemporaryDirectory() as tmp:
    root=Path(tmp);token=secrets.token_urlsafe(32);srv=serve(root/"work",token,port=0)
    t=threading.Thread(target=srv.serve_forever,daemon=True);t.start()
    try:
        g=srv.gateway
        data=b"real gateway task notification verification"
        (g.inbox/"build.txt").write_bytes(data)
        tid=g.submit({"request_id":"native-task-result","kind":"hash","name":"build.txt","steps":1})["task_id"]
        for _ in range(100):
            if g.task_record(tid)["state"]=="completed":break
            time.sleep(.05)
        assert g.task_record(tid)["state"]=="completed"
        meta,raw=g.attachment(tid,tid)
        assert raw==f"{hashlib.sha256(data).hexdigest()}  build.txt\n".encode()
        notice=g.personal.reminders.notices()[0]
        assert notice["title"]=="Completed: Hash build.txt" and not notice["read"]
        lines=["assert-online 1","assert-notice-wake 0","assert-unread 1","dispatch DETAIL 10","assert-unread 1","snapshot "+str(root/"task-alert.png"),"tap 317 307","gateway-sync","gateway-sync","assert-unread 0","quit"]
        script=root/"steps.txt";script.write_text("\n".join(lines)+"\n")
        env=dict(os.environ,RIO_GATEWAY_TOKEN=token,NO_PROXY="localhost,127.0.0.1",no_proxy="localhost,127.0.0.1")
        proc=subprocess.run([str(host),"--gateway",f"http://127.0.0.1:{srv.server_address[1]}","--script",str(script)],cwd=root,env=env,capture_output=True,text=True,timeout=25)
        assert proc.returncode==0,proc.stdout+proc.stderr
        assert g.personal.reminders.notices()[0]["read"]
        if out:
            out.mkdir(parents=True,exist_ok=True)
            import shutil
            shutil.copyfile(root/"task-alert.png",out/"task-alert.png")
        print("PASS native real file hash -> persistent Agent alert -> LVGL acknowledgement")
        # Connect first, then complete another real task. The historical
        # unread state must not trigger a wake; a fresh notice should do so once.
        proc=subprocess.Popen([str(host),"--panel-pixels","--gateway",f"http://127.0.0.1:{srv.server_address[1]}","--interactive"],cwd=root,env=env,stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
        def barrier(name,commands):
            marker=root/name
            proc.stdin.write("\n".join(commands+["snapshot "+str(marker)])+"\n");proc.stdin.flush()
            deadline=time.monotonic()+10
            while not marker.exists() and proc.poll() is None and time.monotonic()<deadline:time.sleep(.025)
            assert marker.exists(),proc.stderr.read() if proc.poll() is not None else name
        def complete(name):
            (g.inbox/name).write_text("authorized isolated fixture",encoding="utf-8")
            new=g.submit({"request_id":"wake-"+name,"kind":"hash","name":name,"steps":1})["task_id"]
            end=time.monotonic()+5
            while g.task_record(new)["state"]!="completed" and time.monotonic()<end:time.sleep(.05)
            assert g.task_record(new)["state"]=="completed"
        try:
            barrier("wake-ready.png",["assert-online 1","gateway-sync","assert-unread 0","assert-notice-wake 0"])
            complete("new-task.txt")
            barrier("wake-new-task.png",["gateway-sync","gateway-sync","assert-unread 1","assert-notice-wake 1","gateway-sync","assert-notice-wake 0"])
            barrier("wake-dnd-ready.png",["dispatch AGENT_SETTINGS","tap 206 312","tap 206 162","tap 206 294","assert-dnd 1","dispatch HOME"])
            complete("quiet-task.txt")
            barrier("wake-dnd.png",["gateway-sync","gateway-sync","assert-unread 2","assert-notice-wake 0"])
            stdout,stderr=proc.communicate("quit\n",timeout=10);assert proc.returncode==0,stdout+stderr
            if out:
                import shutil
                shutil.copyfile(root/"wake-new-task.png",out/"wake-new-task.png")
            print("PASS actual fresh local task completion triggers one native wake; replay/DND suppressed")
        finally:
            if proc.poll() is None:proc.kill();proc.communicate(timeout=5)

    finally:
        srv.shutdown();t.join(3);srv.server_close()

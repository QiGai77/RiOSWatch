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
        lines=["assert-online 1","assert-unread 1","dispatch DETAIL 10","assert-unread 1","snapshot "+str(root/"task-alert.png"),"tap 317 307","gateway-sync","gateway-sync","assert-unread 0","quit"]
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
    finally:
        srv.shutdown();t.join(3);srv.server_close()

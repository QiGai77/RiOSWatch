"""Real subprocess -> scoped CLI -> gateway -> native LVGL notice and read receipt."""
import json,os,secrets,subprocess,sys,tempfile,threading,time
from pathlib import Path
from unittest.mock import patch
repo=Path(__file__).resolve().parents[1];sys.path.insert(0,str(repo))
from gateway.rio_gateway import serve

host=Path(sys.argv[1]).resolve()
out=Path(sys.argv[2]).resolve() if len(sys.argv)>2 else None
with tempfile.TemporaryDirectory() as tmp:
    work=Path(tmp);owner=secrets.token_urlsafe(32);scoped=secrets.token_urlsafe(32)
    with patch.dict(os.environ,{"RIO_AGENT_NOTIFY_TOKENS":json.dumps({"local":scoped})}):
        srv=serve(work/"work",owner,port=0)
    thread=threading.Thread(target=srv.serve_forever,daemon=True);thread.start()
    try:
        # Real, harmless subprocess. Notify only its known exit status; not its logs.
        result=subprocess.run([sys.executable,"-c","import hashlib; assert hashlib.sha256(b'RiOS').digest()"],check=False,timeout=5)
        assert result.returncode==0
        event={"event_id":"local-build-result","created_at":int(time.time()),"title":"Local verification passed","body":"Process exited with code 0"}
        proc=subprocess.run([sys.executable,"-m","gateway.agent_notify_cli","local","--port",str(srv.server_port)],
            cwd=repo,input=json.dumps(event),text=True,env=dict(os.environ,RIO_AGENT_NOTIFY_TOKEN=scoped),
            capture_output=True,timeout=10)
        assert proc.returncode==0,proc.stderr
        receipt=json.loads(proc.stdout)
        assert receipt["ok"] and not receipt["duplicate"]
        lines=["assert-online 1","assert-unread 1","dispatch DETAIL 10","assert-unread 1",
               "snapshot "+str(work/"external-agent-native.png"),"tap 317 307",
               "gateway-sync","gateway-sync","assert-unread 0","quit"]
        script=work/"steps.txt";script.write_text("\n".join(lines)+"\n")
        env=dict(os.environ,RIO_GATEWAY_TOKEN=owner,NO_PROXY="localhost,127.0.0.1",no_proxy="localhost,127.0.0.1")
        proc=subprocess.run([str(host),"--gateway",f"http://127.0.0.1:{srv.server_port}","--script",str(script)],
            cwd=work,env=env,capture_output=True,text=True,timeout=25)
        assert proc.returncode==0,proc.stdout+proc.stderr
        rows=srv.gateway.personal.reminders.notices()
        assert len(rows)==1 and rows[0]["id"]==receipt["id"] and rows[0]["read"]
        if out:
            out.mkdir(parents=True,exist_ok=True)
            import shutil
            shutil.copyfile(work/"external-agent-native.png",out/"external-agent-native.png")
        print("PASS actual subprocess exit -> scoped CLI -> durable notice -> native LVGL acknowledgement")
    finally:
        srv.shutdown();thread.join(3);srv.server_close()

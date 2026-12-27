"""Full LVGL host -> actual HTTP -> real Pi SDK fixture -> exact owner approval.

Set RIO_EVIDENCE_DIR to retain native screenshots. No live model, device or
connector credential is used. Missing Node dependency is a clear failure.
"""
import hashlib
import json
import os
from pathlib import Path
import secrets
import shutil
import subprocess
import sys
import tempfile
import threading
import time
import urllib.request

ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT))
from gateway.rio_gateway import serve
from gateway.pi_bridge import PiPlanProvider, SidecarRPC

host=Path(sys.argv[1]).resolve()
pi_root=ROOT/"gateway/pi_agent"
runner=pi_root/"src/rpc.mjs"
node=shutil.which("node")
if not node or not (pi_root/"node_modules/@earendil-works/pi-durable").is_dir():
    raise SystemExit("Install pinned Pi Node dependencies before integration test")
with tempfile.TemporaryDirectory(prefix="rios-pi-native-") as tmp:
    root=Path(tmp)
    token=secrets.token_urlsafe(32)
    rpc=SidecarRPC([node,str(runner)],env={"PATH":os.environ["PATH"],"RIO_PI_STORAGE":str(root/"pi"),
                    "RIO_PI_FIXTURE":"1"},cwd=pi_root)
    pi=PiPlanProvider(rpc,model_provider="fixture")
    server=serve(root/"workspace",token,port=0,planner_provider=pi,step_delay=.02)
    worker=threading.Thread(target=server.serve_forever,daemon=True);worker.start()
    endpoint=f"http://127.0.0.1:{server.server_address[1]}"
    g=server.gateway
    (g.inbox/"report.txt").write_text("native Pi owner-reviewed fixture",encoding="utf-8")
    (g.inbox/"rejected.txt").write_text("must never be processed",encoding="utf-8")
    def run(lines,name):
        script=root/(name+".txt");script.write_text("\n".join(lines)+"\nquit\n")
        env=dict(os.environ,RIO_GATEWAY_TOKEN=token)
        p=subprocess.run([str(host),"--gateway",endpoint,"--script",str(script)],env=env,
                         cwd=root,capture_output=True,text=True,timeout=45)
        if p.returncode:raise AssertionError(p.stdout+"\n"+p.stderr)
        assert token not in p.stdout+p.stderr
    def snap():
        req=urllib.request.Request(endpoint+"/v1/snapshot",headers={"Authorization":"Bearer "+token})
        with urllib.request.urlopen(req,timeout=4) as response:return json.load(response)
    def until(fn,timeout=10):
        end=time.monotonic()+timeout
        while time.monotonic()<end:
            v=fn()
            if v:return v
            time.sleep(.05)
        raise AssertionError("Timeout")
    try:
        run(["assert-online 1","tap 233 180","assert-page TYPE",'chat-type "hello Pi Durable"',"chat-send","gateway-chat-sync",
             'assert-chat-last 1 "RIO fixture: hello Pi Durable"',"snapshot pi-native-chat.png"],"chat")
        assert not snap()["tasks"]
        run(["assert-online 1",'gateway-chat "hash report.txt"',"gateway-chat-sync","gateway-sync",
             "assert-approval 1","dispatch TASKS","dispatch APPROVAL_VIEW 1","assert-page APPROVAL_DETAIL",
             "snapshot pi-native-approval.png"],"review")
        assert snap()["proposal"]["params"]=={"name":"report.txt"}
        assert not snap()["tasks"],"Pi review must not execute"
        run(["assert-online 1","assert-approval 1","dispatch TASKS","dispatch APPROVAL_VIEW 1",
             "dispatch APPROVE 1","gateway-sync","gateway-sync","assert-approval 0"],"approve")
        task=until(lambda:next((t for t in snap()["tasks"] if t["state"]=="completed"),None))
        meta,raw=g.attachment(task["id"],task["id"])
        expected=hashlib.sha256((g.inbox/"report.txt").read_bytes()).hexdigest().encode()
        assert expected in raw and hashlib.sha256(raw).hexdigest()==meta["sha256"]
        until(lambda:not pi.turns)
        run(["assert-online 1",'gateway-chat "hash rejected.txt"',"gateway-chat-sync","gateway-sync",
             "assert-approval 2","dispatch TASKS","dispatch APPROVAL_VIEW 2","dispatch REJECT 2",
             "gateway-sync","gateway-sync","assert-approval 0"],"reject")
        assert len(snap()["tasks"])==1
        until(lambda:not pi.turns)
        (g.inbox/"second.txt").write_text("second native fixture",encoding="utf-8")
        run(["assert-online 1",'gateway-chat "hash report.txt then hash second.txt"',"gateway-chat-sync","gateway-sync",
             "assert-approval 3","dispatch TASKS","dispatch APPROVAL_VIEW 3","dispatch APPROVE 3"],"multi-first")
        second=until(lambda:(p if (p:=snap()["proposal"]) and p["id"]==4 else None))
        assert second["params"]=={"name":"second.txt"}
        assert len(snap()["tasks"])==2
        run(["assert-online 1","assert-approval 4","dispatch TASKS","dispatch APPROVAL_VIEW 4",
             "snapshot pi-native-second-approval.png","dispatch APPROVE 4","gateway-sync"],"multi-second")
        until(lambda:len(snap()["tasks"])==3 and all(t["state"]=="completed" for t in snap()["tasks"]))
        until(lambda:not pi.turns)
        final=next(t for t in snap()["tasks"] if t["id"]==3)
        meta,raw=g.attachment(final["id"],final["id"])
        assert hashlib.sha256((g.inbox/"second.txt").read_bytes()).hexdigest().encode() in raw
        assert hashlib.sha256(raw).hexdigest()==meta["sha256"]
        for name in ("pi-native-chat.png","pi-native-approval.png","pi-native-second-approval.png"):
            image=root/name
            assert image.stat().st_size>1000
            if os.getenv("RIO_EVIDENCE_DIR"):
                evidence=Path(os.environ["RIO_EVIDENCE_DIR"]);evidence.mkdir(parents=True,exist_ok=True)
                shutil.copyfile(image,evidence/name)
        print("PASS actual native LVGL typed chat -> real Pi Durable 1.12.0 fixture; exact approval produces SHA-256 artifact, rejection produces no task; both sequential owner-reviewed steps complete.")
    finally:
        server.shutdown();worker.join(timeout=2);pi.close();server.server_close()

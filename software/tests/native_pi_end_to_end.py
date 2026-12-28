"""Actual LVGL watch -> authenticated gateway -> pinned Pi Durable SDK -> real local tasks.
Faux model replies and any external device data are explicitly simulated; no paid credentials.
"""
import hashlib,json,os,secrets,shutil,subprocess,sys,tempfile,threading,time,urllib.request,urllib.error
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1];sys.path.insert(0,str(ROOT))
from gateway.rio_gateway import serve,Provider
from gateway.pi_bridge import SidecarRPC,PiPlanProvider
from services.document_preview.gateway_routes import install
HOST=Path(sys.argv[1]).resolve();ASSET=Path(sys.argv[2]).resolve();OUT=Path(sys.argv[3]).resolve();OUT.mkdir(parents=True,exist_ok=True)
PI=ROOT/"gateway"/"pi_agent"
if not shutil.which("node") or not (PI/"node_modules/@earendil-works/pi-durable").exists():
    raise SystemExit("Pi SDK dependencies not installed")
with tempfile.TemporaryDirectory(prefix="rios-native-pi-") as tmp:
    root=Path(tmp);token=secrets.token_urlsafe(32)
    rpc=SidecarRPC([shutil.which("node"),str(PI/"src/rpc.mjs")],env={"PATH":os.environ["PATH"],"RIO_PI_STORAGE":str(root/"pi"),"RIO_PI_FIXTURE":"1"},cwd=PI)
    provider=PiPlanProvider(rpc,model_provider="fixture")
    server=serve(root/"gateway",token,0,provider=Provider(),planner_provider=provider,step_delay=.03)
    install(server);thread=threading.Thread(target=server.serve_forever,daemon=True);thread.start()
    endpoint=f"http://127.0.0.1:{server.server_address[1]}";epoch=server.gateway.epoch
    for name,data in [("report.txt",b"Native Pi first task\n"),("other.txt",b"Native Pi second task\n"),("cancel.txt",b"Disallowed task test\n")]:
        (server.gateway.inbox/name).write_bytes(data)
    def req(path,body=None):
        headers={"Authorization":"Bearer "+token,"X-RIO-Session":str(epoch)}
        if body is not None:headers["Content-Type"]="application/json"
        raw=None if body is None else json.dumps(body).encode()
        with urllib.request.urlopen(urllib.request.Request(endpoint+path,headers=headers,data=raw),timeout=15) as r:
            b=r.read();return json.loads(b) if r.headers["Content-Type"].startswith("application/json") else b
    def until(fn,desc,timeout=20):
        end=time.monotonic()+timeout
        while time.monotonic()<end:
            result=fn()
            if result:return result
            time.sleep(.06)
        raise AssertionError(desc)
    def watch(name,lines):
        p=root/(name+".txt");p.write_text("\n".join(lines+["quit"])+"\n")
        r=subprocess.run([str(HOST),"--svg-assets",str(ASSET),"--gateway",endpoint,"--script",str(p)],env=dict(os.environ,RIO_GATEWAY_TOKEN=token),cwd=OUT,capture_output=True,text=True,timeout=60)
        if r.returncode:raise AssertionError(name+"\n"+r.stdout+"\n"+r.stderr)
        print("PASS",name,flush=True)
    def pending():
        p=req("/v1/snapshot").get("proposal")
        return p if p and p.get("state")=="pending" else None
    def task_title(title):
        return next((t for t in req("/v1/snapshot")["tasks"] if t["title"]==title and t["state"]=="completed"),None)
    try:
        watch("actual-pi-chat",["assert-online 1","tap 233 180","assert-page TYPE",'chat-type "hello"',"chat-send","gateway-chat-sync",'assert-chat-last 1 "RIO fixture: hello"',"snapshot pi-chat.png"])
        watch("first-review-from-native-pi",["assert-online 1","tap 233 180","assert-page TYPE",'chat-type "hash report.txt then hash other.txt"',"chat-send","gateway-chat-sync","gateway-sync","assert-approval 1","dispatch TASKS","dispatch APPROVAL_VIEW 1","assert-page APPROVAL_DETAIL","snapshot pi-first-review.png"])
        first=until(pending,"Pi did not produce first proposal");assert first["params"]=={"name":"report.txt"};assert not req("/v1/snapshot")["tasks"]
        watch("first-approve-touch",["assert-online 1","assert-approval 1","dispatch TASKS","dispatch APPROVAL_VIEW 1","tap 233 258","gateway-sync"])
        one=until(lambda:task_title("Hash report.txt"),"first real hash task");second=until(pending,"second Pi approval")
        assert second["id"]!=first["id"] and second["params"]=={"name":"other.txt"} and second["agent_step"]==2
        assert len(req("/v1/snapshot")["tasks"])==1
        watch("second-review-after-reconnect",["assert-online 1",f"assert-approval {second['id']}","dispatch TASKS",f"dispatch APPROVAL_VIEW {second['id']}","snapshot pi-second-review.png","tap 233 258","gateway-sync"])
        two=until(lambda:task_title("Hash other.txt"),"second real hash task")
        for task,name in [(one,"report.txt"),(two,"other.txt")]:
            snap=req("/v1/snapshot");a=next(a for a in snap["attachments"] if a["task_id"]==task["id"])
            raw=req(f'/v1/tasks/{task["id"]}/attachments/{a["id"]}')
            assert hashlib.sha256(raw).hexdigest()==a["sha256"]
            assert hashlib.sha256((server.gateway.inbox/name).read_bytes()).hexdigest().encode() in raw
        watch("real-pi-artifact-preview",["assert-online 1","dispatch TASKS",f"dispatch SELECT_TASK {two['id']}",f"dispatch FILES {two['id']}",f"dispatch OPEN_ATTACHMENT {a['id']}","gateway-sync","gateway-sync","gateway-sync","gateway-sync","assert-doc document 0","snapshot pi-file.png"])
        until(lambda:not provider.turns,"Pi turn not released")
        watch("cancel-proposal-from-native",["assert-online 1","tap 233 180",'chat-type "hash cancel.txt"',"chat-send","gateway-chat-sync","gateway-sync","dispatch TASKS","dispatch APPROVAL_VIEW 3","assert-approval 3","tap 233 316","gateway-sync","gateway-sync","assert-approval 0"])
        assert not any("cancel.txt" in t["title"] for t in req("/v1/snapshot")["tasks"])
        until(lambda:not provider.turns,"reject settlement")
        # Two independent conversations park reviews in one native island.
        # Exactly the FIFO head is presented; the queued item is surfaced only
        # after a real touch rejects the first. No work is dispatched early.
        from concurrent.futures import ThreadPoolExecutor
        with ThreadPoolExecutor(max_workers=2) as pool:
            jobs=[pool.submit(req,"/v1/plan",{"request_id":f"parallel-{i}","session_epoch":epoch,
                                             "conversation_id":f"parallel-scope-{i}","message":f"hash {name}"})
                  for i,name in enumerate(("report.txt","other.txt"))]
            replies=[j.result() for j in jobs]
        assert sum(bool(r.get("proposal")) for r in replies)==1
        assert sum(bool(r.get("approval_queued")) for r in replies)==1
        visible=until(pending,"first parallel review")
        watch("first-parallel-review-rejected",["assert-online 1",f"assert-approval {visible['id']}","dispatch TASKS",
             f"dispatch APPROVAL_VIEW {visible['id']}","snapshot pi-parallel-first.png","tap 233 316","gateway-sync"])
        next_visible=until(pending,"second parallel review")
        assert next_visible["id"]>visible["id"]
        watch("queued-parallel-review-after-reconnect",["assert-online 1",f"assert-approval {next_visible['id']}","dispatch TASKS",
             f"dispatch APPROVAL_VIEW {next_visible['id']}","snapshot pi-parallel-second.png","tap 233 316","gateway-sync"])
        until(lambda:not provider.turns,"parallel settlement")
        assert not pending() and len(req("/v1/snapshot")["tasks"])==2
        print("PASS native FIFO: concurrent independent Pi reviews surfaced one at a time; both rejected by real touch without dispatch",flush=True)
        print("PASS real pinned Pi SDK: two independent approvals and actual hash output; second completed after watch reconnected; rejection did not dispatch; native document preview",flush=True)
    finally:
        server.shutdown();server.server_close();thread.join();provider.close()

"""Actual gateway -> paired companion -> independent operator approval -> verified artifact.
No PC desktop, phone, real DeepSeek API or user files. Native LVGL demo-frame test only.
"""
import hashlib
import json
import secrets
import subprocess
import sys
import tempfile
import threading
import time
import urllib.request
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT))
from gateway.rio_gateway import serve,Provider
from companion.client import CompanionClient
class PlanFixture:
    endpoint="injected-http-test"
    def choose(self,messages):return {"tool":"pc_capture_rios_frame","args":{}}

def request(base,path,token=None,body=None,epoch=None):
    headers={}
    if token:headers["Authorization"]="Bearer "+token
    if epoch is not None:headers["X-RIO-Session"]=str(epoch)
    data=None
    if body is not None:
        headers["Content-Type"]="application/json";data=json.dumps(body).encode()
    with urllib.request.urlopen(urllib.request.Request(base+path,headers=headers,data=data),timeout=5) as r:
        b=r.read();return json.loads(b) if r.headers["Content-Type"].startswith("application/json") else b
def wait_for(f,timeout=15):
    end=time.monotonic()+timeout
    while time.monotonic()<end:
        value=f()
        if value:return value
        time.sleep(.05)
    raise AssertionError("deadline exceeded")
def main():
    exe=Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="rio-companion-bridge-") as tmp:
        root=Path(tmp);inputs=root/"inputs";art=root/"artifacts";inputs.mkdir();art.mkdir()
        adminfile=root/"operator.token"
        proc=subprocess.Popen([sys.executable,"-B",str(ROOT/"companion/service.py"),"serve","--port","0","--admin-file",str(adminfile),"--allow-dir",str(inputs),"--frame-exe",str(exe),"--artifact-dir",str(art)],stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
        server=None;thread=None
        try:
            port=json.loads(proc.stdout.readline())["port"];admin=adminfile.read_text().strip();cp=f"http://127.0.0.1:{port}"
            code=request(cp,"/v1/operator/pair-code",admin,{})["pairing_code"]
            paired=CompanionClient.pair(port,code,"RiOS integration test")
            token=secrets.token_urlsafe(32)
            server=serve(root/"gateway",token,port=0,provider=Provider(),planner_provider=PlanFixture(),companion=paired)
            thread=threading.Thread(target=server.serve_forever,daemon=True);thread.start()
            base=f"http://127.0.0.1:{server.server_address[1]}"
            req=lambda path,body=None,epoch=None:request(base,path,token,body,epoch)
            epoch=req("/v1/snapshot")["session_epoch"]
            plan=req("/v1/plan",{"request_id":"plan1","session_epoch":epoch,"message":"Capture the RiOS demo window"})
            prop=plan["proposal"];assert prop["state"]=="pending";assert not list(art.iterdir())
            result=req(f"/v1/proposals/{prop['id']}/decision",{"request_id":"decision1","session_epoch":epoch,"digest":prop["digest"],"decision":"approve"})["proposal"]
            assert result["state"]=="awaiting_operator"
            task=result["task_id"];ref=result["companion_ref"]
            time.sleep(.6);assert not list(art.iterdir())
            def current():return next(t for t in req("/v1/snapshot")["tasks"] if t["id"]==task)
            assert current()["state"]=="queued"
            request(cp,f"/v1/operator/proposals/{ref['id']}/approve",admin,{"digest":ref["digest"]})
            wait_for(lambda:current()["state"]=="completed")
            attach=next(a for a in req("/v1/snapshot")["attachments"] if a["task_id"]==task)
            raw=req(f"/v1/tasks/{task}/attachments/{attach['id']}",epoch=epoch)
            assert raw.startswith(b"\x89PNG\r\n\x1a\n") and hashlib.sha256(raw).hexdigest()==attach["sha256"]
            assert len(list(art.iterdir()))==1
            again=req(f"/v1/proposals/{prop['id']}/decision",{"request_id":"decision1","session_epoch":epoch,"digest":prop["digest"],"decision":"approve"})["proposal"]
            assert again["task_id"]==task and len(list(art.iterdir()))==1
            print("PASS: genuine HTTP gateway/companion bridge; separate exact operator approval, native framebuffer artifact SHA and idempotency")
        finally:
            if server:server.shutdown();server.server_close()
            if thread:thread.join()
            proc.terminate()
            try:proc.wait(timeout=5)
            except subprocess.TimeoutExpired:proc.kill();proc.wait()
            proc.stdout.close();proc.stderr.close()
if __name__=="__main__":main()

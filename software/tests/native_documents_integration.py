"""Actual RiOS native LVGL host + real scoped localhost gateway + actual fixture documents."""
import hashlib,json,os,secrets,subprocess,sys,tempfile,threading,time,urllib.request,urllib.error
from pathlib import Path
import fitz
from PIL import Image
ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT))
from gateway.rio_gateway import serve,Provider
from services.document_preview.gateway_routes import install
host=Path(sys.argv[1]).resolve()
out=Path(sys.argv[2]).resolve() if len(sys.argv)>2 else ROOT/"document-output";out.mkdir(parents=True,exist_ok=True)
with tempfile.TemporaryDirectory(prefix="rios-doc-native-") as t:
    tmp=Path(t);authorized=tmp/"owner-selected";authorized.mkdir();(authorized/"folder").mkdir()
    (authorized/"folder"/"nested.txt").write_text("nested actual content",encoding="utf-8")
    (authorized/"b-note.txt").write_text("real authorized text",encoding="utf-8")
    pdf=fitz.open()
    for i in range(2):
        p=pdf.new_page(width=500,height=600);p.insert_text((45,90),f"Actual native PDF {i+1}",fontsize=25);p.draw_rect(fitz.Rect(80,120,420,350),fill=(0.2+0.5*i,0.4,0.8-0.5*i))
        # Unique corner markers verify the round display's 1x full-page fit.
        for rect,color in [((8,8,45,45),(1,0,0)),((455,8,492,45),(0,1,0)),((8,555,45,592),(0,0,1)),((455,555,492,592),(1,0,1))]:
            p.draw_rect(fitz.Rect(*rect),color=color,fill=color)
    pdf.save(authorized/"a-report-very-long-filename-for-watch.pdf");pdf.close()
    token=secrets.token_urlsafe(32);s=serve(tmp/"gateway-work",token,port=0,provider=Provider(),step_delay=.02)
    routes=install(s,authorized);slow_root=threading.Event();root_entered=threading.Event();root_release=threading.Event();handler=s.RequestHandlerClass;plans=[];plan_lock=threading.Lock()
    class DelayDocument(handler):
        def data(self):
            data=super().data()
            if self.path=="/v1/plan":
                with plan_lock:plans.append(data["message"])
            return data
        def route(self,method):
            if method=="GET" and self.path=="/v1/documents/root" and slow_root.is_set():
                root_entered.set();root_release.wait(8)
            return super().route(method)
    s.RequestHandlerClass=DelayDocument
    worker=threading.Thread(target=s.serve_forever,daemon=True);worker.start()
    base=f"http://127.0.0.1:{s.server_address[1]}";ep=s.gateway.epoch
    def req(path,data=None,auth=token,epoch=ep):
        h={"Authorization":"Bearer "+auth,"X-RIO-Session":str(epoch)}
        if data is not None:h["Content-Type"]="application/json"
        r=urllib.request.Request(base+path,data=None if data is None else json.dumps(data).encode(),headers=h)
        try:
            with urllib.request.urlopen(r,timeout=5) as res:
                raw=res.read();return res.status,json.loads(raw) if res.headers["Content-Type"].startswith("application/json") else raw,res.headers
        except urllib.error.HTTPError as e:return e.code,json.loads(e.read()),e.headers
    def run(lines,name,panel=False):
        script=tmp/(name+".txt");script.write_text("\n".join(lines)+"\nquit\n")
        proc=subprocess.run([str(host),*(["--panel-pixels"] if panel else []),"--gateway",base,"--script",str(script)],env=dict(os.environ,RIO_GATEWAY_TOKEN=token),cwd=out,text=True,capture_output=True,timeout=70)
        if proc.returncode:raise AssertionError(proc.stdout+"\n"+proc.stderr)
        assert token not in proc.stdout+proc.stderr
        print(proc.stdout)
    def sync(n=3):return ["gateway-sync"]*n
    try:
        assert req("/v1/documents/root",auth="bad")[0]==401
        assert req("/v1/documents/root",epoch=0)[0]==409
        _,root,_=req("/v1/documents/root");_,listing,_=req("/v1/documents/directory/"+root["root_id"]+"?page=0&limit=4")
        assert [e["name"] for e in listing["entries"]]==["folder","a-report-very-long-filename-for-watch.pdf","b-note.txt"]
        _,m,_=req("/v1/documents/open",{"node_id":listing["entries"][1]["id"],"request_id":"full-screen-test"})
        u=f"/v1/documents/resource/{m['task_id']}/{m['attachment_id']}/page?size=466&format=rgb565"
        code,raw,h=req(u);assert code==200 and len(raw)==466*466*2 and h["X-SHA256"]==hashlib.sha256(raw).hexdigest()
        assert req(u.replace("size=466","size=467"))[0]==400
        summary_path=f"/v1/documents/resource/{m['task_id']}/{m['attachment_id']}/summary"
        code,extract,_=req(summary_path);assert code==200 and extract["sha256"]==m["sha256"] and extract["handoff_recommended"] and extract["snippet"]
        assert req(summary_path,auth="bad")[0]==401
        run(["assert-online 1","dispatch APPS","dispatch DETAIL 19",*sync(),"assert-page DOCUMENTS","assert-doc directory 0","snapshot native-files.png",
             "tap 233 236",*sync(2),"assert-doc directory 0","snapshot native-nested.png","tap 232 429",*sync(2),"assert-doc directory 0",
             "turn 1","tap 233 236",*sync(4),"assert-doc document 0","snapshot native-pdf-page1.png",
             "tap 278 382",*sync(3),"assert-doc-summary 1","snapshot native-pdf-summary.png","tap 233 420","assert-doc-summary 0","assert-doc document 0",
             "turn 1",*sync(2),"assert-doc document 1","snapshot native-pdf-page2.png",
             "tap 175 382",*sync(2),"assert-doc document 1","snapshot native-pdf-zoom.png",
             "tap 233 210",*sync(3),"assert-doc-full 1 2","snapshot native-pdf-full.png",
             "turn -1",*sync(3),"assert-doc-full 1 1",
             "swipe 90 232 350 232 320",*sync(3),"assert-doc document 0",
             "swipe 350 232 90 232 320",*sync(3),"assert-doc document 1",
             "tap 232 232","tap 233 48",*sync(3),"assert-doc-full 0 1",
             "tap 290 426",*sync(3),"assert-doc-full 1 1",
             "tap 232 232","tap 233 48",*sync(3),"assert-doc-full 0 1",
             "tap 232 429","assert-doc directory 0","snapshot native-files-return.png"],"explorer")
        for name in ("native-files.png","native-nested.png","native-pdf-page1.png","native-pdf-summary.png","native-pdf-page2.png","native-pdf-zoom.png","native-pdf-full.png","native-files-return.png"):
            with Image.open(out/name) as im:assert im.size==(466,466)
        assert hashlib.sha256((out/"native-pdf-page1.png").read_bytes()).digest()!=hashlib.sha256((out/"native-pdf-page2.png").read_bytes()).digest()
        # Long title is single-line: native framebuffer has a clear black gap
        # between ellipsized filename and page/zoom metadata.
        with Image.open(out/"native-pdf-page1.png").convert("RGB") as frame:
            assert frame.crop((104,47,362,75)).getbbox() is not None,"filename disappeared"
            assert frame.crop((104,77,362,82)).getbbox() is None,"long filename overlaps metadata"
            assert frame.crop((104,82,362,97)).getbbox() is not None,"page/zoom metadata disappeared"
            assert frame.crop((104,98,362,102)).getbbox() is None,"page metadata overlaps preview"

        # Waveshare has no rotary crown: real physical gestures/coordinates
        # must navigate the same file and retain all corners at full 1x.
        run(["assert-online 1","dispatch APPS","dispatch DETAIL 19",*sync(),"assert-doc directory 0",
             "swipe 320 211 90 211 320","tap 206 210",*sync(4),"assert-doc document 0",
             "tap 256 377",*sync(3),"assert-doc-full 1 1","snapshot panel-pdf-full-fit.png",
             "tap 206 206","tap 206 338",*sync(3),"assert-doc-full 1 2","snapshot panel-pdf-full-zoom.png",
             "swipe 320 206 90 206 320",*sync(3),"assert-doc-full 1 2"],"panel-full-fit",panel=True)
        with Image.open(out/"panel-pdf-full-fit.png").convert("RGB") as frame:
            assert frame.size==(412,412)
            pixels=list(frame.getdata())
            for marker in [(255,0,0),(0,255,0),(0,0,255),(255,0,255)]:
                assert sum(all(abs(a-b)<=8 for a,b in zip(pixel,marker)) for pixel in pixels)>=25,("full page corner clipped",marker)

        # A real document route can be slow. The actual native 412 simulator
        # must still send a separately scoped Stop while its file view waits.
        s.gateway.delay=.35;code,working,_=req("/v1/tasks",{"kind":"generate","name":"slow-doc-task.txt","steps":20,"request_id":"slow-doc-control"});assert code==201
        working_id=working["task_id"];deadline=time.monotonic()+2
        while s.gateway.task_record(working_id)["state"]!="running" and time.monotonic()<deadline:time.sleep(.02)
        assert s.gateway.task_record(working_id)["state"]=="running"
        slow_root.set();proc=subprocess.Popen([str(host),"--panel-pixels","--gateway",base,"--interactive"],env=dict(os.environ,RIO_GATEWAY_TOKEN=token),cwd=out,text=True,stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.PIPE)
        try:
            proc.stdin.write(f"assert-online 1\nassert-task-state {working_id} RUNNING\ndispatch APPS\ndispatch DETAIL 19\n");proc.stdin.flush()
            assert root_entered.wait(5),"native document HTTP not entered"
            proc.stdin.write(f"dispatch BACK\ndispatch TASKS\ndispatch SELECT_TASK {working_id}\ndispatch STOP {working_id}\n");proc.stdin.flush()
            deadline=time.monotonic()+1.6
            while s.gateway.task_record(working_id)["state"]!="cancelled" and time.monotonic()<deadline:time.sleep(.025)
            assert s.gateway.task_record(working_id)["state"]=="cancelled","slow document blocked real task Stop"
            # Chat shares the document worker, but stopping a locally
            # queued (never sent) request must free the slot for a new chat.
            queued=out/"native-doc-chat-queued.png";queued.unlink(missing_ok=True)
            proc.stdin.write('gateway-chat "remind me in 1 min to cancelled queued fixture"\ndispatch STOP\ngateway-chat "remind me in 1 min to fresh queued fixture"\nsnapshot '+queued.name+'\n');proc.stdin.flush()
            deadline=time.monotonic()+3
            while not queued.exists() and proc.poll() is None and time.monotonic()<deadline:time.sleep(.025)
            assert queued.exists(),"native queued chat barrier"
            with plan_lock:assert not plans,plans
            assert not root_release.is_set();root_release.set();stdout,stderr=proc.communicate(f"gateway-chat-sync\ngateway-sync\ngateway-sync\nassert-task-state {working_id} CANCELLED\nassert-page TASKS\nquit\n",timeout=15)
            assert proc.returncode==0,stdout+stderr
            with plan_lock:assert plans==["remind me in 1 min to fresh queued fixture"],plans
            titles=[row["title"] for row in s.gateway.personal.reminders.list()]
            assert titles.count("fresh queued fixture")==1 and "cancelled queued fixture" not in titles,titles
            print("PASS real slow document request did not delay actual native task Stop; cancelled queued chat freed slot, fresh chat committed exactly once")
        finally:
            root_release.set();slow_root.clear();s.gateway.delay=.02
            if proc.poll() is None:proc.kill();proc.communicate()
        # Resource browsing explicitly disabled; task attachment preview remains available.
        with routes.lock:routes.explorer=None
        assert req("/v1/documents/root")[0]==503
        (tmp/"gateway-work"/"inbox"/"source.txt").write_text("real source for SHA report",encoding="utf-8")
        code,task,_=req("/v1/tasks",{"kind":"hash","name":"source.txt","steps":1,"request_id":"attachment-test"});assert code==201
        tid=task["task_id"];deadline=time.monotonic()+3
        while time.monotonic()<deadline:
            _,snap,_=req("/v1/snapshot")
            files=[a for a in snap["attachments"] if a["task_id"]==tid]
            if files:break
            time.sleep(.05)
        assert files;aid=files[0]["id"]
        assert req(f"/v1/documents/task/{tid+100}/{aid}/manifest")[0]==404
        run(["assert-online 1","dispatch TASKS",f"dispatch SELECT_TASK {tid}",f"dispatch FILES {tid}",f"dispatch OPEN_ATTACHMENT {aid}",*sync(4),"assert-page DOCUMENTS","assert-doc document 0","snapshot native-task-document.png","tap 278 382",*sync(3),"assert-doc-summary 1","snapshot native-task-summary.png","tap 233 420","assert-doc-summary 0","assert-doc document 0"],"attachment")
        # A real attachment can disappear/change after the first valid page.
        # A rejected summary must not resurrect the previously cached page.
        barrier=out/"panel-integrity-before.png";barrier.unlink(missing_ok=True)
        proc=subprocess.Popen([str(host),"--panel-pixels","--gateway",base,"--interactive"],env=dict(os.environ,RIO_GATEWAY_TOKEN=token),cwd=out,text=True,stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.PIPE)
        def send(lines):
            proc.stdin.write("\n".join(lines)+"\n");proc.stdin.flush()
        try:
            send(["assert-online 1","dispatch TASKS",f"dispatch SELECT_TASK {tid}",f"dispatch FILES {tid}",f"dispatch OPEN_ATTACHMENT {aid}",*sync(4),"assert-doc document 0",f"snapshot {barrier.name}"])
            deadline=time.monotonic()+15
            while not barrier.exists() and proc.poll() is None and time.monotonic()<deadline:time.sleep(.05)
            assert barrier.exists(),"initial preview did not render"
            # Only synthetic fixture output is changed, never a user's file.
            attached=s.gateway.run/str(tid)/files[0]["name"]
            attached.write_text("changed after verified preview",encoding="utf-8")
            assert req(f"/v1/documents/task/{tid}/{aid}/summary")[0]==409
            send(["tap 246 338",*sync(3),"snapshot panel-integrity-summary-failed.png","tap 206 371",*sync(3),"assert-doc-summary 0","snapshot panel-integrity-after.png","assert-doc-unready","quit"])
            stdout,stderr=proc.communicate(timeout=35);assert proc.returncode==0,stdout+stderr
        finally:
            if proc.poll() is None:proc.kill();proc.communicate()
        print("native Files root/nested/PDF pages/zoom and real task-text attachment PASS")
    finally:
        s.shutdown();s.server_close();worker.join()

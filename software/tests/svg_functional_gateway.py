"""Native source skin through real LVGL, persisted settings and local authenticated gateway.
Provider is a deterministic test fixture, not an external model account.
"""
import hashlib, json, os, secrets, subprocess, sys, tempfile, threading, time
import urllib.request
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
sys.path[:0]=[str(ROOT),str(ROOT/"gateway")]
from rio_gateway import serve, Provider
from watch_profile import load_preferences
from services.document_preview.gateway_routes import install
host=Path(sys.argv[1]).resolve()
assets=Path(sys.argv[2]).resolve()
evidence=Path(sys.argv[3]).resolve();evidence.mkdir(parents=True,exist_ok=True)
class Fixture:
    endpoint="local-test"
    def choose(self,messages):
        return {"tool":"gateway_hash","args":{"name":"approved-live.txt"}}
with tempfile.TemporaryDirectory(prefix="rios-svg-live-") as tmp:
    root=Path(tmp); token=secrets.token_urlsafe(32)
    server=serve(root/"work",token,port=0,step_delay=.6,provider=Provider(),planner_provider=Fixture())
    install(server)
    (root/"work"/"inbox"/"approved-live.txt").write_text("RiOS live verified source\n",encoding="utf-8")
    worker=threading.Thread(target=server.serve_forever,daemon=True); worker.start()
    endpoint=f"http://127.0.0.1:{server.server_address[1]}"
    def req(path,data=None,epoch=None):
        h={"Authorization":"Bearer "+token}
        if epoch is not None:h["X-RIO-Session"]=str(epoch)
        if data is not None:h["Content-Type"]="application/json"
        with urllib.request.urlopen(urllib.request.Request(endpoint+path,headers=h,data=None if data is None else json.dumps(data).encode()),timeout=4) as r:
            b=r.read(); return json.loads(b) if r.headers["Content-Type"].startswith("application/json") else b
    def run(name,lines,online=True,settings=False):
        script=root/(name+".txt");script.write_text("\n".join(lines+["quit"])+"\n")
        cmd=[str(host),"--svg-assets",str(assets),"--script",str(script)]
        if online:cmd += ["--gateway",endpoint]
        if settings:cmd+=["--settings",str(root/"settings")]
        r=subprocess.run(cmd,env=dict(os.environ,RIO_GATEWAY_TOKEN=token),cwd=evidence,capture_output=True,text=True,timeout=40)
        if r.returncode:raise AssertionError(name+"\n"+r.stdout+"\n"+r.stderr)
        print("PASS",name,flush=True)
    def wait(id,target):
        until=time.monotonic()+20
        while time.monotonic()<until:
            t=next(x for x in req("/v1/snapshot")["tasks"] if x["id"]==id)
            if t["state"]==target:return t
            time.sleep(.1)
        raise AssertionError(t)
    try:
        run("native-local-controls",["dispatch DETAIL 4","tap 323 416","assert-timer 360","tap 233 416","wait 1100","assert-timer 359","tap 233 416","snapshot timer.png","dispatch DETAIL 5","tap 265 315","wait 1100","tap 198 315","assert-stopwatch-laps 1","tap 265 315","snapshot stopwatch.png","dispatch DETAIL 3","tap 331 362","tap 233 360","assert-alarm-minutes 425","assert-alarm-enabled 1","snapshot alarm.png","dispatch ONBOARDING","dispatch ONBOARDING_PREF 341","dispatch ONBOARDING_DONE","assert-profile 1 1 1 1 1"],online=False,settings=True)
        run("profile-and-alarm-restart",["assert-profile 1 1 1 1 1","assert-alarm-minutes 425","assert-alarm-enabled 1"],online=False,settings=True)
        run("profile-gateway-sync",["assert-online 1","gateway-chat-sync","gateway-sync","snapshot home.png"],settings=True)
        prefs=load_preferences(server.gateway.profile_dir);assert prefs["name"]=="Qi Gai",prefs
        print("PASS local preference successfully synced to persistent gateway",flush=True)
        run("native-task-approve",["assert-online 1","tap 233 180","assert-page TYPE",'chat-type "Hash approved-live.txt"',"chat-send","gateway-chat-sync","gateway-sync","assert-approval 1","dispatch TASKS","dispatch APPROVAL_VIEW 1","assert-page APPROVAL_DETAIL","snapshot approval.png","tap 233 258","gateway-sync","gateway-sync","assert-approval 0"])
        t=next(x for x in req("/v1/snapshot")["tasks"] if x["title"]=="Hash approved-live.txt");wait(t["id"],"completed")
        snap=req("/v1/snapshot");a=next(x for x in snap["attachments"] if x["task_id"]==t["id"])
        raw=req(f'/v1/tasks/{t["id"]}/attachments/{a["id"]}',epoch=snap["session_epoch"])
        assert hashlib.sha256(raw).hexdigest()==a["sha256"]
        run("reconnect-and-open-task",["assert-online 1",f"assert-task-state {t['id']} DONE","dispatch TASKS","snapshot tasks.png",f"dispatch SELECT_TASK {t['id']}","snapshot result.png",f"dispatch FILES {t['id']}",f"dispatch OPEN_ATTACHMENT {a['id']}","gateway-sync","gateway-sync","gateway-sync","gateway-sync","assert-doc document 0","snapshot file.png"])
        b=req("/v1/tasks",{"name":"cancel-live.txt","kind":"generate","steps":20,"request_id":"live-cancel"},epoch=snap["session_epoch"])["task_id"]
        run("second-task-stop",["assert-online 1","dispatch TASKS",f"dispatch SELECT_TASK {b}","snapshot running.png","minus","gateway-sync","gateway-sync",f"assert-task-state {b} CANCELLED"])
        wait(b,"cancelled");time.sleep(.8);assert not any(x["task_id"]==b for x in req("/v1/snapshot")["attachments"])
        run("native-quiet-hours",["assert-online 1","dispatch AGENT_SETTINGS","tap 233 353","tap 233 184","tap 233 145","tap 150 217","tap 233 271","gateway-chat-sync","gateway-sync","snapshot quiet.png"])
        q=server.gateway.personal.reminders.quiet();assert q["enabled"],q
        run("native-daily-schedule",["assert-online 1","dispatch AGENT_SETTINGS","tap 233 353","tap 150 353","tap 233 365","tap 310 372","gateway-chat-sync","gateway-sync","snapshot schedule.png"])
        rules=server.gateway.personal.automations.list()["rules"];assert any(r["title"]=="Daily reminder" for r in rules),rules
        print("PASS native daily reminder and quiet hours saved at gateway",flush=True)
        run("native-weekday-schedule",["assert-online 1","dispatch AGENT_SETTINGS","tap 233 353","tap 150 353","tap 233 365","tap 326 295","tap 373 295","tap 310 372","gateway-chat-sync","gateway-sync","snapshot weekday-schedule.png"])
        weekly=[r for r in server.gateway.personal.automations.list()["rules"] if r["config"].get("interval_s")==604800];assert len(weekly)==5,weekly
        assert {r["title"].rsplit(" · ",1)[-1] for r in weekly}=={"Mon","Tue","Wed","Thu","Fri"}
        print("PASS selected native weekdays created five real weekly reminder rules",flush=True)
    finally:
        server.shutdown();server.server_close();worker.join()
    # Fresh gateway object loads the actual persisted SQLite and preference file.
    restarted=serve(root/"work",token,port=0,step_delay=.6,provider=Provider(),planner_provider=Fixture())
    try:
        assert restarted.gateway.planner.watch_preferences==prefs
        assert restarted.gateway.personal.reminders.quiet()["enabled"]
        assert any(r["title"]=="Daily reminder" for r in restarted.gateway.personal.automations.list()["rules"])
        print("PASS gateway restart restored profile, quiet hours and daily schedule",flush=True)
    finally:
        restarted.server_close()

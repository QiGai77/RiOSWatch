"""Native LVGL receives only owner-authorized, matched synthetic phone notices."""
import http.client,json,os,secrets,subprocess,sys,tempfile,threading,time
from pathlib import Path
root=Path(__file__).resolve().parents[1];sys.path.insert(0,str(root))
from gateway.rio_gateway import serve
from gateway.phone_link import install
host=Path(sys.argv[1]).resolve()
out=Path(sys.argv[2]).resolve() if len(sys.argv)>2 else None
with tempfile.TemporaryDirectory() as tmp:
    root=Path(tmp);owner=secrets.token_urlsafe(32);setup=secrets.token_urlsafe(32)
    srv=serve(root/"work",owner,port=0);link=install(srv,setup)
    weather_entered=threading.Event();weather_release=threading.Event();weather=[];aux_before_call=[];phone_entered=threading.Event();phone_release=threading.Event();unexpected_weather=threading.Event();lock=threading.Lock();handler=srv.RequestHandlerClass
    class HoldWeather(handler):
        def route(self,method):
            if method=="POST" and self.path=="/v1/watch/weather/refresh":
                self.data()
                with lock:
                    weather.append(time.monotonic());first=len(weather)==1
                    if weather_release.is_set() and not link.commands:
                        aux_before_call.append(len(weather));unexpected_weather.set()
                if first:weather_entered.set();weather_release.wait(5)
                return self.send_json(200,{"ok":True})
            if method=="POST" and self.path=="/v1/phone/watch/request":
                phone_entered.set();phone_release.wait(5)
            return super().route(method)
    srv.RequestHandlerClass=HoldWeather
    t=threading.Thread(target=srv.serve_forever,daemon=True);t.start()
    def request(path,body,token,session=None):
        h={"Authorization":"Bearer "+token,"Content-Type":"application/json","X-RIO-Session":str(srv.gateway.epoch)}
        if session:h["X-RIO-Phone-Session"]=session
        c=http.client.HTTPConnection("127.0.0.1",srv.server_port,timeout=5)
        try:
            c.request("POST" if body is not None else "GET",path,None if body is None else json.dumps(body).encode(),h)
            r=c.getresponse();data=json.loads(r.read());assert r.status==200,(r.status,data);return data
        finally:c.close()
    try:
        request("/v1/personal/phone-alerts",{"settings":{"mode":"important","packages":[],"keywords":["deadline"],"allow_calls":True},"confirm":True},owner)
        paired=request("/v1/phone/pair",{"packages":["org.owner.chat"],"media_package":None,"media_details":False,"call_state":True,"call_control":True},setup)
        def event(data):return request("/v1/phone/event",data,paired["token"],paired["session"])
        for i,title,body in [("a","Project deadline","Review before Friday"),("b","Ordinary chat","Hello!")]:
            meta={"kind":"notice","package":"org.owner.chat","id":i*24,"mode":"metadata"}
            event(meta)
            event({**meta,"mode":"selected","title":title,"body":body,"selected":True})
        rows=request("/v1/watch/notifications",None,owner)["items"]
        assert len(rows)==1 and rows[0]["title"]=="Project deadline"
        # Keep the fixture's real short-lived phone session alive during UI verification.
        lines=["assert-online 1","assert-notifications 1","assert-unread 1","dispatch DETAIL 10","snapshot "+str(root/"phone-filter.png"),"tap 317 307","gateway-sync","gateway-sync","assert-unread 0","quit"]
        script=root/"steps.txt";script.write_text("\n".join(lines)+"\n")
        env=dict(os.environ,RIO_GATEWAY_TOKEN=owner,NO_PROXY="localhost,127.0.0.1",no_proxy="localhost,127.0.0.1")
        proc=subprocess.run([str(host),"--gateway",f"http://127.0.0.1:{srv.server_port}","--script",str(script)],cwd=root,env=env,capture_output=True,text=True,timeout=25)
        assert proc.returncode==0,proc.stdout+proc.stderr
        rows=request("/v1/watch/notifications",None,owner)["items"];assert len(rows)==1 and rows[0]["read"]
        if out:
            from PIL import Image
            out.mkdir(parents=True,exist_ok=True)
            Image.open(root/"phone-filter.png").convert("RGB").save(out/"phone-filter.png",optimize=True)
        print("PASS native paired HTTP selected keyword -> only important notification -> read acknowledgment")
        # A previously seen but unread phone notice may temporarily vanish
        # from the owner's filter, then reappear with the same remote ID.
        # This must not vibrate/wake twice just because its transient UI ID changed.
        proc=subprocess.Popen([str(host),"--panel-pixels","--gateway",f"http://127.0.0.1:{srv.server_address[1]}","--interactive"],cwd=root,env=env,stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
        def notice_stage(name,commands):
            marker=root/name;proc.stdin.write("\n".join(commands+["snapshot "+str(marker)])+"\n");proc.stdin.flush();deadline=time.monotonic()+5
            while not marker.exists() and proc.poll() is None and time.monotonic()<deadline:time.sleep(.025)
            assert marker.exists(),name
        def send_notice(symbol,title):
            meta={"kind":"notice","package":"org.owner.chat","id":symbol*24,"mode":"metadata"}
            event(meta);event({**meta,"mode":"selected","title":title,"body":"Review","selected":True})
        def policy(mode):
            return request("/v1/personal/phone-alerts",{"settings":{"mode":mode,"packages":[],"keywords":["deadline"],"allow_calls":True},"confirm":True},owner)
        try:
            notice_stage("phone-wake-ready.png",["assert-online 1","assert-notifications 1","assert-notice-wake 0"])
            send_notice("c","New deadline")
            original=request("/v1/watch/notifications",None,owner)["items"]
            notice_stage("phone-fresh.png",["gateway-sync","gateway-sync","assert-notifications 2","assert-unread 1","assert-notice-wake 1","assert-notice-wake 0"])
            policy("off");assert not request("/v1/watch/notifications",None,owner)["items"]
            notice_stage("phone-filter-off.png",["gateway-sync","gateway-sync","assert-notifications 0"])
            policy("important");assert request("/v1/watch/notifications",None,owner)["items"]==original
            notice_stage("phone-restored.png",["gateway-sync","gateway-sync","assert-notifications 2","assert-unread 1","assert-notice-wake 0"])
            send_notice("d","Another deadline")
            notice_stage("phone-new.png",["gateway-sync","gateway-sync","assert-notifications 3","assert-unread 2","assert-notice-wake 1","assert-notice-wake 0"])
            stdout,stderr=proc.communicate("quit\n",timeout=5);assert proc.returncode==0,stdout+stderr
            print("PASS actual paired notification filter off/on: old unread stays readable, no repeat wake, fresh notice wakes once")
        finally:
            if proc.poll() is None:proc.kill();proc.communicate(timeout=5)
        # Synthetic active call is authorized by the fixture. Even with a
        # full auxiliary queue, the exact hangup must reach the local phone
        # approval queue; it must never pretend the call actually ended.
        event({"kind":"call","state":"active","id":"fixture-call","control":True})
        assert request("/v1/phone/watch/status",None,owner)["call"]["state"]=="active"
        marker=root/"call-queued.png"
        proc=subprocess.Popen([str(host),"--panel-pixels","--gateway",f"http://127.0.0.1:{srv.server_address[1]}","--interactive"],cwd=root,env=env,stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
        try:
            proc.stdin.write("assert-online 1\ngateway-sync\ndispatch DETAIL 1\ndispatch APP_ACTION 65537\n");proc.stdin.flush();assert weather_entered.wait(5)
            proc.stdin.write("\n".join(["dispatch APP_ACTION 65537"]*16+["dispatch APPS","dispatch DETAIL 23","assert-app PHONE","snapshot active-call.png","tap 272 246",f"snapshot {marker.name}"])+"\n");proc.stdin.flush()
            deadline=time.monotonic()+2
            while not marker.exists() and proc.poll() is None and time.monotonic()<deadline:time.sleep(.01)
            assert marker.exists(),"call control marker missing"
            # Deterministically keep the exact priority request in flight while
            # the previously blocked weather HTTP connection is released.
            assert phone_entered.wait(5),"priority call did not start"
            weather_release.set()
            unexpected_weather.wait(.5)
            phone_release.set();deadline=time.monotonic()+2
            while not link.commands and time.monotonic()<deadline:time.sleep(.025)
            commands=request("/v1/phone/commands",None,paired["token"],paired["session"])["commands"]
            assert len(commands)==1 and commands[0]["action"]=="call.hangup" and commands[0]["target_id"]=="fixture-call" and commands[0]["status"]=="pending" and not aux_before_call,commands
            assert request("/v1/phone/watch/status",None,owner)["call"]["state"]=="active"
            stdout,stderr=proc.communicate("gateway-sync\nquit\n",timeout=10);assert proc.returncode==0,stdout+stderr
            if out:
                import shutil
                shutil.copyfile(root/"active-call.png",out/"active-call.png")
            print("PASS actual native call End queues exact local confirmation before further weather, no fake call state")
        finally:
            weather_release.set();phone_release.set()
            if proc.poll() is None:proc.kill();proc.communicate()

    finally:
        srv.shutdown();t.join(3);srv.server_close()

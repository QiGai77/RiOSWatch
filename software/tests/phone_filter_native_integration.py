"""Native LVGL receives only owner-authorized, matched synthetic phone notices."""
import http.client,json,os,secrets,subprocess,sys,tempfile,threading
from pathlib import Path
root=Path(__file__).resolve().parents[1];sys.path.insert(0,str(root))
from gateway.rio_gateway import serve
from gateway.phone_link import install
host=Path(sys.argv[1]).resolve()
out=Path(sys.argv[2]).resolve() if len(sys.argv)>2 else None
with tempfile.TemporaryDirectory() as tmp:
    root=Path(tmp);owner=secrets.token_urlsafe(32);setup=secrets.token_urlsafe(32)
    srv=serve(root/"work",owner,port=0);link=install(srv,setup)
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
        paired=request("/v1/phone/pair",{"packages":["org.owner.chat"],"media_package":None,"media_details":False,"call_state":False,"call_control":False},setup)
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
    finally:
        srv.shutdown();t.join(3);srv.server_close()

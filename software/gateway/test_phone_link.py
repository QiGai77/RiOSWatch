"""Actual localhost Gateway HTTP protocol tests; no physical Android or personal data."""
import hashlib,http.client,json,secrets,threading,tempfile,time,unittest,ssl,subprocess,shutil
from pathlib import Path
from gateway.rio_gateway import serve,serve_tls,APIError
from gateway.phone_link import install,PhoneLink

class PhoneTests(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory()
        self.owner=secrets.token_urlsafe(32);self.setup=secrets.token_urlsafe(32)
        self.s=serve(self.tmp.name,self.owner,port=0);self.link=install(self.s,self.setup)
        self.t=threading.Thread(target=self.s.serve_forever,daemon=True);self.t.start();self.epoch=self.s.gateway.epoch
    def tearDown(self):self.s.shutdown();self.s.server_close();self.t.join();self.tmp.cleanup()
    def req(self,path,body=None,who="watch",extra=None,server=None,ctx=None):
        server=server or self.s
        token={"watch":self.owner,"setup":self.setup,"phone":getattr(self,"phone","wrong")}.get(who,who)
        h={"Authorization":"Bearer "+token,"X-RIO-Session":str(server.gateway.epoch)}
        if who=="phone":h["X-RIO-Phone-Session"]=self.sid
        if body is not None:h["Content-Type"]="application/json"
        h.update(extra or {})
        con=http.client.HTTPSConnection("127.0.0.1",server.server_port,context=ctx,timeout=5) if ctx else http.client.HTTPConnection("127.0.0.1",server.server_port,timeout=5)
        try:
            con.request("GET" if body is None else "POST",path,None if body is None else json.dumps(body).encode(),h)
            r=con.getresponse();return r.status,json.loads(r.read())
        finally:con.close()
    def pair(self,**kw):
        b={"packages":["org.owner.notes"],"media_package":"org.owner.media","media_details":False,"call_state":True,"call_control":True,**kw}
        code,res=self.req("/v1/phone/pair",b,"setup");self.assertEqual(code,200,res);self.sid=res["session"];self.phone=res["token"];return b
    def event(self,b):return self.req("/v1/phone/event",b,"phone")
    def queue(self,a,t,val=None,rid="request"):
        code,res=self.req("/v1/phone/watch/request",{"request_id":rid,"action":a,"target_id":t,"value":val})
        self.assertEqual(code,200,res);return res["command"]
    def claim(self,c,d="approve",digest=None):
        return self.req("/v1/phone/claim",{"id":c["id"],"digest":digest or c["digest"],"decision":d},"phone")
    def test_scope_pair_metadata_then_explicit_selection_and_revoke(self):
        b=self.pair()
        self.assertEqual(self.req("/v1/phone/pair",b,"setup")[0],403)
        self.assertEqual(self.req("/v1/snapshot",who="phone")[0],401)
        self.assertEqual(self.req("/v1/phone/watch/status",who="phone")[0],401)
        self.assertEqual(self.req("/v1/phone/event",{"kind":"heartbeat"},who="watch")[0],401)
        self.assertEqual(self.req("/v1/phone/commands",who="phone",extra={"Origin":"https://thirdparty.invalid"})[0],403)
        nid="a"*24;meta={"kind":"notice","package":"org.owner.notes","id":nid,"mode":"metadata"}
        self.assertEqual(self.event({**meta,"package":"org.unselected.app"})[0],403)
        self.assertEqual(self.event({**meta,"title":"hidden secret"})[0],400)
        self.assertEqual(self.event(meta)[0],200)
        s=self.req("/v1/watch/snapshot")[1];n=s["notifications"]["items"][0]
        self.assertEqual(n["title"],"New notification");self.assertEqual(n["body"],"Content not shared")
        content={**meta,"mode":"selected","title":"Owner-selected test","body":"test content","selected":True}
        self.assertEqual(self.event({**content,"selected":False})[0],403)
        self.assertEqual(self.event({**content,"body":"verification code fixture"})[0],403)
        self.assertEqual(self.event(content)[0],200)
        self.assertEqual(self.req("/v1/watch/notifications")[1]["items"][0]["body"],"test content")
        self.assertEqual(self.req("/v1/watch/notifications/read",{"id":"ph-"+nid})[0],200)
        self.assertTrue(self.req("/v1/watch/notifications")[1]["items"][0]["read"])
        self.assertEqual(self.event({"kind":"notice_remove","package":"org.owner.notes","id":nid})[0],200)
        self.assertFalse(self.req("/v1/watch/notifications")[1]["items"])
        self.assertEqual(self.event(meta)[0],200)
        self.assertEqual(self.req("/v1/phone/watch/revoke",{})[0],200)
        self.assertFalse(self.req("/v1/watch/snapshot")[1]["notifications"]["items"])
        self.assertEqual(self.event(meta)[0],401)
    def configure_filter(self,**overrides):
        settings={"mode":"important","packages":["org.owner.notes"],"keywords":["deadline"],"allow_calls":True,**overrides}
        code,res=self.req("/v1/personal/phone-alerts",{"settings":settings,"confirm":True})
        self.assertEqual(code,200,res);return res["phone_alerts"]
    def visible(self):
        code,res=self.req("/v1/watch/notifications")
        self.assertEqual(code,200,res);return res
    def test_owner_local_priority_uses_only_selected_text_and_app_allowlist(self):
        self.pair(packages=["org.owner.notes","org.owner.chat"])
        settings={"mode":"important","packages":["org.owner.notes"],"keywords":["ＤＥＡＤＬＩＮＥ"],"allow_calls":True}
        self.assertEqual(self.req("/v1/personal/phone-alerts",{"settings":settings,"confirm":True},who="phone")[0],401)
        self.assertEqual(self.req("/v1/personal/phone-alerts",{"settings":settings,"confirm":False})[0],403)
        self.assertEqual(self.req("/v1/personal/phone-alerts",{"settings":None,"confirm":True})[0],400)
        self.assertEqual(self.req("/v1/personal/phone-alerts",{"settings":{**settings,"keywords":["DEADLINE","deadline"]},"confirm":True})[0],400)
        self.assertEqual(self.configure_filter(keywords=["ＤＥＡＤＬＩＮＥ"])["keywords"],["deadline"])
        meta=lambda pkg,i:{"kind":"notice","package":pkg,"id":i*24,"mode":"metadata"}
        a,b,c=meta("org.owner.notes","a"),meta("org.owner.chat","b"),meta("org.owner.chat","c")
        for item in (a,b,c):self.assertEqual(self.event(item)[0],200)
        self.assertEqual([n["id"] for n in self.visible()["items"]],["ph-"+"a"*24])
        self.assertEqual(self.event({**b,"package":"org.owner.notes"})[0],409)
        self.assertEqual(self.req("/v1/watch/notifications/read",{"id":"ph-"+"b"*24})[0],404)
        selected=lambda item,title,body:{**item,"mode":"selected","title":title,"body":body,"selected":True}
        self.assertEqual(self.event(selected(b,"Project update","Ｄｅａｄｌｉｎｅ tonight"))[0],200)
        self.assertEqual(self.event(selected(c,"Social update","Ordinary chit-chat"))[0],200)
        self.assertEqual({n["id"] for n in self.visible()["items"]},{"ph-"+"a"*24,"ph-"+"b"*24})
        self.assertEqual(self.event(selected(c,"deadline","验证码 123456"))[0],403)
        self.assertEqual(self.req("/v1/watch/notifications/read",{"id":"ph-"+"b"*24})[0],200)
        self.assertEqual(self.event(selected(b,"Project update","Deadline tonight"))[0],200)
        row=next(n for n in self.visible()["items"] if n["id"]=="ph-"+"b"*24);self.assertTrue(row["read"])
        from gateway.personal_context import Reminders
        reopened=Reminders(self.s.gateway.personal.reminders.db.parent)
        self.assertEqual(reopened.phone_settings()["keywords"],["deadline"])
        # Only rules, never message contents, are persisted by this feature.
        db=self.s.gateway.personal.reminders.db.read_bytes()
        self.assertNotIn(b"Ordinary chit-chat",db);self.assertNotIn(b"Project update",db)
        self.assertEqual(self.req("/v1/phone/watch/revoke",{})[0],200)
        self.assertFalse(self.visible()["items"])
    def test_phone_quiet_call_override_and_fail_closed(self):
        self.pair()
        self.configure_filter()
        n={"kind":"notice","package":"org.owner.notes","id":"a"*24,"mode":"metadata"}
        self.event(n);self.event({"kind":"call","id":"call-a","state":"ringing","control":False})
        self.assertEqual(self.visible()["items"][0]["source"],"phone_call")
        quiet={"enabled":True,"start_min":0,"end_min":0,"utc_offset_min":0}
        self.assertEqual(self.req("/v1/personal/reminders/quiet",{"settings":quiet,"confirm":True})[0],200)
        self.assertEqual([r["source"] for r in self.visible()["items"]],["phone_call"])
        self.configure_filter(allow_calls=False)
        self.assertFalse(self.visible()["items"])
        self.req("/v1/personal/reminders/quiet",{"settings":{**quiet,"enabled":False},"confirm":True})
        self.assertEqual([r["source"] for r in self.visible()["items"]],["phone_metadata"])
        self.s.gateway.watch.notifications.push({"id":"normal","app":"Local","title":"Not a phone notice","body":""})
        store=self.s.gateway.personal.reminders;original=store.phone_settings
        import sqlite3
        def broken():raise sqlite3.OperationalError("fixture locked")
        store.phone_settings=broken
        try:
            reply=self.visible()
            self.assertEqual(reply["phone_filter_status"],"unavailable")
            self.assertEqual([r["id"] for r in reply["items"]],["normal"])
            self.assertEqual(self.req("/v1/watch/notifications/read",{"id":"ph-"+"a"*24})[0],404)
        finally:store.phone_settings=original
        self.configure_filter(mode="off",allow_calls=False)
        self.assertEqual([r["id"] for r in self.visible()["items"]],["normal"])
    def test_important_phone_notice_survives_task_notification_burst(self):
        self.pair();self.configure_filter()
        for i in range(8):
            self.s.gateway.personal.reminders.record_task("fixture",{"id":i,"state":"completed","title":"Build "+str(i)})
        self.event({"kind":"notice","package":"org.owner.notes","id":"a"*24,"mode":"metadata"})
        result=self.visible()
        self.assertTrue(any(n["source"]=="phone_metadata" for n in result["items"][:8]))
        self.assertEqual(result["unread"],9)
    def test_phone_filtered_notices_keep_short_lifetime(self):
        self.pair();self.configure_filter(mode="off",allow_calls=False)
        t=[100.];self.link.clock=lambda:t[0]
        self.link.session["heartbeat"]=100.;self.link.session["expires"]=1000.
        self.event({"kind":"notice","package":"org.owner.notes","id":"a"*24,"mode":"metadata"})
        self.assertFalse(self.visible()["items"])
        for _ in range(7):
            t[0]+=20.;self.assertEqual(self.event({"kind":"heartbeat"})[0],200)
        self.configure_filter(mode="all")
        self.assertFalse(self.visible()["items"])
    def test_media_existing_native_controls_queue_not_autorun(self):
        self.pair()
        m={"kind":"media","package":"org.owner.media","id":"m-1","state":"paused","title":"private title fixture","artist":"private artist fixture","duration_ms":30000,"position_ms":4000,"volume":40,"actions":["media.play","media.next","media.volume"]}
        self.assertEqual(self.event({**m,"package":"org.unselected.media"})[0],403)
        self.assertEqual(self.event(m)[0],200)
        s=self.req("/v1/watch/snapshot")[1]["music"]
        self.assertEqual(s["source"],"paired_phone");self.assertEqual(s["selected"]["title"],"Phone media");self.assertEqual(s["selected"]["artist"],"")
        code,r=self.req("/v1/watch/music/control",{"action":"play"});self.assertEqual(code,200,r)
        c=r["phone_confirmation"];self.assertEqual(c["status"],"pending");self.assertFalse(r["playing"])
        self.assertEqual(self.claim(c,digest="0"*64)[0],409)
        self.assertEqual(self.claim(c)[1]["command"]["status"],"claimed")
        self.assertEqual(self.claim(c)[0],409)
        self.assertEqual(self.req("/v1/phone/result",{"id":c["id"],"digest":c["digest"],"status":"dispatched"},"phone")[0],200)
        self.assertFalse(self.req("/v1/watch/music")[1]["playing"]) # dispatch is not observed state
        self.assertEqual(self.event({**m,"state":"playing"})[0],200)
        self.assertTrue(self.req("/v1/watch/music")[1]["playing"])
        self.assertEqual(self.req("/v1/phone/close",{},"phone")[0],200)
        self.assertEqual(self.req("/v1/watch/music")[1]["status"],"unavailable")
    def test_call_confirmation_exact_current_identity(self):
        self.pair()
        c={"kind":"call","state":"ringing","id":"call-1","control":False}
        self.event(c)
        self.assertEqual(self.req("/v1/phone/watch/request",{"request_id":"bad","action":"call.answer","target_id":"call-1","value":None})[0],409)
        self.assertEqual(self.req("/v1/watch/snapshot")[1]["phone"]["call"]["state"],"ringing")
        self.event({**c,"control":True})
        p=self.queue("call.answer","call-1")
        self.event({**c,"id":"call-2","control":True})
        self.assertEqual(self.claim(p)[0],409) # changed call cannot be confirmed
        q=self.queue("call.answer","call-2",rid="new")
        self.assertEqual(self.claim(q,d="reject")[1]["command"]["status"],"rejected")
        q=self.queue("call.answer","call-2",rid="again")
        self.assertEqual(self.claim(q)[1]["command"]["status"],"claimed")
        self.assertEqual(self.req("/v1/phone/result",{"id":q["id"],"digest":q["digest"],"status":"dispatched"},"phone")[0],200)
        self.assertEqual(self.req("/v1/phone/watch/status")[1]["call"]["state"],"ringing") # no fake state change
        self.event({**c,"control":True,"id":"call-2","state":"active"})
        self.assertEqual(self.req("/v1/phone/watch/status")[1]["call"]["state"],"active")
        self.assertEqual(self.req("/v1/phone/watch/request",{"request_id":"dial","action":"call.dial","target_id":"call-2","value":None})[0],400)
    def test_heartbeat_and_approval_expiry(self):
        t=[100.];l=PhoneLink("x"*32,clock=lambda:t[0],wall=lambda:200.)
        b={"packages":[],"media_package":None,"media_details":False,"call_state":True,"call_control":True}
        r=l.pair("x"*32,b);token,sid=r["token"],r["session"]
        l.event(token,sid,{"kind":"call","id":"a","state":"ringing","control":True})
        c=l.queue({"request_id":"x","action":"call.answer","target_id":"a","value":None})
        t[0]+=20;l.pending(token,sid);t[0]+=11;l.pending(token,sid)
        with self.assertRaises(APIError):l.claim(token,sid,{"id":c["id"],"digest":c["digest"],"decision":"approve"})
        t[0]+=26;self.assertFalse(l.status()["connected"])
        with self.assertRaises(APIError):l.event(token,sid,{"kind":"heartbeat"})
    def test_owner_visible_lease_and_disconnect_reasons(self):
        now=[100.];self.link.clock=lambda:now[0];self.link.pair_until=now[0]+300
        def status():
            p=self.req("/v1/phone/watch/status")[1]
            w=self.req("/v1/watch/snapshot")[1]["phone"]
            self.assertEqual((p["link_state"],p["lease_seconds"]),(w["link_state"],w["lease_seconds"]))
            return p
        self.assertEqual(status()["link_state"],"not_paired")
        self.pair(renewable=True);self.assertEqual(status()["lease_seconds"],900)
        now[0]+=20;self.assertEqual(self.event({"kind":"heartbeat"})[0],200)
        self.assertEqual(status()["lease_seconds"],880)
        self.assertEqual(self.req("/v1/phone/renew",{},"phone")[0],200)
        self.assertEqual(status()["lease_seconds"],900)
        now[0]+=26;self.assertEqual(status()["link_state"],"heartbeat_lost")
        self.assertEqual(status()["lease_seconds"],0)
        self.assertEqual(self.event({"kind":"heartbeat"})[0],401)
        self.setup=self.req("/v1/phone/watch/pair-code",{})[1]["pair_token"]
        self.pair(renewable=False)
        # Monotonic time can jump while suspended. Expired lease wins over heartbeat loss.
        now[0]+=900;self.assertEqual(status()["link_state"],"lease_expired")
        self.setup=self.req("/v1/phone/watch/pair-code",{})[1]["pair_token"]
        self.pair();self.assertEqual(status()["link_state"],"connected")
        self.assertEqual(self.req("/v1/phone/watch/revoke",{})[0],200)
        self.assertEqual(status()["link_state"],"revoked")
        self.assertEqual(status()["lease_seconds"],0)

    def test_explicit_renewal_and_owner_pair_reissue(self):
        cfg=self.pair(renewable=True)
        self.assertEqual(self.req("/v1/phone/renew",{},"phone")[0],200)
        self.assertEqual(self.req("/v1/phone/renew",{},"watch")[0],401)
        self.assertEqual(self.req("/v1/phone/watch/pair-code",{})[0],409)
        self.assertEqual(self.req("/v1/phone/watch/pair-code",{},"phone")[0],401)
        self.assertEqual(self.req("/v1/phone/watch/revoke",{})[0],200)
        self.assertEqual(self.req("/v1/phone/renew",{},"phone")[0],401)
        code,pair=self.req("/v1/phone/watch/pair-code",{})
        self.assertEqual(code,200)
        self.assertGreaterEqual(len(pair["pair_token"]),32)
        self.assertEqual(self.req("/v1/phone/pair",cfg,"setup")[0],403)
        self.setup=pair["pair_token"];self.pair(renewable=False)
        self.assertEqual(self.req("/v1/phone/renew",{},"phone")[0],403)

    def test_actual_loopback_tls(self):
        if not shutil.which("openssl"):self.skipTest("openssl unavailable")
        root=Path(self.tmp.name);cert=root/"cert.pem";key=root/"key.pem"
        subprocess.run(["openssl","req","-x509","-newkey","rsa:2048","-nodes","-sha256","-days","1","-subj","/CN=127.0.0.1","-addext","subjectAltName=IP:127.0.0.1","-keyout",str(key),"-out",str(cert)],check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
        s=serve_tls(root/"tls",self.owner,"127.0.0.1",str(cert),str(key),port=0);install(s,self.setup)
        th=threading.Thread(target=s.serve_forever,daemon=True);th.start()
        try:
            ctx=ssl.create_default_context(cafile=str(cert))
            b={"packages":[],"media_package":None,"media_details":False,"call_state":False,"call_control":False}
            self.assertEqual(self.req("/v1/phone/pair",b,"setup",server=s,ctx=ctx)[0],200)
        finally:s.shutdown();s.server_close();th.join()

    def test_dual_authenticated_watch_relay(self):
        # Without watch_relay=True -> 403
        self.pair()
        self.assertEqual(self.req("/v1/phone/relay/snapshot", who="phone", extra={"X-RIO-Watch-Auth": "Bearer " + self.owner})[0], 403)
        self.assertEqual(self.req("/v1/phone/watch/revoke", {})[0], 200)
        code, pair = self.req("/v1/phone/watch/pair-code", {})
        self.assertEqual(code, 200)
        self.setup = pair["pair_token"]
        self.pair(watch_relay=True)
        # Missing watch auth -> 401
        self.assertEqual(self.req("/v1/phone/relay/snapshot", who="phone")[0], 401)
        # Valid dual auth -> 200 for snapshot & offline fast-path plan
        c1, snap = self.req("/v1/phone/relay/snapshot", who="phone", extra={"X-RIO-Watch-Auth": "Bearer " + self.owner})
        self.assertEqual(c1, 200, snap)
        self.assertEqual(snap["session_epoch"], self.epoch)
        c2, plan = self.req("/v1/phone/relay/plan", {"request_id": "relay-1", "session_epoch": self.epoch, "message": "现在几点"}, who="phone", extra={"X-RIO-Watch-Auth": "Bearer " + self.owner})
        self.assertEqual(c2, 200, plan)
        self.assertEqual(plan["fast_path"], "current_time")
        c3, aplan = self.req("/v1/phone/relay/plan/async", {"request_id": "relay-async-1", "session_epoch": self.epoch, "message": "现在几点"}, who="phone", extra={"X-RIO-Watch-Auth": "Bearer " + self.owner})
        self.assertEqual(c3, 200, aplan)
        self.assertEqual(aplan["status"], "completed")
        c4, astat = self.req("/v1/phone/relay/plan/async/relay-async-1", who="phone", extra={"X-RIO-Watch-Auth": "Bearer " + self.owner})
        self.assertEqual(c4, 200, astat)
        self.assertEqual(astat["status"], "completed")

if __name__=="__main__":unittest.main()

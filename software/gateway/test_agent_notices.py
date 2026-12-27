"""Real HTTP tests for opt-in, isolated and persistent external Agent notices."""
import json,os,secrets,subprocess,sys,tempfile,threading,time,unittest
import urllib.request,urllib.error
from pathlib import Path
from unittest.mock import patch
from gateway.rio_gateway import serve
from gateway.agent_notices import tokens_from_environment,TTL,MAX_PER_SOURCE

class AgentNotices(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory()
        self.owner,self.codex,self.claude=[secrets.token_urlsafe(32) for _ in range(3)]
        self.tokens={"codex":self.codex,"claude-code":self.claude}
        self.now=int(time.time())
        self.start()
    def start(self):
        with patch.dict(os.environ,{"RIO_AGENT_NOTIFY_TOKENS":json.dumps(self.tokens)}):
            self.s=serve(self.tmp.name,self.owner,port=0)
        self.g=self.s.gateway;self.g.personal.reminders.clock=lambda:self.now
        self.t=threading.Thread(target=self.s.serve_forever,daemon=True);self.t.start()
        self.url=f"http://127.0.0.1:{self.s.server_port}"
    def stop(self):
        self.s.shutdown();self.t.join(2);self.s.server_close()
    def tearDown(self):
        self.stop();self.tmp.cleanup()
    def request(self,path,token,body=None,origin=None):
        headers={"Authorization":"Bearer "+token,"X-RIO-Session":str(self.g.epoch)}
        if origin is not None:headers["Origin"]=origin
        data=None
        if body is not None:
            data=json.dumps(body).encode()
            headers["Content-Type"]="application/json"
        req=urllib.request.Request(self.url+path,data=data,headers=headers)
        try:
            with urllib.request.build_opener(urllib.request.ProxyHandler({})).open(req,timeout=4) as r:
                return r.status,json.load(r)
        except urllib.error.HTTPError as e:return e.code,json.load(e)
    def event(self,i="run-1",**kw):
        return dict({"event_id":i,"created_at":self.now,"title":"Build completed","body":"Check local results"},**kw)
    def send(self,data=None,source="codex",token=None,origin=None):
        return self.request("/v1/agent-notify/"+source,self.codex if token is None else token,self.event() if data is None else data,origin)
    def notices(self):
        code,r=self.request("/v1/watch/notifications",self.owner);self.assertEqual(code,200,r)
        return r["items"]
    def test_isolated_auth_and_strict_payload(self):
        self.assertEqual(self.send(token=self.owner)[0],401)
        self.assertEqual(self.send(source="claude-code")[0],401)
        self.assertEqual(self.send(source="openclaw")[0],401)
        self.assertEqual(self.send(origin="https://example.invalid")[0],403)
        for path in ("/v1/snapshot","/v1/watch/notifications","/v1/personal/memory"):
            self.assertEqual(self.request(path,self.codex)[0],401)
        for path in ("/v1/tasks","/v1/actions","/v1/personal/memory/put","/v1/proposals/1/decision"):
            self.assertEqual(self.request(path,self.codex,{})[0],401)
        for value in (self.event(action="approve"),self.event(title="bad\nline"),self.event(body="汉"*54),self.event(created_at=True),self.event(event_id="bad space")):
            self.assertGreaterEqual(self.send(value)[0],400)
        self.assertEqual(self.notices(),[])
        self.assertEqual(self.send()[0],200)
        self.assertEqual(self.notices()[0]["app"],"Codex relay")
        self.assertEqual(self.g.snapshot()["tasks"],[])
    def test_durable_dedup_ack_quiet_and_source_revoke(self):
        self.g.personal.reminders.quiet({"enabled":True,"start_min":0,"end_min":0,"utc_offset_min":0})
        body=self.event();code,receipt=self.send(body);self.assertEqual(code,200)
        self.assertEqual(self.notices(),[])
        self.assertEqual(self.send(body)[1]["duplicate"],True)
        self.assertEqual(self.send(dict(body,title="Different"))[0],409)
        other=self.send(body,source="claude-code",token=self.claude)[1]
        self.assertNotEqual(other["id"],receipt["id"])
        self.stop();self.start()
        self.assertEqual(self.notices(),[])
        self.g.personal.reminders.quiet({"enabled":False,"start_min":0,"end_min":0,"utc_offset_min":0})
        self.assertEqual(len(self.notices()),2)
        self.assertEqual(self.request("/v1/watch/notifications/read",self.owner,{"id":receipt["id"]})[0],200)
        self.assertTrue(next(r for r in self.notices() if r["id"]==receipt["id"])["read"])
        self.stop();self.tokens.pop("codex");self.start()
        self.assertEqual(self.send(body)[0],401)
        self.assertEqual([r["id"] for r in self.notices()],[other["id"]])
        self.assertEqual(self.request("/v1/watch/notifications/read",self.owner,{"id":receipt["id"]})[0],404)
    def test_queue_bound_priority_expiry_and_retry(self):
        for i in range(MAX_PER_SOURCE):self.assertEqual(self.send(self.event(str(i)))[0],200)
        self.assertEqual(self.send(self.event("overflow"))[0],429)
        self.assertEqual(self.send(self.event("0"))[1]["duplicate"],True)
        self.assertEqual(len(self.notices()),2)
        for i in range(6):self.g.personal.reminders.put("due-"+str(i),"Reminder "+str(i),self.now)
        items=self.notices()
        self.assertEqual(sum(r["source"]=="personal_reminder" for r in items),6)
        self.assertEqual(sum(r["source"]=="external_agent_notice" for r in items),2)
        self.now+=TTL
        self.assertEqual(self.send(self.event("0",created_at=self.now-TTL))[0],409)
        self.assertEqual(self.send(self.event("new"))[0],200)
        self.assertNotIn("overflow",[r["title"] for r in self.notices()])
    def test_timestamp_boundaries_and_exact_duplicate(self):
        # Production timestamps remain strict: no future tolerance, and the
        # expiry boundary is inclusive. A valid exact replay is idempotent;
        # changing even its timestamp is an immutable-identity conflict.
        for created in (self.now+1,self.now-TTL):
            code,result=self.send(self.event("invalid",created_at=created))
            self.assertEqual((code,result.get("error")),(409,"event_expired"))
        self.assertEqual(self.notices(),[])
        value=self.event("valid",created_at=self.now-TTL+1)
        code,first=self.send(value);self.assertEqual(code,200)
        self.assertFalse(first["duplicate"])
        code,again=self.send(value);self.assertEqual(code,200)
        self.assertTrue(again["duplicate"]);self.assertEqual(first["id"],again["id"])
        code,conflict=self.send(dict(value,created_at=self.now))
        self.assertEqual((code,conflict.get("error")),(409,"notice_id_conflict"))
        self.assertEqual(len(self.notices()),1)
    def test_disabled_and_invalid_config(self):
        for value in ({"codex":self.owner},{"codex":self.codex,"pi":self.codex},{"unknown":self.codex},{"codex":"short"}):
            with self.assertRaises(ValueError):tokens_from_environment(self.owner,{"RIO_AGENT_NOTIFY_TOKENS":json.dumps(value)})
        self.stop();self.tokens={};self.start()
        self.assertEqual(self.send()[0],401)
        self.assertEqual(self.notices(),[])
    def test_codex_official_event_adapter_redacts_all_content(self):
        # Shape of the upstream legacy notify event; no actual user records.
        payload={"type":"agent-turn-complete","thread-id":"fake-thread","turn-id":"123",
                 "cwd":"/private/fake","input-messages":["private input"],"last-assistant-message":"private output"}
        # Unlike the pure HTTP boundary tests, this invokes a real child
        # process whose created_at uses its wall clock. Do not compare it to
        # the fixture's frozen setup second: crossing that second used to
        # reject a valid event as future. Deliberately leave self.now behind
        # to cover that regression without sleeps or future-time tolerance.
        self.now-=2
        self.g.personal.reminders.clock=time.time
        env=dict(os.environ,RIO_AGENT_NOTIFY_TOKEN=self.codex,RIO_AGENT_NOTIFY_PORT=str(self.s.server_port))
        env.pop("RIO_AGENT_NOTIFY_DIAGNOSTICS",None)
        cmd=[sys.executable,"-m","gateway.codex_notify"]
        for target in (payload,payload,dict(payload,type="approval-requested")):
            result=subprocess.run(cmd+[json.dumps(target)],cwd=Path(__file__).resolve().parents[1],capture_output=True,text=True,timeout=5,env=env)
            self.assertEqual((result.returncode,result.stdout,result.stderr),(0,"",""))
        items=self.notices()
        self.assertEqual(len(items),1)
        self.assertEqual(items[0]["title"],"Codex turn ended")
        self.assertEqual(items[0]["body"],"Review the result on your computer")
        with self.g.personal.reminders.conn() as c:
            rows=[tuple(row) for row in c.execute("SELECT * FROM external_events")]
        for secret in ("fake-thread","private input","private output","/private/fake"):
            self.assertNotIn(secret,str(rows))
        self.assertEqual(self.g.snapshot()["tasks"],[])
    def test_codex_optional_redacted_failure_category(self):
        # Keep this service clock frozen in the past; the actual subprocess's
        # future event must be rejected, even when diagnostics are enabled.
        self.now-=2
        payload={"type":"agent-turn-complete","thread-id":"private-thread","turn-id":"private-turn",
                 "input-messages":["private prompt"],"cwd":"/private/path"}
        env=dict(os.environ,RIO_AGENT_NOTIFY_TOKEN=self.codex,RIO_AGENT_NOTIFY_PORT=str(self.s.server_port),
                 RIO_AGENT_NOTIFY_DIAGNOSTICS="1")
        cmd=[sys.executable,"-m","gateway.codex_notify",json.dumps(payload)]
        result=subprocess.run(cmd,cwd=Path(__file__).resolve().parents[1],capture_output=True,text=True,timeout=5,env=env)
        self.assertEqual((result.returncode,result.stdout,result.stderr),(0,"","RiOS notify: rejected (409)\n"))
        self.assertEqual(self.notices(),[])
    def test_real_cli_local_notice(self):
        cmd=[sys.executable,"-m","gateway.agent_notify_cli","codex","--port",str(self.s.server_port)]
        result=subprocess.run(cmd,cwd=Path(__file__).resolve().parents[1],input=json.dumps(self.event("cli")),text=True,capture_output=True,timeout=10,
            env=dict(os.environ,RIO_AGENT_NOTIFY_TOKEN=self.codex))
        self.assertEqual(result.returncode,0,result.stderr)
        self.assertTrue(json.loads(result.stdout)["ok"])
        self.assertEqual(self.notices()[0]["title"],"Build completed")

if __name__=="__main__":unittest.main()

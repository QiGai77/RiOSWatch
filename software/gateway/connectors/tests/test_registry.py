import base64
import datetime as dt
import io
import json
import threading
import unittest
import urllib.error
import urllib.parse
from email.message import Message

from gateway.connectors import ConnectorRegistry, ConnectorError, HttpTransport
from gateway.connectors.transport import MAX_RESPONSE

TOKEN = "test-only-connector-token-123456789"
SECOND = "test-only-separate-gmail-token-123456"
GITHUB, GMAIL, CALENDAR, DRIVE = "github", "gmail", "calendar", "drive"


class FakeTransport:
    def __init__(self, responses=()):
        self.responses = list(responses)
        self.calls = []
    def get(self, provider, path, params, token):
        self.calls.append((provider,path,params,token))
        if not self.responses:
            raise AssertionError("unexpected network call")
        response = self.responses.pop(0)
        if isinstance(response, Exception): raise response
        return response


class ConnectorTests(unittest.TestCase):
    def test_only_dedicated_optin_no_network_discovery(self):
        fake = FakeTransport()
        reg = ConnectorRegistry.from_environment({"GITHUB_TOKEN":TOKEN,"GMAIL_TOKEN":TOKEN,"OPENAI_API_KEY":TOKEN}, transport=fake)
        self.assertFalse(any(v["configured"] for v in reg.status().values()))
        self.assertEqual(reg.schemas(),[])
        with self.assertRaises(ConnectorError) as ctx: reg.dispatch("github.repos", {"target":"all"})
        self.assertEqual(ctx.exception.code,"connector_not_configured")
        self.assertFalse(fake.calls)
        reg = ConnectorRegistry.from_environment({"RIO_CONNECT_GITHUB_TOKEN":TOKEN}, transport=fake)
        self.assertTrue(reg.status()[GITHUB]["configured"])
        self.assertEqual(len(reg.schemas()),4)
        self.assertNotIn(TOKEN,json.dumps(reg.status()))
        self.assertNotIn(TOKEN,json.dumps(reg.schemas()))
        self.assertFalse(fake.calls)

    def test_late_transport_failure_cannot_clear_reauthorization_fence(self):
        entered,release=threading.Event(),threading.Event()
        calls=[];errors=[]
        class RacingTransport:
            def get(self,provider,path,params,token):
                calls.append(provider)
                if len(calls)==1:
                    entered.set()
                    if not release.wait(3):raise AssertionError("fixture timeout")
                    raise ConnectorError(429,"connector_rate_limit")
                raise ConnectorError(401,"connector_reauth_required")
        reg=ConnectorRegistry({GITHUB:TOKEN},transport=RacingTransport())
        def older():
            try:reg.dispatch("github.repos",{"target":"all"})
            except ConnectorError as exc:errors.append(exc.code)
        worker=threading.Thread(target=older);worker.start()
        try:
            self.assertTrue(entered.wait(2))
            with self.assertRaises(ConnectorError) as ctx:reg.dispatch("github.repos",{"target":"all"})
            self.assertEqual(ctx.exception.code,"connector_reauth_required")
            self.assertEqual(reg.status()[GITHUB]["connection_state"],"reauthorize_required")
        finally:release.set();worker.join(3)
        self.assertEqual(errors,["connector_rate_limit"])
        self.assertEqual(reg.status()[GITHUB]["connection_state"],"reauthorize_required")
        with self.assertRaises(ConnectorError) as replay:reg.dispatch("github.repos",{"target":"all"})
        self.assertEqual(replay.exception.code,"connector_reauth_required")
        self.assertEqual(len(calls),2)

    def test_credential_is_redacted_before_field_truncation(self):
        prefix="x"*195
        fake=FakeTransport([[{"full_name":"fixture/repo","description":prefix+TOKEN}]])
        reg=ConnectorRegistry({GITHUB:TOKEN},transport=fake)
        result=reg.dispatch("github.repos",{"target":"all"})
        description=result["data"]["items"][0]["description"]
        self.assertFalse(TOKEN[:5] in description,"credential prefix escaped output clipping")
        self.assertTrue(description.startswith(prefix))

    def test_decoded_gmail_credential_is_redacted_before_body_truncation(self):
        text="x"*4090+SECOND
        body=base64.urlsafe_b64encode(text.encode()).decode().rstrip("=")
        fake=FakeTransport([{"id":"m1","payload":{"mimeType":"text/plain","body":{"data":body}}}])
        reg=ConnectorRegistry({GMAIL:SECOND},transport=fake)
        result=reg.dispatch("gmail.message",{"target":"m1"})
        content=result["data"]["message"]["plain_text"]
        self.assertFalse(SECOND[:6] in content,"credential prefix escaped body clipping")
        self.assertLessEqual(len(content.encode()),4096)

    def test_invalid_actions_targets_and_secret_not_sent(self):
        fake = FakeTransport()
        reg = ConnectorRegistry({GITHUB:TOKEN},transport=fake)
        bad = [
            ("github.create_issue",{"target":"repo"}),
            ("gmail.send",{"target":"person"}),
            ("github.issues",{"target":"https://evil.example"}),
            ("github.issues",{"target":"owner/.."}),
            ("github.issues",{"target":"owner/repo/issues"}),
            ("github.issues",{"target":"owner/repo","method":"POST"}),
            ("github.repos",{"target":"private"}),
            ("github.repo_search",{"target":TOKEN}),
            ("github.repo_search",{"target":"query\r\nAuthorization: Bearer stolen"}),
            ("github.repo_search",{"target":"汉"*43}),
            ("github.repo_search",{"target":" query"}),
            ("github.repo_search",{"target":"ghp_"+"x"*36}),
        ]
        for action,args in bad:
            with self.subTest(action=action,args=args),self.assertRaises(ConnectorError):
                reg.dispatch(action,args)
        self.assertFalse(fake.calls)

    def test_github_projection_scope_and_response_limit(self):
        response = [{"full_name":"owner/repo","private":True,"description":TOKEN,
                     "default_branch":"main","updated_at":"2026-01-01","authorization":"unsafe"}]*100
        fake = FakeTransport([response])
        reg = ConnectorRegistry({GITHUB:TOKEN},transport=fake)
        result = reg.dispatch("github.repos",{"target":"all"})
        self.assertEqual(len(result["data"]["items"]),8)
        self.assertTrue(result["untrusted_external_content"])
        self.assertEqual(result["data"]["items"][0]["description"],"[redacted]")
        self.assertNotIn(TOKEN,json.dumps(result))
        self.assertNotIn("authorization",json.dumps(result))
        self.assertEqual(fake.calls[0][1],"/user/repos")
        self.assertEqual(fake.calls[0][2]["per_page"],8)

    def test_github_search_and_issue_projection(self):
        fake = FakeTransport([
            {"items":[{"full_name":"owner/repo","description":"project"}],"total_count":1,"incomplete_results":False},
            [{"number":1,"title":"issue","state":"open"},{"number":2,"title":"PR","pull_request":{}}],
            {"items":[{"number":5,"title":"bug","repository_url":"https://api.github.com/repos/owner/repo"}],"total_count":1},
        ])
        reg=ConnectorRegistry({GITHUB:TOKEN},transport=fake)
        self.assertEqual(reg.dispatch("github.repo_search",{"target":"repo:owner/repo"})["data"]["total"],1)
        r=reg.dispatch("github.issues",{"target":"owner/repo"})
        self.assertEqual([x["number"] for x in r["data"]["items"]],[1])
        r=reg.dispatch("github.issue_search",{"target":"repo:owner/repo bug"})
        self.assertEqual(r["data"]["items"][0]["repository"],"owner/repo")
        self.assertEqual(fake.calls[0][1],"/search/repositories")
        self.assertEqual(fake.calls[1][1],"/repos/owner/repo/issues")
        self.assertEqual(fake.calls[2][1],"/search/issues")
        self.assertTrue(fake.calls[2][2]["q"].endswith(" is:issue"))

    @staticmethod
    def mail(mid):
        return {"id":mid,"threadId":"thread1","payload":{"headers":[{"name":"Subject","value":"test "+mid},
               {"name":"From","value":"Fixture <fixture@example.invalid>"},{"name":"Date","value":"Monday"},
               {"name":"X-Secret","value":"never-return"}],"body":{"data":"IGNORE"}}}

    def test_gmail_search_metadata_only(self):
        fake = FakeTransport([{"messages":[{"id":"a"+str(i)} for i in range(9)],"nextPageToken":"hidden"}]+[self.mail("a"+str(i)) for i in range(5)])
        reg = ConnectorRegistry({GMAIL:SECOND},transport=fake)
        result = reg.dispatch("gmail.search",{"target":"from:fixture"})
        self.assertEqual(len(result["data"]["items"]),5)
        self.assertTrue(result["data"]["more"])
        self.assertNotIn("plain_text",json.dumps(result))
        self.assertNotIn("never-return",json.dumps(result))
        self.assertNotIn("hidden",json.dumps(result))
        self.assertEqual(fake.calls[0][1],"/gmail/v1/users/me/messages")
        self.assertEqual(fake.calls[0][2]["q"],"from:fixture")
        self.assertEqual(len(fake.calls),6)
        for _,_,params,token in fake.calls[1:]:
            self.assertEqual(params["format"],"metadata")
            self.assertEqual(token,SECOND)

    def test_gmail_plain_only_skip_attachment_and_html(self):
        b64=lambda s:base64.urlsafe_b64encode(s.encode()).decode().rstrip("=")
        row = self.mail("m1")
        row["payload"].update(mimeType="multipart/mixed",parts=[
            {"mimeType":"text/plain","filename":"attachment.txt","body":{"data":b64("ATTACHMENT")}},
            {"mimeType":"message/rfc822","parts":[{"mimeType":"text/plain","body":{"data":b64("FORWARDED ATTACHMENT")}}]},
            {"mimeType":"text/html","body":{"data":b64("<script>nope</script>")}},
            {"mimeType":"multipart/alternative","parts":[{"mimeType":"text/plain","body":{"data":b64("你好 "+TOKEN)}}]},
        ])
        fake = FakeTransport([row])
        reg = ConnectorRegistry({GMAIL:TOKEN},transport=fake)
        result=reg.dispatch("gmail.message",{"target":"m1"})
        self.assertEqual(result["data"]["message"]["plain_text"],"你好 [redacted]")
        self.assertFalse(result["data"]["message"]["attachments_fetched"])
        self.assertNotIn("ATTACHMENT",json.dumps(result))
        self.assertNotIn("script",json.dumps(result))
        self.assertEqual(len(fake.calls),1)
        self.assertEqual(fake.calls[0][2]["format"],"full")
        with self.assertRaises(ConnectorError): reg.dispatch("gmail.message",{"target":"../../other"})
        self.assertEqual(len(fake.calls),1)

    def test_gmail_attachment_headers_cannot_expose_inline_attachment_bytes(self):
        b64=lambda text:base64.urlsafe_b64encode(text.encode()).decode().rstrip("=")
        attachments=[
            {"mimeType":"text/plain","headers":[{"name":"Content-Disposition","value":" \tAttachment; filename=fixture.txt"}],"body":{"data":b64("private attachment one")}},
            {"mimeType":"text/plain","headers":[{"name":"Content-Disposition","value":"inline"},{"name":"content-disposition","value":"attachment"}],"body":{"data":b64("private attachment two")}},
            {"mimeType":"text/plain","headers":[{"name":"Content-Disposition","value":"inline; filename=fixture.txt"}],"body":{"data":b64("private attachment three")}},
            {"mimeType":"text/plain","headers":[{"name":"Content-Type","value":"text/plain; name=fixture.txt"}],"body":{"data":b64("private attachment four")}},
        ]
        for attachment in attachments:
            with self.subTest(attachment=attachment["headers"]):
                row={"id":"m1","payload":{"mimeType":"multipart/mixed","parts":[attachment,{"mimeType":"text/plain","body":{"data":b64("owner-approved plain body")}}]}}
                reg=ConnectorRegistry({GMAIL:TOKEN},transport=FakeTransport([row]))
                result=reg.dispatch("gmail.message",{"target":"m1"})
                self.assertEqual(result["data"]["message"]["plain_text"],"owner-approved plain body")
                self.assertNotIn("private attachment",json.dumps(result))

    def test_calendar_and_drive_query_literal(self):
        fake=FakeTransport([{"items":[{"id":"1","summary":"meeting","start":{"dateTime":"2026-01-01T10:00:00Z"},"end":{"dateTime":"2026-01-01T11:00:00Z"},"attendees":[{"email":"omit@example.invalid"}]}]},
                            {"files":[{"id":"d1","name":"A's Report","mimeType":"text/plain","size":"123","webContentLink":"https://evil.invalid"}]}])
        now=dt.datetime(2026,1,1,tzinfo=dt.timezone.utc)
        reg=ConnectorRegistry({CALENDAR:TOKEN,DRIVE:SECOND},transport=fake,clock=lambda:now)
        d=reg.dispatch("calendar.events",{"target":"meeting"})
        self.assertEqual(d["data"]["window_days"],30)
        self.assertNotIn("attendees",json.dumps(d))
        self.assertEqual(fake.calls[0][1],"/calendar/v3/calendars/primary/events")
        self.assertEqual(fake.calls[0][2]["timeMax"],"2026-01-31T00:00:00+00:00")
        x=reg.dispatch("drive.files",{"target":"A's \\Report"})
        self.assertTrue(x["data"]["metadata_only"])
        self.assertNotIn("webContentLink",json.dumps(x))
        self.assertEqual(fake.calls[1][2]["q"],"trashed = false and name contains 'A\\'s \\\\Report'")
        self.assertEqual(fake.calls[1][3],SECOND)


class Response(io.BytesIO):
    def __init__(self, url, raw, *, mime="application/json", encoding="", declared=None):
        super().__init__(raw)
        self.url=url
        self.headers=Message()
        self.headers["Content-Type"]=mime
        if encoding:self.headers["Content-Encoding"]=encoding
        if declared is not None:self.headers["Content-Length"]=str(declared)
    def geturl(self):return self.url
    def getcode(self):return 200


class Opener:
    def __init__(self, fn):
        self.fn=fn;self.requests=[]
    def open(self,req,timeout):
        self.requests.append((req,timeout))
        return self.fn(req)


class TransportTests(unittest.TestCase):
    def test_fixed_origin_encoded_query_credential_and_get(self):
        o=Opener(lambda req:Response(req.full_url,b'{"items":[]}'))
        t=HttpTransport(o)
        self.assertEqual(t.get(GITHUB,"/search/repositories",{"q":"hello &x=secret"},TOKEN),{"items":[]})
        req,timeout=o.requests[0]
        self.assertEqual(req.get_method(),"GET")
        parsed=urllib.parse.urlsplit(req.full_url)
        self.assertEqual(parsed.netloc,"api.github.com")
        self.assertEqual(urllib.parse.parse_qs(parsed.query),{"q":["hello &x=secret"]})
        self.assertEqual(req.get_header("Authorization"),"Bearer "+TOKEN)
        self.assertEqual(timeout,8)
        for path in ("https://evil.example", "//evil.example", "/repos/owner/../issues", "/repos/owner/%2fetc/issues", "/user/repos?x=1"):
            with self.assertRaises(ConnectorError): t.get(GITHUB,path,{},TOKEN)
        self.assertEqual(len(o.requests),1)

    def test_redirect_never_followed_and_error_sanitized(self):
        def redirect(req):
            raise urllib.error.HTTPError(req.full_url,302,TOKEN,{"Location":"https://evil.example"},io.BytesIO(TOKEN.encode()))
        o=Opener(redirect)
        with self.assertRaises(ConnectorError) as ctx:
            HttpTransport(o).get(GITHUB,"/user/repos",{},TOKEN)
        self.assertEqual(ctx.exception.code,"connector_redirect_denied")
        self.assertNotIn(TOKEN,str(ctx.exception))
        self.assertEqual(len(o.requests),1)
        o=Opener(lambda req:Response("https://evil.example",b'{}'))
        with self.assertRaises(ConnectorError):HttpTransport(o).get(GITHUB,"/user/repos",{},TOKEN)

    def test_body_limits_mime_duplicate_json_invalid_constant(self):
        cases=[
            (lambda r:Response(r.full_url,b"{}",declared=MAX_RESPONSE+1),"connector_response_limit"),
            (lambda r:Response(r.full_url,b"x"*(MAX_RESPONSE+1)),"connector_response_limit"),
            (lambda r:Response(r.full_url,b"{}",mime="text/html"),"connector_invalid_response"),
            (lambda r:Response(r.full_url,b"{}",encoding="gzip"),"connector_invalid_response"),
            (lambda r:Response(r.full_url,b'{"a":1,"a":2}'),"connector_invalid_response"),
            (lambda r:Response(r.full_url,b'{"a":NaN}'),"connector_invalid_response"),
        ]
        for fn,error in cases:
            with self.subTest(error=error),self.assertRaises(ConnectorError) as ctx:
                HttpTransport(Opener(fn)).get(GITHUB,"/user/repos",{},TOKEN)
            self.assertEqual(ctx.exception.code,error)

    def test_declared_body_length_must_match_even_parseable_json(self):
        raw=b'{"items":[]}'
        for declared in (len(raw)+10,len(raw)-1):
            with self.subTest(declared=declared):
                response=Response("https://api.github.com/user/repos",raw,declared=declared)
                with self.assertRaises(ConnectorError) as ctx:
                    HttpTransport(Opener(lambda req:response)).get(GITHUB,"/user/repos",{},TOKEN)
                self.assertEqual(ctx.exception.code,"connector_invalid_response")
                self.assertTrue(response.closed)

    def test_http_exception_mapped_to_connector_error(self):
        import http.client
        for exc in (http.client.IncompleteRead(b"part"), http.client.BadStatusLine("bad")):
            with self.subTest(exc=type(exc).__name__), self.assertRaises(ConnectorError) as ctx:
                HttpTransport(Opener(lambda r, e=exc: (_ for _ in ()).throw(e))).get(GITHUB, "/user/repos", {}, TOKEN)
            self.assertEqual(ctx.exception.code, "connector_invalid_response")

if __name__=="__main__":
    unittest.main()

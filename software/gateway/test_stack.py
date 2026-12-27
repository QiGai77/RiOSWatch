"""Exercise the composed gateway over a real loopback TCP connection."""
import json
import secrets
import tempfile
import threading
import unittest
from http.client import HTTPConnection
from pathlib import Path
from time import perf_counter
from .rio_gateway import serve
from .agent_v2.__main__ import install_stack


class StackTest(unittest.TestCase):
    def test_session_boundaries(self):
        owner, pair = (secrets.token_urlsafe(32) for _ in range(2))
        with tempfile.TemporaryDirectory() as root, serve(Path(root), owner, 0) as srv:
            phone = install_stack(srv, pair)
            worker = threading.Thread(target=srv.serve_forever, daemon=True)
            worker.start()
            self.addCleanup(worker.join, 3)
            self.addCleanup(srv.shutdown)
            epoch = str(srv.gateway.epoch)
            def request(path, data=None, token=owner, session=epoch, code=200):
                c = HTTPConnection("127.0.0.1", srv.server_port, timeout=8)
                try:
                    c.request("GET" if data is None else "POST", path,
                              None if data is None else json.dumps(data),
                              {"Authorization":"Bearer "+token, "Content-Type":"application/json",
                               "X-RIO-Session":session, "X-RIO-Phone-Session":session})
                    r = c.getresponse()
                    value = json.loads(r.read())
                    self.assertEqual(r.status, code, value.get("error"))
                    return value
                finally:
                    c.close()
            for path in ("/v2/agent/capabilities",):
                request(path)
                request(path, token=pair, code=401)
            status = "/v1/phone/watch/status"
            self.assertFalse(request(status)["connected"])
            request(status, session="0", code=401)
            scope = dict(packages=[], media_package=None, media_details=False,
                         call_state=False, call_control=False)
            def connect(code=200):
                return request("/v1/phone/pair", scope, pair, code=code)
            auth = connect()
            connect(403)
            def send(data, code):
                request("/v1/phone/event", data, auth["token"], auth["session"], code)
            send({"kind":"heartbeat"}, 200)
            send(dict(kind="notice", mode="metadata", id="a"*24, package="org.example"), 403)
            times = []
            for _ in range(40):
                start = perf_counter()
                self.assertTrue(request(status)["connected"])
                times.append((perf_counter()-start)*1000)
            times.sort()
            print(f"phone status loopback TCP, n=40, p50={times[19]:.2f} ms p95={times[37]:.2f} ms")
            phone.session["heartbeat"] -= 26
            self.assertFalse(request(status)["connected"])
            send({"kind":"heartbeat"}, 401)
            request("/v1/phone/watch/revoke", {})
            connect(403)

"""Offline acceptance commands. No external providers or saved credentials."""
import contextlib
import hashlib
import json
import os
from pathlib import Path
import secrets
import shutil
import sys
import tempfile
import threading
import time
import unittest

ROOT = Path(__file__).resolve().parent


def demo():
    from gateway.rio_gateway import serve
    from gateway.agent_v2.api import install
    from gateway.agent_v2.client import Client

    with tempfile.TemporaryDirectory() as work:
        token = secrets.token_hex(32)
        server = serve(work, token, port=0)
        install(server, search_key="")
        worker = threading.Thread(target=server.serve_forever, daemon=True)
        worker.start()
        try:
            client = Client(f"http://127.0.0.1:{server.server_address[1]}", token)
            content = b"Review notes\n- Check approval\n- Verify the downloaded artifact\n"
            digest = hashlib.sha256(content).hexdigest()
            (server.gateway.inbox / "notes.txt").write_bytes(content)
            plan = {"title": "Export review notes", "steps": [
                {"op": "read", "name": "notes.txt", "sha256": digest},
                {"op": "emit", "input": 0, "name": "minutes.md"}]}
            for decision in ("reject", "approve"):
                proposal = client.direct(plan)["proposal"]
                if proposal["plan"] != plan or proposal["state"] != "pending":
                    raise RuntimeError("unexpected demo proposal")
                result = client.decide(proposal["proposal_id"], proposal["digest"], decision)
                if decision == "reject":
                    if result["state"] != "rejected" or client.request("/v1/snapshot")["tasks"]:
                        raise RuntimeError("rejected operation created a task")
                    print("1. Rejected export created no task")
            tid = result["job_id"]
            print("2. Approved a new proposal in an isolated local gateway")
            deadline = time.monotonic() + 10
            while time.monotonic() < deadline:
                state = client.job(tid)["task"]["state"]
                if state == "completed":
                    break
                if state in ("failed", "cancelled"):
                    raise RuntimeError(state)
                time.sleep(.05)
            else:
                raise TimeoutError("demo export timed out")
            output = Path(work) / "minutes.md"
            client.download(tid, tid, output)
            if output.read_bytes() != content:
                raise RuntimeError("artifact differs from reviewed input")
            print("3. Verified downloaded minutes.md", digest)
        finally:
            server.shutdown()
            server.server_close()
            worker.join(3)
    return 0


class Results(unittest.TextTestResult):
    def __init__(self, *args, **kwargs):
        super().__init__(*args, **kwargs)
        self.times = {}

    def startTest(self, test):
        self.started = time.monotonic()
        super().startTest(test)

    def stopTest(self, test):
        self.times[test.id()] = round(time.monotonic() - self.started, 3)
        super().stopTest(test)


def benchmark(version):
    os.environ["RIO_PI_ENABLE_LIVE"] = "0"
    os.environ["NO_PROXY"] = os.environ["no_proxy"] = "127.0.0.1,localhost,::1"
    for directory in ("gateway", "companion", "companion/connect", "services/document_preview"):
        sys.path.append(str(ROOT / directory))
    names = (ROOT / "benchmarks/tasks50.txt").read_text().splitlines()
    if len(names) != 50 or len(set(names)) != 50:
        raise ValueError("Expected 50 distinct acceptance scenarios")
    from scripts.evidence_identity import snapshot
    identity = snapshot()
    suite = unittest.defaultTestLoader.loadTestsFromNames(names)
    # Keep stdout valid JSON even if a test fixture prints diagnostics.
    with contextlib.redirect_stdout(sys.stderr):
        result = unittest.TextTestRunner(resultclass=Results, verbosity=2).run(suite)
    after = snapshot()
    if after != identity:
        raise RuntimeError("Source revision changed during benchmark")
    failed = {test.id() for test, _ in result.errors + result.failures}
    skipped = {test.id() for test, _ in result.skipped}
    rows = []
    for name in names:
        status = ("missing" if name not in result.times else "skipped" if name in skipped
                  else "failed" if name in failed else "passed")
        rows.append(dict(task=name, status=status, seconds=result.times.get(name)))
    ok = result.wasSuccessful() and all(row["status"] == "passed" for row in rows)
    print(json.dumps(dict(version=version, scope="local fixtures", **identity, passed=ok, tasks=rows), indent=2))
    return int(not ok)


def run(command, version):
    if command == "doctor":
        print("RiOS", version, "Python", sys.version.split()[0])
        for tool in ("node", "npm", "cmake", "arduino-cli"):
            print(tool, shutil.which(tool) or "not found")
        print("Pi dependencies", (ROOT / "gateway/pi_agent/node_modules/@earendil-works/pi-durable").is_dir())
        return 0
    if command == "demo":
        return demo()
    return benchmark(version)

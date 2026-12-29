"""Native LVGL protocol fixture: stale generations may not replace approval UI.
The local server injects inconsistent authenticated snapshots; no model or hardware.
"""
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import json, os, secrets, subprocess, sys, tempfile, threading, time

host = Path(sys.argv[1]).resolve()
token = secrets.token_urlsafe(32)
lock = threading.Lock()
phase = [10, 1, 'a' * 64]

class Handler(BaseHTTPRequestHandler):
    def log_message(self, *_):
        pass
    def do_GET(self):
        assert self.headers['Authorization'] == 'Bearer ' + token
        if self.path == '/v1/snapshot':
            with lock:
                seq, pid, digest = phase
            body = {'session_epoch': 77, 'seq': seq, 'service': 'online',
                    'tasks': [], 'attachments': [], 'proposal': {
                        'id': pid, 'state': 'pending', 'digest': digest,
                        'expires_in_ms': 300000, 'action': 'Read report',
                        'scope': f'Gateway inbox: report-{pid}.txt'}}
        elif self.path == '/v1/watch/snapshot':
            body = {}
        else:
            self.send_error(404)
            return
        data = json.dumps(body).encode()
        self.send_response(200)
        self.send_header('Content-Type', 'application/json')
        self.send_header('Content-Length', str(len(data)))
        self.end_headers()
        self.wfile.write(data)

with tempfile.TemporaryDirectory(prefix='rios-native-snapshot-') as tmp:
    root = Path(tmp)
    srv = ThreadingHTTPServer(('127.0.0.1', 0), Handler)
    t = threading.Thread(target=srv.serve_forever, daemon=True)
    t.start()
    env = dict(os.environ, RIO_GATEWAY_TOKEN=token, NO_PROXY='127.0.0.1', no_proxy='127.0.0.1')
    p = subprocess.Popen([str(host), '--gateway', f'http://127.0.0.1:{srv.server_address[1]}',
                          '--interactive'], cwd=root, env=env, stdin=subprocess.PIPE,
                         stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    def step(name, commands):
        marker = root / (name + '.png')
        p.stdin.write('\n'.join(commands + ['snapshot ' + str(marker)]) + '\n')
        p.stdin.flush()
        end = time.monotonic() + 8
        while not marker.exists() and p.poll() is None and time.monotonic() < end:
            time.sleep(.025)
        if not marker.exists():
            if p.poll() is not None:
                raise AssertionError(p.stdout.read() + p.stderr.read())
            raise AssertionError('Native snapshot marker missing: ' + name)
    def change(seq, pid, digest):
        with lock:
            phase[:] = [seq, pid, digest]
    try:
        step('initial', ['gateway-sync', 'assert-online 1', 'assert-approval 1'])
        # Same sequence, different proposal is not a new authoritative snapshot.
        change(10, 2, 'b' * 64)
        step('same-seq', ['gateway-sync', 'gateway-sync', 'assert-online 1', 'assert-approval 1'])
        # Only a strictly newer snapshot may replace a proposal.
        change(11, 2, 'b' * 64)
        step('new-seq', ['gateway-sync', 'gateway-sync', 'assert-online 1', 'assert-approval 2'])
        # Authenticated server protocol regression: fail closed, matching the
        # MCU worker. A same-ID digest mutation is a protocol error as well.
        change(12, 2, 'c' * 64)
        step('mutated', ['gateway-check', 'assert-online 0', 'assert-approval 0'])
        change(13, 3, 'd' * 64)
        step('recovered', ['gateway-sync', 'gateway-sync', 'assert-online 1', 'assert-approval 3'])
        change(12, 4, 'e' * 64)
        step('regressed', ['gateway-check', 'assert-online 0', 'assert-approval 0'])
        out, err = p.communicate('quit\n', timeout=8)
        assert p.returncode == 0, out + err
        print('PASS native snapshot freshness, approval digest fence and recovery through actual localhost HTTP')
    finally:
        if p.poll() is None:
            p.kill()
            p.communicate(timeout=5)
        srv.shutdown()
        srv.server_close()
        t.join()

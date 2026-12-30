"""Native LVGL protocol fixture: stale generations may not replace approval UI.
The local server injects inconsistent authenticated snapshots; no model or hardware.
"""
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import json, os, secrets, subprocess, sys, tempfile, threading, time

host = Path(sys.argv[1]).resolve()
token = secrets.token_urlsafe(32)
lock = threading.Lock()
phase = [10, 1, 'a' * 64, 77, 0, False, False, False, "", 20]

class Handler(BaseHTTPRequestHandler):
    def log_message(self, *_):
        pass
    def do_GET(self):
        assert self.headers['Authorization'] == 'Bearer ' + token
        duplicate = False
        header_mode = ""
        if self.path == '/v1/snapshot':
            with lock:
                seq, pid, digest, embedded, scope, has_task, duplicate, unknown, header_mode, progress = phase
            tasks = [{'id': 7, 'state': 'running', 'kind': 'files', 'progress': progress,
                      'title': 'Scoped task', 'subtitle': 'Fixture', 'shots': 0, 'files': 0,
                      'can_resume': False, 'can_stop': True}] if has_task else []
            if unknown:
                tasks[0].update(state='failed', progress=-1, subtitle='Verify remote receipt',
                                can_stop=False, outcome_unconfirmed=True)
            body = {'session_epoch': 77, 'seq': seq, 'service': 'online',
                    'tasks': tasks, 'attachments': [], 'proposal': {
                        'id': pid, 'session_epoch': embedded, 'task_id': scope,
                        'state': 'pending', 'digest': digest,
                        'expires_in_ms': 300000, 'action': 'Read report',
                        'scope': f'Gateway inbox: report-{pid}.txt'}}
            if pid == 0:
                body['proposal'] = None
        elif self.path == '/v1/watch/snapshot':
            body = {}
        else:
            self.send_error(404)
            return
        data = json.dumps(body).encode()
        if duplicate:
            data = data.replace(b'"task_id": 0', b'"task_id": 0, "task\\u005fid": 7')
        self.send_response(200)
        self.send_header('Content-Type', 'application/json-malformed' if header_mode == 'wrong-mime' else 'application/json')
        if header_mode == 'duplicate-type':self.send_header('Content-Type', 'text/plain')
        self.send_header('Content-Length', str(len(data)+1 if header_mode == 'bad-length' else len(data)))
        if header_mode == 'duplicate-length':self.send_header('Content-Length', str(len(data)))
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
    def change(seq, pid, digest, embedded=77, scope=0, has_task=False, duplicate=False, unknown=False, header_mode="", progress=20):
        with lock:
            phase[:] = [seq, pid, digest, embedded, scope, has_task, duplicate, unknown, header_mode, progress]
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
        # Match the MCU's exact task and embedded session binding. A valid
        # task-scoped proposal may be displayed; missing task, cross-epoch or
        # duplicate/escaped scope fields must fail closed.
        change(14, 5, 'f' * 64, scope=7, has_task=True)
        step('scope-valid', ['gateway-sync', 'gateway-sync', 'assert-online 1', 'assert-approval 5'])
        change(15, 5, 'f' * 64, scope=7)
        step('scope-missing', ['gateway-check', 'assert-online 0', 'assert-approval 0'])
        change(16, 6, 'a' * 64)
        step('scope-recovered', ['gateway-sync', 'gateway-sync', 'assert-online 1', 'assert-approval 6'])
        change(17, 7, 'b' * 64, embedded=78)
        step('scope-epoch', ['gateway-check', 'assert-online 0', 'assert-approval 0'])
        change(18, 8, 'c' * 64)
        step('epoch-recovered', ['gateway-sync', 'gateway-sync', 'assert-online 1', 'assert-approval 8'])
        change(19, 9, 'd' * 64, has_task=True, duplicate=True)
        step('scope-duplicate', ['gateway-check', 'assert-online 0', 'assert-approval 0'])
        change(20, 0, 'e' * 64, has_task=True, unknown=True)
        step('unknown-not-retry', ['gateway-sync', 'gateway-sync', 'assert-online 1',
              'assert-task-state 7 FAILED', 'assert-task-unconfirmed 7 1', 'dispatch TASKS', 'dispatch SELECT_TASK 7',
              'dispatch TASK_RETRY_DRAFT 7', 'assert-page TASKS', 'assert-chat-draft ""'])
        # Valid JSON alone is not an authenticated protocol response when
        # critical framing or media-type headers are ambiguous or false.
        change(21, 10, 'a' * 64, header_mode='duplicate-type')
        step('duplicate-type', ['gateway-check', 'assert-online 0', 'assert-approval 0'])
        change(22, 11, 'b' * 64)
        step('type-recovered', ['gateway-sync', 'gateway-sync', 'assert-online 1', 'assert-approval 11'])
        change(23, 12, 'c' * 64, header_mode='wrong-mime')
        step('wrong-mime', ['gateway-check', 'assert-online 0', 'assert-approval 0'])
        change(24, 13, 'd' * 64)
        step('mime-recovered', ['gateway-sync', 'gateway-sync', 'assert-online 1', 'assert-approval 13'])
        change(25, 14, 'e' * 64, header_mode='duplicate-length')
        step('duplicate-length', ['gateway-check', 'assert-online 0', 'assert-approval 0'])
        change(26, 15, 'f' * 64)
        step('length-recovered', ['gateway-sync', 'gateway-sync', 'assert-online 1', 'assert-approval 15'])
        change(27, 16, 'a' * 64, header_mode='bad-length')
        step('bad-length', ['gateway-check', 'assert-online 0', 'assert-approval 0'])
        # Match strict MCU integer admission before narrowing to C++ int.
        # Float and enormous integer values must never become plausible progress.
        change(28, 0, 'a' * 64, has_task=True, progress=20)
        step('progress-recovered', ['gateway-sync', 'gateway-sync', 'assert-online 1'])
        change(29, 0, 'a' * 64, has_task=True, progress=20.5)
        step('progress-fraction', ['gateway-check', 'assert-online 0'])
        change(30, 0, 'a' * 64, has_task=True, progress=-1)
        step('progress-indeterminate', ['gateway-sync', 'gateway-sync', 'assert-online 1'])
        change(31, 0, 'a' * 64, has_task=True, progress=4294967316)
        step('progress-wrap', ['gateway-check', 'assert-online 0'])
        change(32, 0, 'a' * 64, has_task=True, progress=100)
        step('progress-max', ['gateway-sync', 'gateway-sync', 'assert-online 1'])
        change(33, 0, 'a' * 64, has_task=True, progress=18446744073709551615)
        step('progress-u64', ['gateway-check', 'assert-online 0'])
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

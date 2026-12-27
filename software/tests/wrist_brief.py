"""Native round-screen shortcut -> real local plan -> reminder, without a model."""
import os
from pathlib import Path
import secrets
import subprocess
import sys
import tempfile
import threading
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from gateway.rio_gateway import serve


def main():
    host = Path(sys.argv[1]).resolve()
    out = Path(sys.argv[2]).resolve()
    out.mkdir(exist_ok=True, parents=True)
    with tempfile.TemporaryDirectory() as tmp:
        token = secrets.token_hex(24)
        server = serve(tmp, token, port=0)
        worker = threading.Thread(target=server.serve_forever, daemon=True)
        worker.start()
        try:
            server.gateway.personal.reminders.put("wrist-test", "Design review", int(time.time())+600)
            script = Path(tmp) / "wrist.txt"
            script.write_text("""assert-online 1
tap 233 180
assert-page TYPE
snapshot wrist.png
tap 233 228
gateway-chat-sync
assert-chat 2 0
snapshot brief.png
tap 151 61
gateway-chat-sync
assert-chat 4 0
state
quit
""")
            result = subprocess.run([str(host), "--gateway", f"http://127.0.0.1:{server.server_port}",
                                     "--script", str(script)], cwd=out,
                                    env=dict(os.environ, RIO_GATEWAY_TOKEN=token),
                                    capture_output=True, text=True, timeout=30)
            print(result.stdout, result.stderr)
            result.check_returncode()
            assert "Design review" in result.stdout and "0 unread" in result.stdout
        finally:
            server.shutdown()
            server.server_close()
            worker.join(2)


if __name__ == "__main__":
    main()

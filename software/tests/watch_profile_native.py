"""Capture the actual LVGL host against a local Chat Completions protocol fixture."""
from pathlib import Path
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json, os, secrets, subprocess, sys, tempfile, threading, time

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from gateway.rio_gateway import serve

calls = []
class Inference(BaseHTTPRequestHandler):
    def do_POST(self):
        assert self.path == "/v1/chat/completions"
        data = json.loads(self.rfile.read(int(self.headers["Content-Length"])))
        calls.append(data)
        answer = "OK"
        if len(data["messages"][-1]["content"]) > 12:
            time.sleep(2.0)
            answer = "Check the selected task ID before cancelling a job."
        raw = json.dumps({"choices":[{"message":{"role":"assistant","content":answer}}]}).encode()
        self.send_response(200)
        self.send_header("Content-Type","application/json")
        self.send_header("Content-Length",str(len(raw)))
        self.end_headers()
        self.wfile.write(raw)


def capture(host, out, light):
    with tempfile.TemporaryDirectory() as tmp:
        token = secrets.token_hex(24)
        api = ThreadingHTTPServer(("127.0.0.1",0),Inference)
        gateway = serve(tmp, token, port=0)
        for server in (api,gateway):
            threading.Thread(target=server.serve_forever,daemon=True).start()
        try:
            gateway.gateway.personal.reminders.put("review","Design review",int(time.time())+600)
            commands=["assert-online 1","dispatch DETAIL 7"]
            if light:
                commands += ["tap 310 146","tap 203 248"]
            commands += ["snapshot settings.png","dispatch HOME","tap 233 180","assert-page TYPE","snapshot start.png",
                         "tap 234 72","snapshot model.png","tap 145 152",
                         f'profile-type "http://127.0.0.1:{api.server_port}/v1"',"snapshot keyboard.png",
                         "tap 211 233",'profile-type "Coder-Pro"',"tap 327 428","snapshot filled.png",
                         "tap 226 381","gateway-chat-sync","snapshot connected.png","assert-chat 0 0",
                         "tap 355 77","snapshot persona.png","tap 214 148","tap 222 229","tap 212 303",
                         "snapshot style.png","tap 225 382","gateway-chat-sync","assert-chat 0 0",
                         'chat-type "Review my latest changes"',"snapshot draft.png","chat-send","assert-chat 1 1"]
            for i in range(24):
                if i in (6,19):
                    commands.append("tap 370 218")
                commands += ["wait 90",f"snapshot pending{i:02}.png"]
            commands += ["gateway-chat-sync","assert-chat 2 0","snapshot answer.png","tap 155 60",
                         "gateway-chat-sync","assert-chat 4 0","snapshot brief.png","quit"]
            path=Path(tmp)/"script"
            path.write_text("\n".join(commands)+"\n")
            out.mkdir(exist_ok=True,parents=True)
            result=subprocess.run([host,"--gateway",f"http://127.0.0.1:{gateway.server_port}","--script",str(path)],
                                  cwd=out,env=dict(os.environ,RIO_GATEWAY_TOKEN=token),text=True,capture_output=True,timeout=40)
            print(result.stdout[-400:],result.stderr)
            result.check_returncode()
            assert calls[-1]["model"]=="Coder-Pro" and "Code reviewer" in calls[-1]["messages"][-1]["content"]
            assert "Warm" in calls[-1]["messages"][-1]["content"] and gateway.gateway.watch_voice=="tide"
            assert "Design review" in result.stdout
        finally:
            for server in (gateway,api):
                server.shutdown()
                server.server_close()

if __name__=="__main__":
    for light in (False,True):
        capture(str(Path(sys.argv[1]).resolve()),Path(sys.argv[2])/("white" if light else "black"),light)

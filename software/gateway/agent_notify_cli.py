"""Send a bounded status notice from an owner-installed local Agent hook.

Reads exactly the explicit JSON event from stdin; does not inspect other files,
tool output, prompts, environment data, or secrets. No implicit retry.
"""
import argparse
import json
import os
import sys
import urllib.error
import urllib.request
from .agent_notices import SOURCES
from .rio_gateway import NoRedirect

def send_notice(source,port,token,value,timeout=5):
    if source not in SOURCES or not 1<=port<=65535:raise ValueError("Invalid destination")
    if not 32<=len(token)<=256 or not token.isascii() or any(not 33<=ord(c)<=126 for c in token):
        raise ValueError("Missing scoped credential")
    if type(value) is not dict or set(value)!={"event_id","created_at","title","body"}:
        raise ValueError("Expected explicit status event")
    raw=json.dumps(value,ensure_ascii=False,separators=(",",":")).encode()
    if not 0<len(raw)<=4096:raise ValueError("Event exceeds limit")
    req=urllib.request.Request(f"http://127.0.0.1:{port}/v1/agent-notify/{source}",
        data=raw,headers={"Authorization":"Bearer "+token,"Content-Type":"application/json"})
    opener=urllib.request.build_opener(NoRedirect(),urllib.request.ProxyHandler({}))
    with opener.open(req,timeout=timeout) as r:
        result=json.loads(r.read(2048))
        if r.status!=200 or result.get("ok") is not True:raise ValueError("Notice not accepted")
    return result

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("source",choices=sorted(SOURCES))
    p.add_argument("--port",type=int,default=8765)
    a=p.parse_args()
    token=os.getenv("RIO_AGENT_NOTIFY_TOKEN","")
    try:
        raw=sys.stdin.buffer.read(4097)
        if not 0<len(raw)<=4096:raise ValueError("Expected one JSON event, <=4096 bytes")
        print(json.dumps(send_notice(a.source,a.port,token,json.loads(raw))));return 0
    except urllib.error.HTTPError as e:
        print(f"Notice rejected: HTTP {e.code}",file=sys.stderr)
    except (OSError,ValueError):
        # Do not echo user contents, tokens or the remote response.
        print("Notice not confirmed; check local gateway and event format.",file=sys.stderr)
    return 1
if __name__=="__main__":raise SystemExit(main())

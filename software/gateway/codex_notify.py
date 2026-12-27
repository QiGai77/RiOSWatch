"""Optional Codex legacy notify adapter. Install explicitly; never grants approval.

Only the turn-completion type and opaque turn/thread identifiers are consumed.
User prompts, assistant output and cwd are neither forwarded nor persisted.
"""
import hashlib
import hmac
import json
import os
import sys
import time
import urllib.error
from .agent_notify_cli import send_notice

def notice_for(value,token,now):
    if type(value) is not dict or value.get("type")!="agent-turn-complete":return None
    thread,turn=value.get("thread-id"),value.get("turn-id")
    if any(not isinstance(x,str) or not 1<=len(x)<=128 or not x.isascii() or not x.isprintable()
           for x in (thread,turn)):raise ValueError("Malformed event identifiers")
    # Keyed digest avoids transmitting source identifiers and is stable across retries.
    eid=hmac.new(token.encode(),json.dumps([thread,turn],separators=(",",":")).encode(),hashlib.sha256).hexdigest()
    return {"event_id":eid,"created_at":now,"title":"Codex turn ended",
            "body":"Review the result on your computer"}

def diagnostic(category):
    # Explicit owner opt-in. Never log IDs, credentials, input, response body,
    # or exception text; the finite static categories cannot expose them.
    if os.getenv("RIO_AGENT_NOTIFY_DIAGNOSTICS")=="1":
        try:print("RiOS notify: "+category,file=sys.stderr)
        except (OSError,ValueError):pass

def main(argv=None):
    argv=sys.argv[1:] if argv is None else argv
    # Legacy notify carries argv JSON. Bound input and skip unknown event types.
    if len(argv)!=1 or len(argv[0])>1024*1024:return 0
    token=os.getenv("RIO_AGENT_NOTIFY_TOKEN","")
    if not token:return 0
    try:
        event=notice_for(json.loads(argv[0]),token,int(time.time()))
        if event:
            port=int(os.getenv("RIO_AGENT_NOTIFY_PORT","8765"))
            send_notice("codex",port,token,event,timeout=2)
    except urllib.error.HTTPError as exc:
        # A lost response or duplicate invocation never causes repeated delivery.
        # Hook failure cannot block the Codex turn. Silence by default;
        # optional diagnostics identify only a bounded status category.
        code=exc.code
        category=(f"rejected ({code})" if type(code) is int and code in (401,403,409,429)
                  else "gateway HTTP error")
        diagnostic(category)
    except OSError:
        diagnostic("gateway unavailable")
    except (ValueError,TypeError):
        diagnostic("invalid event or configuration")
    return 0
if __name__=="__main__":raise SystemExit(main())

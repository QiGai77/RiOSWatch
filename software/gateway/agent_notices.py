"""Opt-in, send-only wrist notices from owner-installed local Agent hooks.

Credentials are source-scoped and never accepted as the owner gateway token.
This transport cannot create or approve a task, read memory, or query the inbox.
"""
import hashlib
import hmac
import json
import os
import re

SOURCES={"codex":"Codex", "claude-code":"Claude Code", "openclaw":"OpenClaw",
         "hermes":"Hermes", "pi":"Pi", "local":"Local Agent"}
TTL=24*60*60
MAX_PER_SOURCE=16
MAX_EXTERNAL_UNREAD=2
PREFIX="rio.personal.agent."
EVENT_ID=re.compile(r"[A-Za-z0-9_.-]{1,80}\Z")

def tokens_from_environment(owner_token,env=None):
    env=os.environ if env is None else env
    try:
        # Reject duplicate keys rather than silently replacing a credential.
        def pairs(items):
            obj={}
            for k,v in items:
                if k in obj:raise ValueError("duplicate source")
                obj[k]=v
            return obj
        raw=env.get("RIO_AGENT_NOTIFY_TOKENS","{}")
        if len(raw)>4096:raise ValueError("config too long")
        tokens=json.loads(raw,object_pairs_hook=pairs)
        if type(tokens) is not dict or not set(tokens)<=set(SOURCES):raise ValueError("unknown source")
        if any(not isinstance(t,str) or not 32<=len(t)<=256 or not t.isascii()
               or not all(33<=ord(c)<=126 for c in t) or t==owner_token for t in tokens.values()):
            raise ValueError("invalid scoped token")
        if len(set(tokens.values()))!=len(tokens):raise ValueError("tokens must be distinct")
        return tokens
    except (ValueError,TypeError):
        # Do not include secrets or raw JSON in diagnostics.
        raise ValueError("Invalid RIO_AGENT_NOTIFY_TOKENS; use distinct 32+ character source tokens") from None

def authorized(tokens,source,header):
    token=tokens.get(source)
    return bool(token and isinstance(header,str) and header.isascii()
                and len(header)<=263 and hmac.compare_digest(header,"Bearer "+token))

def notice_id(source,event_id):
    return PREFIX+hashlib.sha256((source+":"+event_id).encode()).hexdigest()[:32]

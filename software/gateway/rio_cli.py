#!/usr/bin/env python3
"""Explicit local user-initiated RiOS chat/voice client; no microphone access."""
import argparse
import hashlib
import json
import os
import secrets
import stat
import sys
import urllib.request
import io
import wave
import struct
import urllib.error
from pathlib import Path
from rio_gateway import MAX_ASR, MAX_TTS, wav_duration, APIError, NoRedirect

class Client:
    def __init__(self,port,token):
        if not token:
            raise ValueError("RIO_GATEWAY_TOKEN required")
        self.base=f"http://127.0.0.1:{port}"
        self.token=token
        self.opener=urllib.request.build_opener(NoRedirect(),urllib.request.ProxyHandler({}))
        self.epoch=self.request("/v1/snapshot")[0]["session_epoch"]
        if type(self.epoch) is not int or not 1<=self.epoch<=0xffffffff:
            raise ValueError("invalid session")
    def request(self,path,data=None,ctype=None,rid=None,raw=False):
        headers={"Authorization":"Bearer "+self.token}
        if hasattr(self,"epoch"): headers["X-RIO-Session"]=str(self.epoch)
        if ctype: headers["Content-Type"]=ctype
        if rid: headers["X-Request-ID"]=rid
        if isinstance(data,dict):
            data=json.dumps(data,ensure_ascii=False).encode()
            headers["Content-Type"]="application/json"
        req=urllib.request.Request(self.base+path,data=data,headers=headers)
        try:
            with self.opener.open(req,timeout=65) as response:
                limit=MAX_TTS+44 if raw else 256*1024
                body=response.read(limit+1)
                if len(body)>limit: raise ValueError("response too large")
                return (body if raw else json.loads(body)), response.headers
        except urllib.error.HTTPError as e:
            try: code=json.loads(e.read(4096)).get("error","http_error")
            except (ValueError,AttributeError): code="http_error"
            raise ValueError(f"Gateway returned {e.code}: {code}") from None
    def chat(self,message,cid):
        if not 1<=len(message)<=4096: raise ValueError("chat message length")
        result,_=self.request("/v1/chat",{"request_id":secrets.token_hex(16),"message":message,"conversation_id":cid})
        if result.get("ok") is not True or not isinstance(result.get("text"),str): raise ValueError("invalid chat reply")
        return result["text"]
    def plan(self,message,cid):
        if not 1<=len(message)<=4096:raise ValueError("plan message length")
        result,_=self.request("/v1/plan",{"request_id":secrets.token_hex(16),"session_epoch":self.epoch,"message":message,"conversation_id":cid})
        if result.get("ok") is not True or not isinstance(result.get("text"),str):raise ValueError("invalid planning reply")
        return result
    def decision(self,proposal_id,digest,decision):
        result,_=self.request(f"/v1/proposals/{proposal_id}/decision",{"request_id":secrets.token_hex(16),"session_epoch":self.epoch,"digest":digest,"decision":decision})
        if result.get("ok") is not True:raise ValueError("decision not accepted")
        return result
    def voice(self,source,target,cid,voice,agent=False):
        source=Path(source); target=Path(target)
        if target.exists() or target.is_symlink(): raise ValueError("output exists; choose a new filename")
        fd=os.open(source,os.O_RDONLY|getattr(os,"O_NOFOLLOW",0)|getattr(os,"O_NONBLOCK",0))
        with os.fdopen(fd,"rb") as f:
            if not stat.S_ISREG(os.fstat(f.fileno()).st_mode): raise ValueError("input must be a regular WAV")
            raw=f.read(MAX_ASR+1)
        try: wav_duration(raw)
        except APIError: raise ValueError("input must be <=15s, mono 16-bit PCM WAV, 16/24kHz") from None
        transcript,_=self.request("/v1/asr",raw,"audio/wav",secrets.token_hex(16))
        text=transcript.get("text")
        if transcript.get("ok") is not True or not isinstance(text,str) or not text.strip():
            raise ValueError("no speech transcript")
        plan=self.plan(text,cid) if agent else None
        answer=plan["text"] if plan else self.chat(text,cid)
        if plan and plan.get("proposal"):
            print("Proposed (not executed):",json.dumps(plan["proposal"],ensure_ascii=False))
        body,headers=self.request("/v1/tts",{"request_id":secrets.token_hex(16),"session_epoch":self.epoch,
            "text":answer[:512],"voice_id":voice,"format":"wav"},raw=True)
        if (headers.get("Content-Type")!="audio/wav" or headers.get("X-Sample-Rate")!="24000"
            or headers.get("X-Channels")!="1" or headers.get("X-Bits-Per-Sample")!="16"
            or headers.get("X-SHA256")!=hashlib.sha256(body).hexdigest() or body[:4]!=b"RIFF" or body[8:12]!=b"WAVE"):
            raise ValueError("invalid audio response")
        if len(body)<44 or struct.unpack_from("<I",body,4)[0]!=len(body)-8:
            raise ValueError("invalid WAV length")
        try:
            with wave.open(io.BytesIO(body),"rb") as f:
                n=f.getnframes()
                if (f.getframerate(),f.getnchannels(),f.getsampwidth(),f.getcomptype())!=(24000,1,2,"NONE") or not 0<n<=45*24000 or len(f.readframes(n))!=n*2:
                    raise ValueError("invalid PCM format")
        except (wave.Error,EOFError): raise ValueError("invalid WAV") from None
        with target.open("xb") as f: f.write(body)
        return text,answer

def main():
    p=argparse.ArgumentParser()
    p.add_argument("--port",type=int,default=8765)
    p.add_argument("--conversation",default="default")
    sub=p.add_subparsers(dest="command",required=True)
    chat=sub.add_parser("chat"); chat.add_argument("--message",required=True)
    plan=sub.add_parser("plan");plan.add_argument("--message",required=True)
    decision=sub.add_parser("decision");decision.add_argument("--id",type=int,required=True);decision.add_argument("--digest",required=True);decision.add_argument("--decision",choices=["approve","reject","cancel"],required=True)
    voice=sub.add_parser("voice"); voice.add_argument("--input",required=True); voice.add_argument("--output",required=True)
    voice.add_argument("--voice",choices=["stella","tide"],default="stella");voice.add_argument("--agent",action="store_true",help="propose a bounded tool action; no automatic approval")
    args=p.parse_args()
    try:
        c=Client(args.port,os.getenv("RIO_GATEWAY_TOKEN",""))
        if args.command=="chat":
            print(c.chat(args.message,args.conversation))
        elif args.command=="plan":
            print(json.dumps(c.plan(args.message,args.conversation),ensure_ascii=False,indent=2))
        elif args.command=="decision":
            print(json.dumps(c.decision(args.id,args.digest,args.decision),ensure_ascii=False,indent=2))
        else:
            t,a=c.voice(args.input,args.output,args.conversation,args.voice,args.agent)
            print("Transcript:",t); print("Reply:",a); print("Saved:",args.output)
    except (ValueError,OSError,KeyError,TypeError) as e:
        print("RiOS:",str(e),file=sys.stderr); return 1
    return 0
if __name__=="__main__":
    sys.exit(main())

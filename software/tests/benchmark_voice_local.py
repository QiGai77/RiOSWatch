#!/usr/bin/env python3
"""Repeat actual offline ASR/TTS over authenticated localhost HTTP.
Requires owner-staged models. Only a synthetic/non-private Chinese fixture.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import secrets
import statistics
import sys
import tempfile
import threading
import time
import urllib.request

sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
from gateway.local_voice import voice_from_environment
from gateway.rio_gateway import serve


class NoCloud:
    endpoint=""
    def asr(self,*a):raise AssertionError("cloud ASR not permitted")
    def tts(self,*a):raise AssertionError("cloud TTS not permitted")


def measure(sample,count,resident):
    env=dict(os.environ)
    env.update(RIO_ASR_PROVIDER="faster-whisper",RIO_TTS_PROVIDER="piper",
               RIO_ASR_RESIDENT=str(int(resident)),RIO_TTS_RESIDENT=str(int(resident)),
               RIO_VOICE_PREWARM="0")
    router=voice_from_environment(env)
    token=secrets.token_urlsafe(32)
    with tempfile.TemporaryDirectory(prefix="rios-voice-benchmark-") as tmp:
        server=serve(tmp,token,port=0,provider=NoCloud())
        server.gateway.voice_provider.close()
        server.gateway.voice_provider=router
        thread=threading.Thread(target=server.serve_forever,daemon=True);thread.start()
        base=f"http://127.0.0.1:{server.server_address[1]}"
        epoch=server.gateway.epoch
        opener=urllib.request.build_opener(urllib.request.ProxyHandler({}))
        def post(path,data,content,rid):
            req=urllib.request.Request(base+path,data=data,headers={
                "Authorization":"Bearer "+token,"X-RIO-Session":str(epoch),
                "X-Request-ID":rid,"Content-Type":content})
            start=time.perf_counter()
            with opener.open(req,timeout=35) as response:
                raw=response.read();headers=response.headers
            return (time.perf_counter()-start)*1000,raw,headers
        try:
            prewarm=0
            if resident:
                start=time.perf_counter();router.prewarm();prewarm=(time.perf_counter()-start)*1000
            asr=[];tts=[];texts=[]
            for i in range(count):
                elapsed,raw,_=post("/v1/asr",sample,"audio/wav",f"asr-{i}")
                result=json.loads(raw)
                assert result["ok"] and "你好" in result["text"] and "本地语音测试" in result["text"],result
                asr.append(elapsed);texts.append(result["text"])
                data=json.dumps({"request_id":f"tts-{i}","session_epoch":epoch,
                    "text":"你好，这是一条本地语音测试。","voice_id":"stella","format":"wav"},
                    ensure_ascii=False).encode()
                elapsed,wav,headers=post("/v1/tts",data,"application/json",f"tts-{i}")
                assert hashlib.sha256(wav).hexdigest()==headers["X-SHA256"] and len(wav)>44
                tts.append(elapsed)
            before=router.locals["asr"].resident.proc if resident else None
            replay,raw,_=post("/v1/asr",sample,"audio/wav",f"asr-{count-1}")
            assert json.loads(raw)["text"]==texts[-1]
            if resident:assert router.locals["asr"].resident.proc is before
            def metrics(xs):
                return {"samples_ms":[round(x,1) for x in xs],"p50_ms":round(statistics.median(xs),1),"max_ms":round(max(xs),1)}
            return {"resident":resident,"prewarm_ms":round(prewarm,1),
                "asr":metrics(asr),"tts":metrics(tts),"cache_replay_ms":round(replay,1),
                "transcripts":texts,"cloud_calls":0}
        finally:
            server.shutdown();server.server_close();thread.join(3)


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("fixture",type=Path);p.add_argument("--samples",type=int,default=5)
    args=p.parse_args()
    if not 3<=args.samples<=12:p.error("samples must be 3–12")
    sample=args.fixture.read_bytes()
    print(json.dumps(measure(sample,args.samples,False),ensure_ascii=False),flush=True)
    print(json.dumps(measure(sample,args.samples,True),ensure_ascii=False),flush=True)


if __name__=="__main__":main()

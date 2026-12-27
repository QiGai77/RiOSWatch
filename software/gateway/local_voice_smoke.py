#!/usr/bin/env python3
"""Real local-engine loopback smoke: TTS -> authenticated RI/O WAV -> ASR.

Configure local paths before running. This refuses cloud speech modes and uses
a no-network LLM fixture. The test sentences are public synthetic fixtures.
"""
import argparse
import hashlib
import io
import json
import secrets
import tempfile
import threading
import time
import urllib.request
import wave

try:
    from .rio_gateway import serve
except ImportError:
    from rio_gateway import serve


class NoCloud:
    endpoint = ""
    def chat(self, *_): raise AssertionError("no live model")
    def asr(self, *_): raise AssertionError("no cloud ASR")
    def tts(self, *_): raise AssertionError("no cloud TTS")


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--language", choices=("zh","en"), default="zh")
    args=parser.parse_args()
    language=args.language
    sentence,expected=("你好，这是一条本地语音测试。","语音测试") if language=="zh" else (
        "Hello RiOS. This is a local voice test.","local voice test")
    token=secrets.token_urlsafe(32)
    with tempfile.TemporaryDirectory(prefix="rios-local-http-") as root:
        server=serve(root,token,port=0,provider=NoCloud())
        router=server.gateway.voice_provider
        if router.modes["asr"] not in ("whispercpp","faster-whisper") or router.modes["tts"] not in ("piper","espeak"):
            server.server_close()
            parser.error("explicit local ASR and local TTS configuration required")
        thread=threading.Thread(target=server.serve_forever,daemon=True)
        thread.start()
        url=f"http://127.0.0.1:{server.server_address[1]}"
        epoch=server.gateway.epoch
        opener=urllib.request.build_opener(urllib.request.ProxyHandler({}))
        def request(path,data,kind,rid):
            req=urllib.request.Request(url+path,data=data,headers={
                "Authorization":"Bearer "+token,"X-RIO-Session":str(epoch),
                "X-Request-ID":rid,"Content-Type":kind})
            with opener.open(req,timeout=35) as response:
                assert response.status==200
                return response.read(),response.headers
        try:
            start=time.monotonic()
            tts_request=json.dumps({"request_id":"fixture-tts","session_epoch":epoch,
                "text":sentence,"voice_id":"stella","format":"wav"},ensure_ascii=False).encode()
            wav,headers=request("/v1/tts",tts_request,"application/json","fixture-tts")
            tts_latency=time.monotonic()-start
            assert hashlib.sha256(wav).hexdigest()==headers["X-SHA256"]
            with wave.open(io.BytesIO(wav),"rb") as audio:
                rate=audio.getframerate();duration=audio.getnframes()/rate
                assert (rate,audio.getnchannels(),audio.getsampwidth())==(24000,1,2)
                assert 0<duration<=15
            start=time.monotonic()
            data,_=request("/v1/asr",wav,"audio/wav","fixture-asr")
            asr_latency=time.monotonic()-start
            result=json.loads(data)
            assert result["ok"] is True
            metrics={"language":language,"asr_provider":router.modes["asr"],
                "tts_provider":router.modes["tts"],"audio_bytes":len(wav),
                "audio_seconds":round(duration,3),"tts_seconds":round(tts_latency,3),
                "asr_seconds":round(asr_latency,3),"transcript":result["text"],
                "expected_phrase":expected,"phrase_detected":expected in result["text"].lower(),
                "cloud_calls":0}
            print(json.dumps(metrics,ensure_ascii=False,indent=2))
            return 0 if metrics["phrase_detected"] else 1
        finally:
            server.shutdown()
            server.server_close()
            thread.join(timeout=5)


if __name__=="__main__":
    raise SystemExit(main())

"""Contract and local HTTP tests, no paid inference or personal audio."""
import io
import json
import os
from pathlib import Path
import struct
import sys
import tempfile
import threading
import unittest
from unittest.mock import patch
import urllib.error
import urllib.request
import wave

try:
    from .local_voice import (LocalASR, LocalTTS, voice_from_environment,
                              child_environment, _run, _wav)
    from .rio_gateway import serve
except ImportError:
    from local_voice import (LocalASR, LocalTTS, voice_from_environment,
                             child_environment, _run, _wav)
    from rio_gateway import serve


class NeverCloud:
    endpoint = "fixture-no-network"
    def asr(self, *args):
        raise AssertionError("local ASR must not fall back")
    def tts(self, *args):
        raise AssertionError("local TTS must not fall back")


def audio(rate=24000, frames=4800):
    return _wav(struct.pack("<h", 1000) * frames, rate)


class LocalVoiceTest(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name)
        self.whisper = self.root / "whisper.bin"
        self.whisper.write_bytes(b"fixture model")
        self.piper = self.root / "voice.onnx"
        self.piper.write_bytes(b"fixture model")
        Path(str(self.piper)+".json").write_text('{"phoneme_type":"espeak"}')
        self.calls = []

    def tearDown(self):
        self.temp.cleanup()

    def runner(self, argv, *, cwd, stdin=b"", timeout):
        self.calls.append((tuple(map(str, argv)), stdin, timeout))
        # Private audio is normalized before being handed to ASR.
        if "-of" in argv:
            source = argv[argv.index("-f")+1]
            with wave.open(str(source), "rb") as f:
                assert (f.getnchannels(), f.getsampwidth(), f.getframerate(), f.getnframes()) == (1, 2, 16000, 3200)
            Path(str(argv[argv.index("-of")+1])+".txt").write_text("你好，本地识别", encoding="utf-8")
        else:
            output = Path(argv[-1])
            output.write_bytes(audio(22050, 4410))

    def router(self, runner=None):
        return voice_from_environment({
            "RIO_ASR_PROVIDER":"whispercpp", "RIO_ASR_BIN":sys.executable,
            "RIO_ASR_MODEL":str(self.whisper), "RIO_ASR_LANGUAGE":"zh",
            "RIO_TTS_PROVIDER":"piper", "RIO_TTS_BIN":sys.executable,
            "RIO_TTS_MODEL":str(self.piper),
        }, runner=runner or self.runner)

    def test_default_disabled_and_explicit_cloud(self):
        cloud = NeverCloud()
        default = voice_from_environment({})
        self.assertIsNone(default.callback("asr", cloud))
        self.assertIsNone(default.callback("tts", cloud))
        explicit = voice_from_environment({"RIO_ASR_PROVIDER":"deepseek"})
        self.assertEqual(explicit.callback("asr", cloud), cloud.asr)
        self.assertIsNone(explicit.callback("tts", cloud))
        with self.assertRaises(ValueError):
            voice_from_environment({"RIO_ASR_PROVIDER":"whispercpp","RIO_ASR_BIN":sys.executable})
        with self.assertRaises(ValueError):
            voice_from_environment({"RIO_ASR_PROVIDER":"automatic-paid-fallback"})

    def test_asr_normalizes_and_silence_is_not_a_model_call(self):
        recognizer = self.router().callback("asr", NeverCloud())
        self.assertEqual(recognizer(audio()), {"ok":True,"text":"你好，本地识别","duration_ms":200})
        argv, stdin, timeout = self.calls[-1]
        self.assertIn("zh", argv)
        self.assertEqual(stdin, b"")
        self.assertEqual(timeout,25)
        self.assertEqual(recognizer(_wav(b"\x00\x00"*4800,24000)),{"ok":True,"text":"","duration_ms":200})
        self.assertEqual(len(self.calls),1)
        for raw in (b"bad", audio(8000), audio(24000, 24000*16)):
            with self.assertRaises(ValueError):
                recognizer(raw)
        self.assertEqual(len(self.calls),1)

    def test_faster_whisper_requires_preloaded_tokenizer_and_model(self):
        model = self.root / "ct2"
        model.mkdir()
        for name in ("model.bin","config.json"):
            (model/name).write_bytes(b"x")
        with self.assertRaises(ValueError):
            LocalASR("faster-whisper",sys.executable,model)
        (model/"tokenizer.json").write_bytes(b"x")
        def worker(argv, *, cwd, stdin=b"", timeout):
            self.calls.append(argv)
            self.assertEqual(Path(argv[2]),model)
            self.assertEqual(argv[-2:],["zh","cpu"])
            source=Path(argv[3])
            with wave.open(str(source),"rb") as f:
                self.assertEqual(f.getframerate(),16000)
            Path(argv[4]).write_text("worker fixture",encoding="utf-8")
        recognizer = LocalASR("faster-whisper",sys.executable,model,"zh","cpu",worker)
        self.assertEqual(recognizer(audio())["text"],"worker fixture")

    def test_tts_pcm_and_wav_wire_contract_and_data_only_stdin(self):
        synth = self.router().callback("tts",NeverCloud())
        message = '你好; $(echo private) --output-file=evil'
        pcm = synth(message,"stella","pcm")
        self.assertEqual(len(pcm),9600)
        argv, stdin, _ = self.calls[-1]
        self.assertIn(message.encode(),stdin)
        self.assertTrue(all("$(echo private)" not in x for x in argv))
        encoded = synth(message,"tide","wav")
        with wave.open(io.BytesIO(encoded),"rb") as f:
            self.assertEqual((f.getnchannels(),f.getsampwidth(),f.getframerate(),f.getnframes()),(1,2,24000,4800))
            self.assertEqual(f.readframes(4800),pcm)
        with self.assertRaises(ValueError):
            synth("x"*513,"stella","wav")
        with self.assertRaises(ValueError):
            synth("ok","unapproved","wav")

    def test_piper_pinyin_rejected_until_assets_can_be_prevalidated(self):
        Path(str(self.piper)+".json").write_text('{"phoneme_type":"pinyin"}')
        with self.assertRaises(ValueError):
            LocalTTS("piper",sys.executable,self.piper)

    def test_child_environment_secrets_not_forwarded_or_logged(self):
        script=self.root/"probe.py"
        script.write_text('import os, pathlib; pathlib.Path("result.txt").write_text(str(("DEEPSEEK_API_KEY" in os.environ, "RIO_GATEWAY_TOKEN" in os.environ, "HTTP_PROXY" in os.environ, os.environ.get("HF_HUB_OFFLINE"))))')
        with patch.dict(os.environ, {"DEEPSEEK_API_KEY":"test-secret","RIO_GATEWAY_TOKEN":"local-secret","HTTP_PROXY":"proxy-fixture"}):
            env=child_environment(self.root)
            self.assertNotIn("DEEPSEEK_API_KEY",env)
            _run([sys.executable,script],cwd=self.root,timeout=3)
        self.assertEqual((self.root/"result.txt").read_text(),"(False, False, False, '1')")
        script.write_text('raise RuntimeError("sensitive error")')
        with self.assertRaisesRegex(ValueError,"^local_voice_failed$"):
            _run([sys.executable,script],cwd=self.root,timeout=3)

    def _assert_local_asr_input_fault(self,mode):
        import hashlib
        # An actual local fixture process observes the exact file passed to
        # the ASR runner, then writes a synthetic transcript; no real model.
        marker=self.root/"asr-input-sha.txt";script=self.root/"asr-fixture.py"
        script.write_text("import hashlib,sys\nfrom pathlib import Path\nraw=Path(sys.argv[1]).read_bytes()\nwith Path(sys.argv[3]).open('a') as f:f.write(hashlib.sha256(raw).hexdigest()+'\\n')\nPath(sys.argv[2]).write_text('fixture transcript', encoding='utf-8')\n",encoding="utf-8")
        def runner(argv,*,cwd,stdin=b"",timeout):
            source=Path(argv[argv.index("-f")+1]);output=Path(str(argv[argv.index("-of")+1])+".txt")
            _run([sys.executable,script,source,output,marker],cwd=cwd,timeout=5)
        token="owner-only-test-token-xxxxxx"
        server=serve(self.root/"gateway",token,port=0,provider=NeverCloud())
        server.gateway.voice_provider=self.router(runner)
        thread=threading.Thread(target=server.serve_forever,daemon=True);thread.start()
        base=f"http://127.0.0.1:{server.server_address[1]}";epoch=server.gateway.epoch
        def send(rid):
            req=urllib.request.Request(base+"/v1/asr",data=audio(),headers={
                "Authorization":"Bearer "+token,"X-RIO-Session":str(epoch),
                "X-Request-ID":rid,"Content-Type":"audio/wav"})
            try:
                with urllib.request.urlopen(req,timeout=5) as r:return r.status,json.loads(r.read())
            except urllib.error.HTTPError as e:
                with e:return e.code,json.loads(e.read())
        original=Path.write_bytes;seen=[]
        def bad_write(path,raw):
            if path.name=="request.wav" and path.parent.name.startswith("rios-asr-"):
                seen.append(path)
                if mode=="corrupt":return original(path,raw[:44]+b"\x00"*(len(raw)-44))
                n=original(path,raw[:44])
                if mode=="raise":raise OSError("synthetic ASR input disk full")
                return n
            return original(path,raw)
        try:
            with patch.object(Path,"write_bytes",bad_write):
                first=send("fault");replay=send("fault")
            observed=marker.read_text().splitlines() if marker.exists() else []
            self.assertEqual((first,replay,observed,len(seen)),
                             ((502,{"ok":False,"error":"provider_error"}),(502,{"ok":False,"error":"provider_error"}),[],1))
            self.assertFalse(seen[0].parent.exists())
            status,value=send("fresh")
            self.assertEqual((status,value["text"]),(200,"fixture transcript"))
            expected=audio(16000,3200)
            self.assertEqual(marker.read_text().splitlines(),[hashlib.sha256(expected).hexdigest()])
            self.assertEqual(send("fresh"),(status,value))
            self.assertEqual(len(marker.read_text().splitlines()),1)
        finally:
            server.shutdown();server.server_close();thread.join(3)

    def test_http_local_asr_short_input_never_dispatches_process(self):self._assert_local_asr_input_fault("short")
    def test_http_local_asr_equal_length_wrong_audio_never_dispatches_process(self):self._assert_local_asr_input_fault("corrupt")
    def test_http_local_asr_disk_full_never_dispatches_process(self):self._assert_local_asr_input_fault("raise")

    def test_http_asr_tts_idempotency_and_fail_closed(self):
        token="owner-only-test-token-xxxxxx"
        server=serve(self.root/"gateway",token,port=0,provider=NeverCloud())
        server.gateway.voice_provider=self.router()
        thread=threading.Thread(target=server.serve_forever,daemon=True)
        thread.start()
        base=f"http://127.0.0.1:{server.server_address[1]}"
        epoch=server.gateway.epoch

        def send(path, data, rid, content, token_value=token, epoch_value=epoch):
            req=urllib.request.Request(base+path,data=data,headers={
                "Authorization":"Bearer "+token_value,"X-RIO-Session":str(epoch_value),
                "X-Request-ID":rid,"Content-Type":content})
            try:
                with urllib.request.urlopen(req,timeout=5) as r:
                    return r.status,r.read(),r.headers
            except urllib.error.HTTPError as e:
                return e.code,e.read(),e.headers

        try:
            status, body, _=send("/v1/asr",audio(),"a","audio/wav")
            self.assertEqual(status,200)
            self.assertEqual(json.loads(body)["text"],"你好，本地识别")
            self.assertEqual(send("/v1/asr",audio(),"a","audio/wav")[0],200)
            self.assertEqual(len(self.calls),1)
            altered=_wav(struct.pack("<h",1001)*4800,24000)
            self.assertEqual(send("/v1/asr",altered,"a","audio/wav")[0],409)
            self.assertEqual(send("/v1/asr",audio(),"auth","audio/wav",token_value="bad")[0],401)
            self.assertEqual(send("/v1/asr",audio(),"epoch","audio/wav",epoch_value=0)[0],409)
            tts=json.dumps({"request_id":"tts1","session_epoch":epoch,"text":"测试","voice_id":"stella","format":"pcm"},ensure_ascii=False).encode()
            status,raw,headers=send("/v1/tts",tts,"tts1","application/json")
            self.assertEqual((status,len(raw),headers["X-Sample-Rate"]),(200,9600,"24000"))
            self.assertEqual(send("/v1/tts",tts,"tts1","application/json")[1],raw)
            self.assertEqual(len(self.calls),2)
            def failure(*args,**kw):
                raise ValueError("local speech failed")
            server.gateway.voice_provider=self.router(failure)
            status, body, _=send("/v1/asr",audio(),"failed","audio/wav")
            self.assertEqual(status,502)
            self.assertEqual(json.loads(body)["error"],"provider_error")
            self.assertEqual(send("/v1/asr",audio(),"failed","audio/wav")[0],502)
        finally:
            server.shutdown()
            server.server_close()
            thread.join(timeout=3)


if __name__ == "__main__":
    unittest.main(verbosity=2)

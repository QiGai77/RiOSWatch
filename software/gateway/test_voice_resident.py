"""Bounded real-process IPC, timeout, shutdown and isolation regression."""
import io
import os
from pathlib import Path
import struct
import sys
import tempfile
import threading
import time
import unittest
from unittest.mock import patch

from gateway.local_voice import child_environment, voice_from_environment
from gateway.local_voice_resident import ResidentVoice, read_frame, write_frame

# Fixture protocol, not an actual speech model. No external services.
FIXTURE='''import os,struct,sys,time
def rd(n):
 d=b""
 while len(d)<n:
  b=sys.stdin.buffer.read(n-len(d))
  if not b:sys.exit(0)
  d+=b
 return d
def send(d):
 sys.stdout.buffer.write(struct.pack("!I",len(d))+d);sys.stdout.buffer.flush()
send(b"ready")
while True:
 n=struct.unpack("!I",rd(4))[0]
 d=rd(n)
 if d==b"hang":time.sleep(20)
 elif d==b"crash":sys.exit(3)
 elif d==b"oversize":
  sys.stdout.buffer.write(struct.pack("!I",99_999_999));sys.stdout.buffer.flush();time.sleep(20)
 elif d==b"secrets":
  send(b"\\x00"+str(tuple(k in os.environ for k in ("DEEPSEEK_API_KEY","RIO_GATEWAY_TOKEN","HTTP_PROXY"))).encode())
 else:send(b"\\x00"+d)
'''


class ResidentIPC(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory()
        self.root=Path(self.tmp.name)
        self.worker=self.root/"fixture.py"
        self.worker.write_text(FIXTURE,encoding="utf-8")
        self.engine=ResidentVoice([sys.executable,self.worker],child_environment,timeout=.7)

    def tearDown(self):
        self.engine.close();self.tmp.cleanup()

    def test_frame_limits(self):
        for raw in (b"",b"\x00\x00",struct.pack("!I",10)+b"x",struct.pack("!I",0),struct.pack("!I",100)):
            with self.assertRaises((EOFError,ValueError)):read_frame(io.BytesIO(raw),16)
        with self.assertRaises(ValueError):write_frame(io.BytesIO(),b"x"*17,16)

    def test_preload_reuse_and_no_ambient_secrets(self):
        with patch.dict(os.environ,{"DEEPSEEK_API_KEY":"fixture-secret","RIO_GATEWAY_TOKEN":"fixture","HTTP_PROXY":"fixture"}):
            self.engine.prewarm()
            proc=self.engine.proc
            self.assertEqual(self.engine(b"secrets"),b"(False, False, False)")
            self.assertEqual(self.engine(b"literal --arg; $()"),b"literal --arg; $()")
            self.assertIs(self.engine.proc,proc)
        self.engine.close()
        self.assertIsNotNone(proc.child.poll())
        self.assertFalse(Path(proc.temp.name).exists())
        with self.assertRaisesRegex(ValueError,"^local_voice_failed$"):self.engine(b"no")

    def test_timeout_crash_oversized_frame_never_replays(self):
        for bad in (b"hang",b"crash",b"oversize"):
            with self.subTest(bad=bad):
                self.engine.prewarm()
                proc=self.engine.proc
                start=time.monotonic()
                with self.assertRaisesRegex(ValueError,"^local_voice_failed$"):self.engine(bad)
                self.assertLess(time.monotonic()-start,3)
                self.assertIsNone(self.engine.proc)
                self.assertIsNotNone(proc.child.poll())
                # New distinct request, new local child. No retry of failed input.
                self.assertEqual(self.engine(b"fresh"),b"fresh")
                self.assertIsNot(self.engine.proc,proc)

    def test_shutdown_interrupts_blocked_exchange(self):
        self.engine.prewarm();proc=self.engine.proc
        self.engine.timeout=10
        result=[]
        def run():
            try:self.engine(b"hang")
            except ValueError:result.append("stopped")
        thread=threading.Thread(target=run)
        thread.start();time.sleep(.08)
        start=time.monotonic();self.engine.close();thread.join(2)
        self.assertFalse(thread.is_alive())
        self.assertLess(time.monotonic()-start,2.5)
        self.assertEqual(result,["stopped"])
        self.assertIsNotNone(proc.child.poll())

    def test_opt_in_rejects_cloud_or_unsupported_backends(self):
        for config in ({"RIO_ASR_PROVIDER":"deepseek","RIO_ASR_RESIDENT":"1"},
                       {"RIO_TTS_PROVIDER":"deepseek","RIO_TTS_RESIDENT":"1"},
                       {"RIO_VOICE_PREWARM":"true"}):
            with self.assertRaises(ValueError):voice_from_environment(config)

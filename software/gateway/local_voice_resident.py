"""Bounded, owner-local speech worker IPC. No network or user-selected command."""
import os
from pathlib import Path
import queue
import struct
import subprocess
import tempfile
import threading
import time

MAX_REQUEST = 480001
MAX_RESPONSE = 45 * 48000 * 2 + 4097


def read_frame(stream, maximum):
    def exact(n):
        data=bytearray()
        while len(data)<n:
            part=stream.read(n-len(data))
            if not part:raise EOFError("speech worker closed")
            data.extend(part)
        return bytes(data)
    n=struct.unpack("!I",exact(4))[0]
    if not 1<=n<=maximum:raise ValueError("invalid speech frame")
    return exact(n)


def write_frame(stream, data, maximum):
    if not isinstance(data,bytes) or not 1<=len(data)<=maximum:
        raise ValueError("invalid speech frame")
    frame=memoryview(struct.pack("!I",len(data))+data)
    while frame:
        n=stream.write(frame)
        if not n:raise EOFError("speech worker closed")
        frame=frame[n:]
    stream.flush()


class _Process:
    def __init__(self, command, environment):
        self.temp=tempfile.TemporaryDirectory(prefix="rios-resident-voice-")
        self.lock=threading.Lock()
        self.ready=False
        try:
            self.child=subprocess.Popen([str(x) for x in command],
                stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.DEVNULL,
                cwd=self.temp.name,env=environment(self.temp.name),shell=False,bufsize=0)
        except BaseException:
            self.temp.cleanup()
            raise

    def exchange(self, data):
        if not self.ready:
            if read_frame(self.child.stdout,16)!=b"ready":raise ValueError("invalid worker handshake")
            self.ready=True
        if data is None:return b""
        write_frame(self.child.stdin,data,MAX_REQUEST)
        response=read_frame(self.child.stdout,MAX_RESPONSE)
        if response[:1]!=b"\x00":raise ValueError("local inference failed")
        return response[1:]

    def stop(self):
        # Kill first: unblocks a concurrent binary pipe read/write on Windows
        # and POSIX. Never keep a worker alive after a timed-out request.
        with self.lock:
            if self.child.poll() is None:
                try:self.child.kill()
                except OSError:pass
            try:self.child.wait(timeout=2)
            except subprocess.TimeoutExpired:return False
            for stream in (self.child.stdin,self.child.stdout):
                try:stream.close()
                except OSError:pass
            self.temp.cleanup()
            return True


class ResidentVoice:
    """One model process, one outstanding exchange, no unbounded job queue.

    A broken frame, worker death, timeout or failed inference destroys the
    process. The failed request is never replayed; a subsequent request may
    start a new *local* worker. Close permanently fences further exchanges.
    """
    def __init__(self, command, environment, timeout=25):
        if not 0<timeout<=30:raise ValueError("invalid resident timeout")
        self.command=tuple(command)
        self.env=environment
        self.timeout=timeout
        self.state=threading.Lock()
        self.serial=threading.Lock()
        self.proc=None
        self.closed=False

    def __call__(self,data):
        if data is not None and (not isinstance(data,bytes) or not 1<=len(data)<=MAX_REQUEST):
            raise ValueError("invalid local voice input")
        start=time.monotonic()
        if not self.serial.acquire(timeout=self.timeout):raise ValueError("local_voice_failed")
        worker=None
        thread=None
        try:
            with self.state:
                if self.closed:raise ValueError("local_voice_failed")
                if self.proc is None:self.proc=_Process(self.command,self.env)
                worker=self.proc
            result=queue.Queue(maxsize=1)
            def exchange():
                try:result.put((True,worker.exchange(data)))
                except (ValueError,EOFError,OSError,TypeError):result.put((False,None))
            thread=threading.Thread(target=exchange,daemon=True,name="rios-resident-voice-exchange")
            thread.start()
            remaining=max(0,self.timeout-(time.monotonic()-start))
            try:ok,response=result.get(timeout=remaining)
            except queue.Empty:raise ValueError("local_voice_failed") from None
            with self.state:
                if self.closed or self.proc is not worker:raise ValueError("local_voice_failed")
            if not ok:raise ValueError("local_voice_failed")
            return response
        except (ValueError,OSError,subprocess.SubprocessError):
            if worker is not None:
                with self.state:
                    if self.proc is worker:self.proc=None
                if not worker.stop():
                    with self.state:self.closed=True
            raise ValueError("local_voice_failed") from None
        finally:
            if thread is not None:thread.join(timeout=.25)
            self.serial.release()

    def prewarm(self):
        self(None)

    def close(self):
        with self.state:
            self.closed=True
            worker=self.proc
            self.proc=None
        if worker is not None:worker.stop()

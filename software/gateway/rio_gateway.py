#!/usr/bin/env python3
"""Bounded, owner-authenticated RiOS gateway. No shell or remote device commands."""
import sqlite3
import argparse
from collections import OrderedDict
import copy
import hashlib
import hmac
import http.client
import io
import ssl
import ipaddress
import struct
import json
import os
import re
import secrets
import stat
import tempfile
import threading
import time
import wave
import urllib.error
import urllib.parse
import urllib.request
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from services import WatchServices, ServiceError
from companion.client import CompanionClient, CompanionClientError
if __name__=="__main__": sys.modules.setdefault("rio_gateway",sys.modules[__name__])
if __package__:
    from .lifecycle import RequestLedger
else:
    from lifecycle import RequestLedger

MAX_BODY = 32768
MAX_ASR = 15 * 24000 * 2 + 4096
MAX_TTS = 45 * 24000 * 2
MAX_VOICE_TEXT_BYTES = 4096  # RIO_VOICE_TEXT_MAX in the native speech client
VOICE_CACHE_MAX = 8 * 1024 * 1024
MAX_FILE = 8 * 1024 * 1024
MAX_TASKS = 64
MAX_ACTIVE = 6
MAX_REQUESTS = 1024
NAME = re.compile(r"[A-Za-z0-9][A-Za-z0-9_.-]{0,39}\Z")
REQUEST = re.compile(r"[A-Za-z0-9_.-]{1,80}\Z")
STATES = {"queued", "running", "paused"}
BLOCK = 65536

class APIError(Exception):
    def __init__(self, status, code):
        self.status = status
        self.code = code

def _same_artifact(info, current):
    return bool(info.st_ino and stat.S_ISREG(current.st_mode) and
                (current.st_dev,current.st_ino)==(info.st_dev,info.st_ino))

def discard_owned_artifact(path, info):
    """Best effort cleanup; never remove a pre-existing or replaced file."""
    if info is not None:
        try:
            if _same_artifact(info,path.lstat()):path.unlink()
        except OSError:pass

def publish_verified_artifact(path, raw, *, private_part=None):
    """Stage remote output privately and verify actual bytes before publication.

    A same-directory hard link publishes the complete file without replacing
    an existing destination. Both the Linux and NTFS gateways support this;
    if the filesystem refuses the link, no success is reported.
    """
    part=private_part if private_part is not None else path.parent/(".artifact-"+secrets.token_hex(16)+".part")
    info=None;linked=False
    try:
        if private_part is not None:
            # Connector/MCP results may contain sensitive data. Keep the
            # existing restrictive creation mode, even with a permissive umask.
            fd=os.open(part,os.O_WRONLY|os.O_CREAT|os.O_EXCL,0o600)
            try:
                info=os.fstat(fd)
                output=os.fdopen(fd,"wb")
            except BaseException:
                os.close(fd)
                raise
        else:output=part.open("xb")
        with output as f:
            if info is None:info=os.fstat(f.fileno())
            if f.write(raw)!=len(raw):raise OSError("incomplete artifact write")
        with part.open("rb") as f:
            if not _same_artifact(info,os.fstat(f.fileno())) or f.read(MAX_FILE+1)!=raw:
                raise OSError("artifact write verification failed")
        if not _same_artifact(info,part.lstat()):
            raise OSError("artifact changed before publication")
        os.link(part,path)
        linked=True
        part.unlink()
        return info
    except BaseException:
        if linked:discard_owned_artifact(path,info)
        discard_owned_artifact(part,info)
        raise

def publish_json_archive(path, data):
    """Keep live state authoritative until a private archive is verified."""
    try:raw=json.dumps(data,ensure_ascii=False).encode("utf-8")
    except (TypeError,ValueError,UnicodeError) as exc:
        raise OSError("invalid archive data") from exc
    # A uniquely named stage lets a storage retry proceed even if a previous
    # operation's temporary file could not be removed. Never truncate it.
    part=path.parent/(".archive-"+path.name+"-"+secrets.token_hex(16)+".part")
    publish_verified_artifact(path,raw,private_part=part)

def replace_verified_json_settings(path,data,prefix):
    """Atomically replace one mutable setting only after its bytes verify.

    Unlike immutable task/approval archives, this intentionally replaces the
    previous authorized setting, which remains intact on any staging failure.
    """
    try:raw=json.dumps(data,ensure_ascii=False).encode("utf-8")
    except (TypeError,ValueError,UnicodeError) as exc:
        raise OSError("invalid settings data") from exc
    path.parent.mkdir(parents=True,exist_ok=True)
    fd,name=tempfile.mkstemp(dir=str(path.parent),prefix=prefix)
    part=Path(name);info=None
    try:
        # mkstemp is exclusive and creates a private 0600 file.
        try:
            info=os.fstat(fd)
            output=os.fdopen(fd,"wb")
        except BaseException:
            os.close(fd)
            raise
        with output as f:
            if f.write(raw)!=len(raw):raise OSError("incomplete settings write")
        with part.open("rb") as f:
            if not _same_artifact(info,os.fstat(f.fileno())) or f.read(MAX_FILE+1)!=raw:
                raise OSError("settings write verification failed")
        if not _same_artifact(info,part.lstat()):raise OSError("settings stage changed")
        os.replace(part,path)
    except BaseException:
        discard_owned_artifact(part,info)
        raise

def checked_name(value):
    if not isinstance(value, str) or not NAME.fullmatch(value) or value in (".", ".."):
        raise APIError(400, "bad_name")
    return value

def checked_id(value):
    if type(value) is not int or not 0 < value <= 0xffffffff:
        raise APIError(400, "bad_task_id")
    return value

def safe_open(directory, name):
    """Do not follow final symlinks; directory is gateway-owned or user-approved inbox."""
    checked_name(name)
    path = directory / name
    linfo = os.lstat(path)
    if stat.S_ISLNK(linfo.st_mode) or not stat.S_ISREG(linfo.st_mode):
        raise APIError(404, "missing_file")
    if not hasattr(os, "O_NOFOLLOW"):
        real_dir = os.path.realpath(directory)
        real_path = os.path.realpath(path)
        if os.path.commonpath([real_dir, real_path]) != real_dir:
            raise APIError(404, "missing_file")
    fd = os.open(path, os.O_RDONLY | getattr(os, "O_NOFOLLOW", 0) | getattr(os,"O_NONBLOCK",0))
    try:
        info = os.fstat(fd)
        if not stat.S_ISREG(info.st_mode) or info.st_size > MAX_FILE or (info.st_dev, info.st_ino) != (linfo.st_dev, linfo.st_ino):
            raise APIError(400, "invalid_file")
        return os.fdopen(fd, "rb"), info.st_size
    except Exception:
        os.close(fd)
        raise

class NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        return None

class Provider:
    def __init__(self, endpoint="", model="", token=""):
        self.endpoint = endpoint
        self.model = model
        self.token = token
        if any((endpoint, model, token)) and not all((endpoint, model, token)):
            raise ValueError("provider needs endpoint, model and token")
        if endpoint:
            url = urllib.parse.urlsplit(endpoint)
            if (url.scheme != "https" or not url.hostname or url.username or url.password
                or url.query or url.fragment or not url.path.endswith("/chat/completions")):
                raise ValueError("provider endpoint must be HTTPS ending in /chat/completions")

    def chat(self, messages):
        if not self.endpoint:
            raise APIError(503, "provider_offline")
        body = json.dumps({"model": self.model, "messages":messages,
                           "max_tokens":512,"stream":False}, ensure_ascii=False).encode()
        req = urllib.request.Request(self.endpoint, data=body, method="POST",
                headers={"Authorization":"Bearer "+self.token,"Content-Type":"application/json"})
        try:
            # No redirects, proxy environment, tools, workspace content or system secrets sent.
            opener = urllib.request.build_opener(NoRedirect(), urllib.request.ProxyHandler({}))
            with opener.open(req, timeout=20) as response:
                payload = response.read(256 * 1024+1)
            if len(payload) > 256 * 1024:
                raise ValueError("too large")
            text = json.loads(payload)["choices"][0]["message"]["content"]
            if not isinstance(text, str) or not text or len(text) > 8192:
                raise ValueError("bad result")
            return text
        except (OSError, ValueError, KeyError, IndexError, TypeError):
            raise APIError(502,"provider_error") from None

DS_BASE = "https://api.deepseek.com"

def wav_duration(raw):
    """Only short, mono, 16-bit uncompressed 16/24k WAV; return ms."""
    if (len(raw)>MAX_ASR or len(raw)<44 or raw[:4]!=b"RIFF"
        or raw[8:12]!=b"WAVE" or struct.unpack_from("<I",raw,4)[0]!=len(raw)-8):
        raise APIError(400,"invalid_wav")
    try:
        with wave.open(io.BytesIO(raw),"rb") as f:
            rate=f.getframerate()
            frames=f.getnframes()
            if (f.getnchannels()!=1 or f.getsampwidth()!=2 or f.getcomptype()!="NONE"
                or rate not in (16000,24000) or not 1<=frames<=rate*15
                or len(f.readframes(frames))!=frames*2):
                raise ValueError("invalid audio")
            return round(frames*1000/rate)
    except (wave.Error,EOFError,ValueError,struct.error):
        raise APIError(400,"invalid_wav") from None

def valid_voice_transcript(text):
    # Native speech buffers count UTF-8 bytes, not Python code points, and
    # reject NUL. Never truncate a transcript which may contain a command.
    return isinstance(text,str) and "\0" not in text and len(text.encode("utf-8"))<=MAX_VOICE_TEXT_BYTES

def strict_provider_json(raw):
    def unique_object(pairs):
        data={}
        for key,value in pairs:
            if key in data:raise ValueError("duplicate provider response field")
            data[key]=value
        return data
    def invalid_constant(_value):raise ValueError("invalid provider response number")
    return json.loads(raw.decode("utf-8"),object_pairs_hook=unique_object,parse_constant=invalid_constant)

def wav_from_pcm(raw):
    if not raw or len(raw)%2 or len(raw)>MAX_TTS:
        raise APIError(502,"provider_error")
    output=io.BytesIO()
    with wave.open(output,"wb") as f:
        f.setnchannels(1); f.setsampwidth(2); f.setframerate(24000)
        f.writeframes(raw)
    return output.getvalue()

def provider_response_length(headers,limit):
    """Validate response framing shared by bounded HTTP provider readers."""
    def values(name):
        if hasattr(headers,"get_all"):return headers.get_all(name,[])
        value=headers.get(name)
        return [] if value is None else [value]
    lengths=values("Content-Length");encodings=values("Transfer-Encoding")
    # Do not accept an apparently valid audio/JSON prefix from an
    # ambiguously framed upstream response.
    if len(lengths)>1 or len(encodings)>1 or (lengths and encodings):
        raise ValueError("ambiguous provider response framing")
    if encodings and encodings[0].strip().lower()!="chunked":
        raise ValueError("unsupported transfer encoding")
    declared=None
    if lengths:
        raw_length=lengths[0].strip()
        if not re.fullmatch(r"[0-9]+",raw_length):raise ValueError("invalid length")
        declared=int(raw_length)
        if not 0<declared<=limit:raise ValueError("invalid length")
    return declared

class DeepSeekProvider:
    def __init__(self,token="",model="deepseek-flash",opener=None,max_calls=64):
        if model not in ("deepseek-flash","deepseek-v4-pro"):
            raise ValueError("DEEPSEEK_MODEL must be deepseek-flash or deepseek-v4-pro")
        if token and (len(token)>256 or not token.isascii() or any(c.isspace() for c in token)):
            raise ValueError("invalid DEEPSEEK_API_KEY")
        self.endpoint=DS_BASE+"/chat/completions" if token else ""
        self.token=token
        self.model=model
        self.opener=opener or urllib.request.build_opener(NoRedirect(),urllib.request.ProxyHandler({}))
        self.max_calls=max_calls
        self.calls=0
        self.lock=threading.Lock()

    def post(self,path,body,ctype,limit,expected):
        if not self.endpoint:
            raise APIError(503,"provider_offline")
        with self.lock:
            if self.calls>=self.max_calls:
                raise APIError(429,"provider_call_limit")
            self.calls+=1
        req=urllib.request.Request(DS_BASE+path,data=body,method="POST",
            headers={"Authorization":"Bearer "+self.token,"Content-Type":ctype,"Accept":expected})
        try:
            started=time.monotonic()
            with self.opener.open(req,timeout=20) as response:
                if response.status!=200 or response.headers.get("Content-Type","").split(";")[0].lower()!=expected:
                    raise ValueError("bad provider response")
                declared=provider_response_length(response.headers,limit)
                chunks=[]; total=0
                while True:
                    if time.monotonic()-started>45: raise ValueError("response timeout")
                    chunk=response.read(min(65536,limit+1-total))
                    if not chunk: break
                    total+=len(chunk)
                    if total>limit: raise ValueError("response size")
                    chunks.append(chunk)
                if total==0 or (declared is not None and total!=declared):
                    raise ValueError("empty or incomplete response")
                return b"".join(chunks)
        except urllib.error.HTTPError as exc:
            # HTTPError owns a live response stream. Close it explicitly
            # without reading or logging a potentially private error body.
            try:exc.close()
            except OSError:pass
            raise APIError(502,"provider_error") from None
        except (OSError,ValueError,TimeoutError,http.client.HTTPException):
            raise APIError(502,"provider_error") from None

    def chat(self,messages):
        body=json.dumps({"model":self.model,"messages":messages,"max_tokens":512,
            "stream":False,"thinking":{"type":"disabled"}},ensure_ascii=False).encode()
        try:
            response=strict_provider_json(self.post("/chat/completions",body,"application/json",256*1024,"application/json"))
            choice=response["choices"][0]
            text=choice["message"]["content"]
            if not isinstance(text,str) or not text or len(text)>8192 or choice.get("finish_reason") not in ("stop","length"):
                raise ValueError("bad chat")
            return text
        except (ValueError,KeyError,IndexError,TypeError):
            raise APIError(502,"provider_error") from None

    def asr(self,raw):
        duration=wav_duration(raw)
        boundary=secrets.token_hex(24)
        body=(("--"+boundary+"\r\nContent-Disposition: form-data; name=\"file\"; filename=\"speech.wav\"\r\nContent-Type: audio/wav\r\n\r\n").encode()+raw+("\r\n--"+boundary+"--\r\n").encode())
        try:
            result=strict_provider_json(self.post("/v1/tools/asr",body,"multipart/form-data; boundary="+boundary,32768,"application/json"))
            text=result["text"]; ms=result["duration_ms"]; rid=result["request_id"]
            if (not valid_voice_transcript(text) or type(ms) is not int or not 0<=ms<=16000
                or abs(ms-duration)>1500 or not isinstance(rid,str) or not 1<=len(rid)<=256):
                raise ValueError("bad transcript")
            return {"ok":True,"text":text,"duration_ms":ms}
        except (ValueError,KeyError,TypeError):
            raise APIError(502,"provider_error") from None

    def tts(self,text,voice,fmt):
        body=json.dumps({"text":text,"voice_id":voice,"format":"pcm","filter_markdown":True},ensure_ascii=False).encode()
        raw=self.post("/v1/tools/tts",body,"application/json",MAX_TTS,"audio/pcm")
        if not raw or len(raw)%2:
            raise APIError(502,"provider_error")
        return wav_from_pcm(raw) if fmt=="wav" else raw

def provider_from_environment():
    return DeepSeekProvider(os.getenv("DEEPSEEK_API_KEY",""),os.getenv("DEEPSEEK_MODEL","deepseek-flash"))

class Gateway:
    def __init__(self, workspace, token, provider=None, step_delay=.12, planner_provider=None, companion=None):
        if len(token) < 24 or len(token) > 256 or not token.isascii() or any(c.isspace() for c in token):
            raise ValueError("RIO_GATEWAY_TOKEN must be 24-256 ASCII nonspace characters")
        if __package__:
            from .agent_notices import tokens_from_environment
        else:
            from agent_notices import tokens_from_environment
        self.agent_notice_tokens=tokens_from_environment(token)
        root = Path(workspace).expanduser().resolve()
        root.mkdir(mode=0o700, parents=True, exist_ok=True)
        self.inbox = root / "inbox"
        self.run = root / ("run-" + secrets.token_hex(8))
        media = root / "media"
        self.profile_dir = root / "personal"
        for d in (self.inbox, self.run, media, self.profile_dir):
            d.mkdir(mode=0o700, exist_ok=True)
            if d.is_symlink() or not d.is_dir():
                raise ValueError("workspace must use real directories")
        self.token = token
        self.watch = WatchServices(media)
        self.provider = provider or DeepSeekProvider()
        if __package__:
            from .local_voice import voice_from_environment
        else:
            from local_voice import voice_from_environment
        try:self.voice_provider = voice_from_environment()
        except BaseException:
            self.watch.close()
            raise
        self.delay = step_delay
        self.cv = threading.Condition()
        self.epoch = secrets.randbelow(0xffffffff) + 1
        self.seq = 1
        self._snapshot_approval_key = None
        self._snapshot_seq = 0
        self.tasks = {}
        self.task_alerted=set()
        self.companion_jobs = {}
        self.companion_revoked = False
        self.attachments = {}
        self.requests = RequestLedger(self.run,"gateway-replay",MAX_REQUESTS,APIError)
        self.conversations = OrderedDict()
        self.live_workers=set()
        self.local_workflows=set()
        self.closing=False
        self.archive_protected=set()
        self.archive_hooks=[]
        self.chat_busy = set()
        self.voice_cache = {}
        self.voice_cache_bytes = 0
        self.voice_active = False
        self.next_id = 1
        if __package__:
            from .agent_planner import Planner
        else:
            from agent_planner import Planner
        self.planner=Planner(self,provider=planner_provider,companion=companion if companion is not None else CompanionClient.from_env())
        try:
            if __package__:
                from .personal_context import PersonalContext
            else:
                from personal_context import PersonalContext
            self.personal=PersonalContext(self,root)
            self.watch.notifications.personal=self.personal.reminders
        except BaseException:
            self.voice_provider.close()
            self.watch.close()
            raise

    def auth(self, header):
        return isinstance(header, str) and hmac.compare_digest(header.encode(), ("Bearer " + self.token).encode())

    def _record_terminal_alerts(self):
        # Called only while cv is held. A short SQLite timeout prevents
        # notification storage contention from blocking task execution.
        personal=getattr(self,"personal",None)
        if personal is None:return
        for tid,t in self.tasks.items():
            if tid not in self.task_alerted and t["state"] not in STATES:
                try:
                    event={**t,"state":"unconfirmed"} if t.get("outcome_unconfirmed") else t
                    if personal.reminders.record_task(self.run.name,event) and personal.automations.record_terminal(self.run.name,event):self.task_alerted.add(tid)
                    else:break
                except (OSError,sqlite3.Error):
                    # The next state change or watch poll retries, without replaying the task.
                    break
    def bump(self):
        self._record_terminal_alerts()
        self.seq += 1
        self.cv.notify_all()

    def begin_shutdown(self):
        """Fence new work, wake local workers and drain verified results briefly.

        A local file/static workflow can be stopped by this process. An
        external operation already claimed may finish independently, so allow
        its verified result during a bounded grace period and report anything
        still unresolved as unconfirmed, never as a confirmed remote stop.
        """
        with self.cv:
            if self.closing:return
            self.closing=True
            # Stop claiming new scheduled work before draining workers. Durable
            # terminal receipts can still be inserted; the next run delivers
            # any pending notice without replaying the completed task.
            manager=getattr(getattr(self,"personal",None),"automations",None)
            if manager is not None:manager.stop.set();manager.wake.set()
            changed=False
            for tid,t in self.tasks.items():
                if t["state"] in STATES and (t["kind"]=="files" or tid in self.local_workflows or t.get("mcp_call_started") is False):
                    t.update(state="cancelled",subtitle="Gateway closed; local task stopped")
                    changed=True
            if changed:self.bump()
            else:self.cv.notify_all()
            self.cv.wait_for(lambda:not self.live_workers,timeout=1.)
            changed=False
            for t in self.tasks.values():
                if t["state"] in STATES:
                    t.update(state="failed",subtitle="Gateway closed; outcome unconfirmed",outcome_unconfirmed=True)
                    changed=True
            if changed:self.bump()
            else:self.cv.notify_all()

    def snapshot(self):
        with self.cv:
            tasks = []
            for t in self.tasks.values():
                view = {k:t[k] for k in ("id","kind","state","progress","title","subtitle","shots","files")}
                view["can_resume"] = t["state"] == "paused"
                view["can_stop"] = t["state"] in STATES
                # Keep the existing native task enum; older clients ignore
                # this optional evidence flag, newer clients can distinguish
                # an unresolved remote result from confirmed task failure.
                if t.get("outcome_unconfirmed") is True:view["outcome_unconfirmed"]=True
                tasks.append(view)
            # Active-first, then most-recent terminal, bounded snapshot.
            tasks.sort(key=lambda t:(t["state"] not in STATES, t["id"] if t["state"] in STATES else -t["id"]))
            pending=self.planner.snapshot()
            approval=pending[0] if pending else None
            key=(approval["id"],approval["digest"]) if approval else None
            # Proposal expiry is lazy and may be observed by any planner call.
            # A changed approval head must never be returned with the same
            # sequence: the native ESP32/host clients ignore equal sequences.
            if self._snapshot_seq==self.seq and key!=self._snapshot_approval_key:
                self.bump()
            self._snapshot_approval_key=key
            self._snapshot_seq=self.seq
            return {"session_epoch":self.epoch,"seq":self.seq, "service":"online","status":"Local gateway", "proposal":approval,"tasks":tasks[:6],
                    "active":sum(t["state"] in STATES for t in tasks),
                    "attachments":[dict(a) for a in self.attachments.values() if a["task_id"] in {t["id"] for t in tasks[:6]}]}

    def _make_task_room(self, require_active_slot=True):
        """Archive only exited terminal tasks, never active/cancel-cleanup workers.
        Immutable artifact metadata and files remain accessible by scoped IDs."""
        if self.closing:raise APIError(503,"gateway_closing")
        if require_active_slot and sum(t["state"] in STATES or tid in self.live_workers for tid,t in self.tasks.items())>=MAX_ACTIVE:
            raise APIError(429,"task_limit")
        if len(self.tasks)>=MAX_TASKS:
            # Retry pending durable terminal receipts before eviction, even
            # without a watch notification poll. Archiving an unrecorded
            # terminal event used to drop its notification and hook forever.
            self._record_terminal_alerts()
        while len(self.tasks)>=MAX_TASKS:
            eligible=[tid for tid,t in self.tasks.items() if t["state"] not in STATES and
                      tid not in self.live_workers and tid not in self.archive_protected]
            candidate=next((tid for tid in eligible if tid in self.task_alerted),None)
            if candidate is None:
                raise APIError(429,"task_alert_backlog" if eligible else "task_limit")
            task=self.tasks[candidate]
            path=self.run/str(candidate)/".task-archive.json"
            data={"task":task,"attachment":self.attachments.get(candidate)}
            try:
                for hook in self.archive_hooks:hook(candidate)
                publish_json_archive(path,data)
            except OSError:raise APIError(503,"task_archive_failed") from None
            self.tasks.pop(candidate);self.task_alerted.discard(candidate);self.attachments.pop(candidate,None);self.companion_jobs.pop(candidate,None);self.local_workflows.discard(candidate)

    def _archived(self,tid):
        checked_id(tid)
        try:
            with (self.run/str(tid)/".task-archive.json").open(encoding="utf-8") as f:
                return json.load(f)
        except FileNotFoundError:return None
        except (OSError,ValueError):raise APIError(503,"task_archive_failed") from None

    def task_record(self,tid):
        with self.cv:
            task=self.tasks.get(tid)
            if task is None:
                old=self._archived(tid);task=old["task"] if old else None
            return copy.deepcopy(task)

    def attachment_record(self,tid):
        with self.cv:
            attach=self.attachments.get(tid)
            if attach is None and tid not in self.tasks:
                old=self._archived(tid);attach=old["attachment"] if old else None
            return copy.deepcopy(attach)

    def _start_worker(self,tid,worker,*args):
        # Caller must hold the condition until thread registration is complete.
        self.live_workers.add(tid)
        def run():
            try:worker(*args)
            finally:
                with self.cv:
                    self.live_workers.discard(tid);self.cv.notify_all()
        try:threading.Thread(target=run,daemon=True,name=f"rio-task-{tid}").start()
        except RuntimeError:
            self.live_workers.discard(tid)
            self.tasks[tid].update(state="failed",subtitle="Worker unavailable")
            self.bump()

    def _idempotent(self, operation, data, work):
        rid = data.get("request_id")
        if not isinstance(rid,str) or not REQUEST.fullmatch(rid):
            raise APIError(400,"bad_request_id")
        signature = json.dumps([operation,data],sort_keys=True,separators=(",",":"))
        with self.cv:
            prior = self.requests.lookup(rid,signature)
            if prior:
                if prior[0] != signature:
                    raise APIError(409,"request_conflict")
                if prior[1] is None:
                    raise APIError(409,"request_in_progress")
                return copy.deepcopy(prior[1])
            self.requests[rid]=(signature,None)
            try:
                result = work()
            except APIError:
                self.requests.pop(rid,None)  # Validation/retryable failure before worker start.
                raise
            self.requests[rid] = (signature,copy.deepcopy(result))
            return result

    def submit(self, data):
        if set(data) - {"request_id","kind","name","steps"}:
            raise APIError(400,"bad_fields")
        kind = data.get("kind")
        name = checked_name(data.get("name"))
        steps = data.get("steps", 10)
        if kind not in ("generate","hash","image") or type(steps) is not int or not 1 <= steps <= 20:
            raise APIError(400,"bad_task")
        if kind == "image" and not name.lower().endswith(".png"):
            raise APIError(400,"png_required")
        def start():
            self._make_task_room()
            if kind in ("hash","image"):
                try:
                    fp,_ = safe_open(self.inbox,name)
                    fp.close()
                except OSError:
                    raise APIError(404,"file_not_found") from None
            task_id = checked_id(self.next_id)
            self.next_id += 1
            taskdir = self.run / str(task_id)
            try:taskdir.mkdir(mode=0o700)
            except OSError:
                # No task or worker has been published. Report a retryable
                # admission failure instead of stranding the request ledger.
                raise APIError(503,"task_workspace_unavailable") from None
            self.tasks[task_id] = {"id":task_id,"kind":"files","state":"queued","progress":0,
                    "title":({"generate":"Generate ","hash":"Hash ","image":"Import image "}[kind]) + name,
                    "subtitle":"Queued", "shots":0,"files":0}
            self.bump()
            self._start_worker(task_id,self._worker,task_id,kind,name,steps,taskdir)
            return {"ok":True,"task_id":task_id}
        return self._idempotent("submit",data,start)

    def register_companion(self,ref,summary,client):
        """Called only by planner after an explicit watch decision and genuine companion proposal.
        The paired local operator must still approve independently before execution."""
        with self.cv:
            if self.companion_revoked:raise APIError(503,"companion_offline")
            self._make_task_room()
            if not isinstance(summary,str) or len(summary.encode("utf-8"))>55:
                raise APIError(400,"invalid_companion_summary")
            task_id=checked_id(self.next_id);self.next_id+=1
            taskdir=self.run / str(task_id);taskdir.mkdir(mode=0o700)
            self.tasks[task_id]={"id":task_id,"kind":"phone" if summary.startswith("android.") else "computer",
              "state":"queued","progress":-1,"title":summary,"subtitle":"Awaiting local operator approval","shots":0,"files":0}
            self.companion_jobs[task_id]={"stop":False}
            self.bump()
            self._start_worker(task_id,self._companion_worker,task_id,ref,client,taskdir)
        return task_id

    def _publish_companion_task(self,task_id,state,subtitle,progress=-1,attachment=None,*,outcome_unconfirmed=False):
        """One publication point for both companion transports.
        The worker authenticates and validates the result first. Terminal states
        cannot be reopened by stale status or error responses; attachment metadata
        becomes visible atomically with the terminal task state.
        """
        with self.cv:
            t=self.tasks.get(task_id)
            if t is None or task_id not in self.companion_jobs or t["state"] not in STATES:
                return False
            if state not in ("queued","running","completed","failed","cancelled"):
                return False
            if outcome_unconfirmed and (state!="failed" or attachment is not None):return False
            if state=="queued" and t["state"]!="queued":
                return False
            if state in STATES and self.companion_jobs[task_id]["stop"]:
                # Stale poll responses must not erase the owner's stop receipt.
                subtitle="Stop requested; awaiting companion"
            if attachment is not None:
                if state in STATES or attachment.get("task_id")!=task_id or task_id in self.attachments:
                    return False
                self.attachments[task_id]=attachment
                t.update(shots=int(attachment["is_image"]),files=int(not attachment["is_image"]))
            if outcome_unconfirmed:t["outcome_unconfirmed"]=True
            if attachment is not None or outcome_unconfirmed or (t["state"],t["subtitle"],t["progress"])!=(state,subtitle,progress):
                t.update(state=state,subtitle=subtitle,progress=progress);self.bump()
            return True

    def _companion_worker(self,task_id,ref,client,taskdir):
        # No arbitrary shell or automatic remote approval. Execute once only after
        # the independently authenticated local operator approved the exact digest.
        execution_sent=False;execution_observed=False;stop_sent=False;deadline=time.monotonic()+180
        def publish(state,subtitle,progress=-1,*,outcome_unconfirmed=False):
            return self._publish_companion_task(task_id,state,subtitle,progress,outcome_unconfirmed=outcome_unconfirmed)
        def interrupted(timeout=False):
            # Claiming execution is the uncertainty boundary: the client may
            # have sent the operation even when its response never arrives.
            if execution_sent or execution_observed:
                publish("failed","Companion result unconfirmed; "+("status timeout" if timeout else "check locally"),outcome_unconfirmed=True)
            else:
                publish("failed","Companion "+("status timeout" if timeout else "unavailable")+" before execution; check locally")
        try:
            while time.monotonic()<deadline:
                with self.cv:
                    if self.tasks[task_id]["state"] not in STATES or (self.closing and not execution_sent):return
                    wants_stop=self.companion_jobs[task_id]["stop"]
                if wants_stop and not stop_sent:
                    stop_sent=True;p=client.stop(ref)
                else:p=client.status(ref)
                state=p["status"]
                execution_observed=execution_observed or state in ("running","succeeded")
                if state=="approved" and not execution_sent and not wants_stop:
                    # Status was obtained outside the lock. Claim execution only
                    # if cancellation has not won while that poll was in flight.
                    with self.cv:
                        if self.closing:return
                        if self.companion_jobs[task_id]["stop"]:continue
                        execution_sent=True
                        if not publish("running","Operator approved; executing"):return
                    p=client.execute(ref);state=p["status"]
                    execution_observed=execution_observed or state in ("running","succeeded")
                if state=="succeeded":
                    with self.cv:
                        if self.tasks[task_id]["state"] not in STATES:return
                    if p["action"]["kind"]=="pc.capture_rios_frame":
                        raw,_meta=client.artifact(ref);validate_png(raw);name="companion-frame.png";is_image=True
                    else:
                        raw=json.dumps(p.get("result",{}),ensure_ascii=False,indent=2).encode("utf-8");name="companion-result.json";is_image=False
                        if len(raw)>MAX_FILE:raise APIError(413,"attachment_limit")
                    with self.cv:
                        if self.tasks[task_id]["state"] not in STATES:return
                        info=publish_verified_artifact(taskdir/name,raw)
                        attachment={"id":task_id,"task_id":task_id,"is_image":is_image,"name":name,
                            "size":len(raw),"sha256":hashlib.sha256(raw).hexdigest(),"mime":"image/png" if is_image else "application/json"}
                        if not self._publish_companion_task(task_id,"completed","Verified companion result",100,attachment):
                            discard_owned_artifact(taskdir/name,info)
                    return
                if state in ("cancelled","rejected","expired"):
                    publish("cancelled","Companion "+state);return
                if state=="failed":
                    publish("failed","Companion reported failure");return
                if state=="running":publish("running","Companion executing")
                elif state=="proposed":publish("queued","Awaiting local operator approval")
                with self.cv:self.cv.wait(timeout=.4)
            interrupted(timeout=True)
        except (CompanionClientError,APIError,OSError,ValueError,KeyError,TypeError):
            interrupted()

    def action(self,data):
        if set(data) != {"request_id","action","task_id","session_epoch"}:
            raise APIError(400,"bad_fields")
        if type(data["session_epoch"]) is not int or data["session_epoch"] != self.epoch:
            raise APIError(409,"session_mismatch")
        task_id, action = checked_id(data["task_id"]), data["action"]
        if not isinstance(action,str) or action not in ("pause","resume","cancel"):
            raise APIError(400,"bad_action")
        def update():
            if self.closing:raise APIError(503,"gateway_closing")
            t = self.tasks.get(task_id)
            if not t:
                raise APIError(404,"task_not_found")
            state = t["state"]
            if task_id in self.companion_jobs:
                if action!="cancel" or state not in STATES:raise APIError(409,"invalid_transition")
                self.companion_jobs[task_id]["stop"]=True
                t["subtitle"]="Stop requested; awaiting companion";self.bump()
                return {"ok":True,"task_id":task_id,"state":state}
            if action=="pause" and state in ("queued","running"):
                new = "paused"
            elif action=="resume" and state=="paused":
                new = "running"
            elif action=="cancel" and state in STATES:
                if t.get("mcp_call_started") is True:
                    # Stop the local wait/subprocess, not an operation the
                    # external tool may already have performed.
                    t.update(state="failed",subtitle="MCP stop requested; result unconfirmed",outcome_unconfirmed=True)
                    self.bump()
                    return {"ok":True,"task_id":task_id,"state":"failed","outcome_unconfirmed":True}
                new = "cancelled"
            else:
                raise APIError(409,"invalid_transition")
            t["state"] = new
            t["subtitle"] = new.capitalize()
            self.bump()
            return {"ok":True,"task_id":task_id,"state":new}
        return self._idempotent("action",data,update)

    def _ready(self, task_id):
        with self.cv:
            t = self.tasks[task_id]
            while t["state"] == "paused":
                self.cv.wait()
            if t["state"] not in STATES:
                return False
            if t["state"] == "queued":
                t["state"] = "running"
                self.bump()
            return True

    def _advance(self,task_id,n,total):
        with self.cv:
            t = self.tasks[task_id]
            if t["state"] == "running":
                t["progress"] = min(99, 100*n//max(1,total))
                t["subtitle"] = f"{n}/{total} blocks processed"
                self.bump()

    def _worker(self, task_id,kind,name,steps,taskdir):
        part = taskdir / ".partial"
        filename = name if kind in ("generate","image") else name + ".sha256"
        # hash report extension may exceed the user name limit only internally.
        info=None;expected=hashlib.sha256();expected_size=0
        def write(out,chunk):
            nonlocal expected_size
            if out.write(chunk)!=len(chunk):raise OSError("incomplete local artifact write")
            expected.update(chunk);expected_size+=len(chunk)
        try:
            if not self._ready(task_id):
                return
            digest=hashlib.sha256()
            if kind=="generate":
                with part.open("xb") as out:
                    info=os.fstat(out.fileno())
                    for step in range(steps):
                        if not self._ready(task_id):
                            return
                        chunk = (f"RiOS task {task_id:08d} block {step:02d}\n".encode()*2048)[:BLOCK]
                        write(out,chunk)
                        self._advance(task_id,step+1,steps)
                        time.sleep(self.delay)
            elif kind=="image":
                fp,length=safe_open(self.inbox,name)
                processed=0
                with fp,part.open("xb") as out:
                    info=os.fstat(out.fileno())
                    while True:
                        if not self._ready(task_id):
                            return
                        chunk=fp.read(BLOCK)
                        if not chunk:
                            break
                        processed += len(chunk)
                        if processed > MAX_FILE:
                            raise APIError(400,"invalid_file")
                        write(out,chunk)
                        self._advance(task_id,processed,length)
                        time.sleep(self.delay)
            else:
                fp,length = safe_open(self.inbox,name)
                processed=0
                with fp:
                    while True:
                        if not self._ready(task_id):
                            return
                        chunk=fp.read(BLOCK)
                        if not chunk:
                            break
                        processed+=len(chunk)
                        if processed > MAX_FILE:
                            raise APIError(400,"invalid_file")
                        digest.update(chunk)
                        self._advance(task_id,processed,length)
                        time.sleep(self.delay)
                with part.open("xb") as out:
                    info=os.fstat(out.fileno())
                    write(out,f"{digest.hexdigest()}  {name}\n".encode())
            # Compare the actual on-disk bytes to the intended output, not
            # just a checksum newly computed from possibly damaged bytes.
            with part.open("rb") as f:
                if not _same_artifact(info,os.fstat(f.fileno())):raise OSError("local artifact changed")
                raw=f.read(MAX_FILE+1)
            intended_sha=expected.hexdigest()
            if len(raw)!=expected_size or len(raw)>MAX_FILE or hashlib.sha256(raw).hexdigest()!=intended_sha:
                raise OSError("local artifact write verification failed")
            if kind=="image":validate_png(raw)
            with self.cv:
                t=self.tasks[task_id]
                while t["state"]=="paused":
                    self.cv.wait()
                if t["state"] not in STATES:
                    return
                if not _same_artifact(info,part.lstat()):raise OSError("local artifact changed")
                final=taskdir/filename
                os.link(part,final)
                try:part.unlink()
                except BaseException:
                    discard_owned_artifact(final,info)
                    raise
                aid=task_id # one attachment per task, stable and unique in the process
                self.attachments[aid]={"id":aid,"task_id":task_id,"is_image":kind=="image","name":filename,
                    "size":expected_size,"sha256":intended_sha}
                t.update(state="completed",progress=100,subtitle="Verified file ready",shots=int(kind=="image"),files=int(kind!="image"))
                self.bump()
        except (OSError,APIError):
            with self.cv:
                t=self.tasks[task_id]
                if t["state"] in STATES:
                    t.update(state="failed",subtitle="File operation failed")
                    self.bump()
        finally:
            discard_owned_artifact(part,info)

    def attachment(self,task_id,aid):
        with self.cv:
            a=self.attachment_record(task_id) if task_id==aid else None
            if not a or a["task_id"]!=task_id:
                raise APIError(404,"attachment_not_found")
            a=dict(a)
        # Resolve through internally generated private run/task folders, never request path.
        path=self.run / str(task_id) / a["name"]
        if path.is_symlink():
            raise APIError(409,"attachment_integrity")
        try:
            fd=os.open(path,os.O_RDONLY | getattr(os,"O_NOFOLLOW",0) | getattr(os,"O_NONBLOCK",0))
            with os.fdopen(fd,"rb") as f:
                if not stat.S_ISREG(os.fstat(f.fileno()).st_mode):
                    raise APIError(409,"attachment_integrity")
                raw=f.read(MAX_FILE+1)
        except OSError:
            raise APIError(409,"attachment_integrity") from None
        if len(raw)!=a["size"] or not hmac.compare_digest(hashlib.sha256(raw).hexdigest(),a["sha256"]):
            raise APIError(409,"attachment_integrity")
        return a,raw

    def voice(self,operation,rid,epoch,content,params=None):
        if str(epoch)!=str(self.epoch):
            raise APIError(409,"session_mismatch")
        if not isinstance(rid,str) or not REQUEST.fullmatch(rid):
            raise APIError(400,"bad_request_id")
        signature=json.dumps([operation,hashlib.sha256(content).hexdigest(),params],sort_keys=True)
        with self.cv:
            prior=self.requests.lookup(rid,signature)
            if prior:
                if prior[0]!=signature: raise APIError(409,"request_conflict")
                if prior[1] is None: raise APIError(409,"request_in_progress")
                if rid in self.voice_cache: return self.voice_cache[rid]
                if isinstance(prior[1],APIError):raise APIError(prior[1].status,prior[1].code)
                raise APIError(409,"replay_expired")
            # Prior receipts remain authoritative during shutdown, but no
            # new voice request may claim a provider once closing begins.
            if self.closing:raise APIError(503,"gateway_closing")
            callback=self.voice_provider.callback(operation,self.provider)
            if not callable(callback):
                raise APIError(503,"provider_offline")
            if self.voice_active: raise APIError(409,"voice_busy")
            self.requests[rid]=(signature,None)
            self.voice_active=True
        try:
            try:
                result=callback(content) if operation=="asr" else callback(content.decode("utf-8"),getattr(self,"watch_voice",params["voice_id"]),params["format"])
                if operation=="asr":
                    if (not isinstance(result,dict) or result.get("ok") is not True
                        or not valid_voice_transcript(result.get("text"))
                        or type(result.get("duration_ms")) is not int or not 0<=result["duration_ms"]<=16000):
                        raise APIError(502,"provider_error")
                elif not isinstance(result,bytes) or not result or len(result)>MAX_TTS+44:
                    raise APIError(502,"provider_error")
                # Serialize/size the ASR result inside the error receipt
                # boundary. Invalid Unicode or JSON must not strand this
                # exact request forever as in-progress after a provider call.
                size=len(result) if isinstance(result,bytes) else context_size(result)
                if size>VOICE_CACHE_MAX:raise APIError(502,"provider_error")
            except Exception as exc:
                with self.cv:
                    try:
                        self.requests.finish_reserved(rid,signature,APIError(exc.status,exc.code) if isinstance(exc,APIError) else APIError(502,"provider_error"))
                    except Exception:
                        pass
                if isinstance(exc,APIError): raise
                raise APIError(502,"provider_error") from None
            with self.cv:
                self.requests.finish_reserved(rid,signature,"voice_done")
                while self.voice_cache and self.voice_cache_bytes+size>VOICE_CACHE_MAX:
                    oldest=next(iter(self.voice_cache))
                    value=self.voice_cache.pop(oldest)
                    self.voice_cache_bytes-=len(value) if isinstance(value,bytes) else context_size(value)
                self.voice_cache[rid]=result
                self.voice_cache_bytes+=size
            return result
        finally:
            with self.cv:
                self.voice_active=False

    def chat(self,data):
        if set(data)-{"request_id","message","conversation_id"} or not isinstance(data.get("message"),str) or not 1<=len(data["message"])<=4096:
            raise APIError(400,"bad_message")
        try:
            data["message"].encode("utf-8")
        except UnicodeEncodeError:
            raise APIError(400,"bad_message") from None
        rid=data.get("request_id")
        cid=data.get("conversation_id","default")
        if not isinstance(rid,str) or not REQUEST.fullmatch(rid) or not isinstance(cid,str) or not REQUEST.fullmatch(cid):
            raise APIError(400,"bad_request_id")
        signature=json.dumps(["chat",data],sort_keys=True)
        message={"role":"user","content":data["message"]}
        with self.cv:
            prior=self.requests.lookup(rid,signature)
            if prior:
                if prior[0]!=signature:
                    raise APIError(409,"request_conflict")
                if prior[1] is None:
                    raise APIError(409,"request_in_progress")
                if isinstance(prior[1],APIError):raise APIError(prior[1].status,prior[1].code)
                return copy.deepcopy(prior[1])
            if not self.provider.endpoint:
                raise APIError(503,"provider_offline")
            if cid in self.chat_busy:
                raise APIError(409,"conversation_busy")
            if cid not in self.conversations and len(self.conversations)>=16:
                evict=next((c for c in self.conversations if c not in self.chat_busy),None)
                if evict is None:raise APIError(429,"conversation_busy")
                self.conversations.pop(evict)
            messages=bounded_context(self.conversations.get(cid,[]),message)
            self.requests[rid]=(signature,None)
            self.conversations.setdefault(cid,[])
            self.conversations.move_to_end(cid)
            self.chat_busy.add(cid)
        try:
            text=self.provider.chat(messages)
            if not isinstance(text,str) or not text or len(text)>8192 or "\0" in text:
                raise APIError(502,"provider_error")
            result={"ok":True,"text":text}
            # Validate/size the UTF-8 history before committing the receipt.
            history=bounded_history(messages+[{"role":"assistant","content":text}])
            with self.cv:
                self.requests.finish_reserved(rid,signature,result)
                self.conversations[cid]=history
            return result
        except Exception as exc:
            code=exc.code if isinstance(exc,APIError) else "provider_error"
            status=exc.status if isinstance(exc,APIError) else 502
            with self.cv:
                try:
                    self.requests.finish_reserved(rid,signature,APIError(status,code))
                except Exception:
                    pass
            raise APIError(status,code) from None
        finally:
            with self.cv:
                self.chat_busy.discard(cid)

def context_size(messages):
    return len(json.dumps(messages,ensure_ascii=False).encode("utf-8"))

def bounded_context(history,message):
    messages=list(history[-14:])+[message]
    while len(messages)>1 and context_size(messages)>24576:
        messages=messages[2:]
    return messages

def bounded_history(history):
    messages=list(history[-16:])
    while messages and context_size(messages)>32768:
        messages=messages[2:]
    return messages

def validate_png(raw):
    try:
        from PIL import Image
    except ImportError:
        raise APIError(503,"image_support_offline") from None
    try:
        if len(raw)>MAX_FILE or not raw.startswith(b"\x89PNG\r\n\x1a\n"):
            raise ValueError("invalid PNG")
        with Image.open(io.BytesIO(raw)) as image:
            if image.format!="PNG" or image.width*image.height>4_000_000 or image.width>2048 or image.height>2048 or getattr(image,"n_frames",1)!=1:
                raise ValueError("invalid dimensions")
            image.verify()
    except (ValueError,OSError,Image.DecompressionBombError):
        raise APIError(400,"invalid_png") from None

def preview_rgb565(raw):
    validate_png(raw)
    from PIL import Image
    try:
        with Image.open(io.BytesIO(raw)) as source:
            src=source.convert("RGBA")
            src.thumbnail((160,160),Image.Resampling.LANCZOS)
            canvas=Image.new("RGB",(160,160),"black")
            canvas.paste(src,((160-src.width)//2,(160-src.height)//2),src)
            return b"".join(struct.pack("<H",((r>>3)<<11)|((g>>2)<<5)|(b>>3)) for r,g,b in (canvas.get_flattened_data() if hasattr(canvas,"get_flattened_data") else canvas.getdata()))
    except (ValueError,OSError):
        raise APIError(400,"invalid_png") from None

def read_request_payload(handler, content_type, minimum, maximum, required_error):
    """Read precisely one unambiguous length-delimited request body.

    All mutations (including approval decisions) must see the same complete
    payload as the sender. Reject duplicate lengths/content types and any
    Transfer-Encoding header, even an empty one, before reading a body.
    """
    types=handler.headers.get_all("Content-Type", [])
    if (handler.headers.get_all("Transfer-Encoding") is not None or
        len(types)!=1 or types[0].split(";",1)[0].strip().lower()!=content_type):
        raise APIError(415,required_error)
    lengths=handler.headers.get_all("Content-Length", [])
    if len(lengths)!=1 or not re.fullmatch(r"[0-9]+", lengths[0].strip()):
        raise APIError(400,"bad_length")
    # Bound conversion as well as payload. Leading zeroes are legal.
    digits=lengths[0].strip().lstrip("0") or "0"
    if len(digits)>len(str(maximum)):
        raise APIError(413,"body_limit")
    length=int(digits)
    if not minimum<=length<=maximum:
        raise APIError(413,"body_limit")
    raw=handler.rfile.read(length)
    if len(raw)!=length:
        raise APIError(400,"bad_length")
    return raw

def decode_request_json(handler,maximum=MAX_BODY,required_error="json_required"):
    """Strict UTF-8 JSON and unambiguous framing for every gateway mutation."""
    raw=read_request_payload(handler,"application/json",1,maximum,required_error)
    def object_pairs(pairs):
        out={}
        for key,value in pairs:
            if key in out:raise ValueError("duplicate JSON key")
            out[key]=value
        return out
    def no_constant(_value):
        raise ValueError("nonfinite JSON number")
    try:
        data=json.loads(raw.decode("utf-8"),object_pairs_hook=object_pairs,parse_constant=no_constant)
        if type(data) is not dict:
            raise ValueError("expected object")
        # Reject escaped unpaired surrogates and float overflow (1e999), not
        # just literal NaN/Infinity. This prevents malformed provider payloads
        # and avoids a later response-encoding failure after state mutation.
        json.dumps(data,ensure_ascii=False,allow_nan=False).encode("utf-8")
    except UnicodeEncodeError:
        # Preserve the existing v1 chat/TTS text-validation error contract.
        code={"/v1/chat":"bad_message","/v1/tts":"bad_voice"}.get(handler.path,"bad_json")
        raise APIError(400,code) from None
    except (ValueError,UnicodeError,RecursionError):
        raise APIError(400,"bad_json") from None
    return data

class Handler(BaseHTTPRequestHandler):
    server_version="RiOSGateway/0.1.0"
    sys_version=""
    def setup(self):
        super().setup()
        self.connection.settimeout(30)
    def log_message(self,*args):
        pass
    def send_json(self,status,value):
        self.send_payload(status,json.dumps(value,ensure_ascii=False,separators=(",",":")).encode(),"application/json")
    def send_payload(self,status,body,ctype,headers=None):
        self.send_response(status)
        self.send_header("Content-Type",ctype)
        self.send_header("Content-Length",str(len(body)))
        self.send_header("Cache-Control","no-store")
        self.send_header("X-Content-Type-Options","nosniff")
        for k,v in (headers or {}).items():
            self.send_header(k,v)
        self.end_headers()
        self.wfile.write(body)
    def data(self):
        return decode_request_json(self)
    def wav_data(self):
        raw=read_request_payload(self,"audio/wav",44,MAX_ASR,"wav_required")
        wav_duration(raw)
        return raw
    def route(self,method):
        gateway=self.server.gateway
        try:
            if method=="POST" and (notice:=re.fullmatch(r"/v1/agent-notify/([a-z-]{1,24})",self.path)):
                if __package__:
                    from .agent_notices import authorized
                else:
                    from agent_notices import authorized
                if self.headers.get("Origin") is not None:raise APIError(403,"browser_origin_not_allowed")
                if not authorized(gateway.agent_notice_tokens,notice[1],self.headers.get("Authorization")):
                    raise APIError(401,"unauthorized")
                try:result=gateway.personal.reminders.record_external(notice[1],self.data())
                except sqlite3.Error:raise APIError(503,"personal_storage_unavailable") from None
                self.send_json(200,result);return
            if not gateway.auth(self.headers.get("Authorization")):
                raise APIError(401,"unauthorized")
            path=self.path
            if method=="GET" and path=="/v1/snapshot":
                self.send_json(200,gateway.snapshot())
            elif path=="/v1/skills/status":
                if self.headers.get("X-RIO-Session")!=str(gateway.epoch):raise APIError(409,"session_mismatch")
                if self.headers.get("Origin"):raise APIError(403,"browser_origin_not_allowed")
                if method!="GET":raise APIError(405,"method_not_allowed")
                from gateway.owner_skills import status
                self.send_json(200,{"ok":True,**status()})
            elif path.startswith("/v1/personal/"):
                if self.headers.get("X-RIO-Session")!=str(gateway.epoch):raise APIError(409,"session_mismatch")
                if self.headers.get("Origin"):raise APIError(403,"browser_origin_not_allowed")
                try:result=gateway.personal.handle(method,path,self.data() if method=="POST" else None)
                except sqlite3.Error:raise APIError(503,"personal_storage_unavailable") from None
                self.send_json(200,result)
            elif path.startswith("/v1/watch/") and path not in ("/v1/watch/profile","/v1/watch/action"):
                if self.headers.get("X-RIO-Session")!=str(gateway.epoch):
                    raise APIError(409,"session_mismatch")
                if method=="GET" and path in ("/v1/watch/snapshot","/v1/watch/notifications"):
                    with gateway.cv:gateway._record_terminal_alerts()
                try:
                    response=gateway.watch.handle(method,path,self.data() if method=="POST" else None,authenticated=True)
                except ServiceError as exc:
                    raise APIError(exc.status,exc.code) from None
                if method=="GET" and path=="/v1/watch/snapshot":
                    # Native connector discovery is a local projection only. Never
                    # contact a provider or expose scopes, account IDs or credentials.
                    providers=("github","gmail","calendar","drive")
                    states={"not_configured","unverified","verified","reauthorize_required"}
                    connector_status={name:"unavailable" for name in providers}
                    registry=getattr(gateway,"connector_registry",None)
                    if registry is not None and not self.headers.get("Origin"):
                        try:
                            status=registry.status()
                            for name in providers:
                                value=status[name]["connection_state"]
                                if value in states:connector_status[name]=value
                        except (KeyError,TypeError,AttributeError,ValueError):
                            connector_status={name:"unavailable" for name in providers}
                    connector_status["mcp"]="unavailable"
                    if not self.headers.get("Origin"):
                        try:
                            from gateway.mcp_stdio import watch_state
                            connector_status["mcp"]=watch_state(gateway)
                        except ImportError:pass
                    response["connectors"]=connector_status
                    if not self.headers.get("Origin"):
                        from gateway.owner_skills import watch_status
                        response["skills"]=watch_status(gateway)
                        response["automations"]=gateway.personal.automations.watch_summary()
                        overview=gateway.planner.watch_ui_summary()
                        try:overview["memory"]=gateway.personal.memory.watch_summary()
                        except (OSError,sqlite3.Error,ValueError):overview["memory"]={"available":False}
                        try:overview["schedules"]=gateway.personal.automations.watch_details()
                        except (OSError,sqlite3.Error,ValueError):overview["schedules"]=[]
                        try:overview["quiet"]=gateway.personal.reminders.quiet()
                        except (sqlite3.Error,OSError,ValueError):pass
                        response["agent_ui"]=overview

                        try:response["offline_cues"]=gateway.personal.reminders.offline_plan()
                        except (sqlite3.Error,OSError,ValueError):response["offline_cues"]={"status":"unavailable"}
                    else:
                        response["skills"]={"state":"unavailable","aliases":[],"truncated":False}
                        response["automations"]={"status":"unavailable"}
                        response["offline_cues"]={"status":"unavailable"}
                self.send_json(200,response)
            elif method=="POST" and path=="/v1/tasks":
                # Like other epoch-scoped mutations, reject old (or absent)
                # sessions before creating a task under a reused numeric ID.
                if self.headers.get_all("X-RIO-Session")!=[str(gateway.epoch)]:
                    raise APIError(409,"session_mismatch")
                self.send_json(201,gateway.submit(self.data()))
            elif method=="POST" and path=="/v1/actions":
                self.send_json(200,gateway.action(self.data()))
            elif method=="POST" and path=="/v1/asr":
                raw=self.wav_data()
                result=gateway.voice("asr",self.headers.get("X-Request-ID"),self.headers.get("X-RIO-Session"),raw)
                self.send_json(200,result)
            elif method=="POST" and path=="/v1/tts":
                data=self.data()
                if set(data)!={"request_id","session_epoch","text","voice_id","format"}:
                    raise APIError(400,"bad_fields")
                text=data["text"]; voice=data["voice_id"]; fmt=data["format"]
                if (not isinstance(text,str) or not text.strip() or len(text)>512
                    or voice not in ("stella","tide") or fmt not in ("wav","pcm")
                    or type(data["session_epoch"]) is not int):
                    raise APIError(400,"bad_voice")
                try:
                    encoded_text=text.encode("utf-8")
                except UnicodeEncodeError:
                    raise APIError(400,"bad_voice") from None
                raw=gateway.voice("tts",data["request_id"],data["session_epoch"],encoded_text,{"voice_id":voice,"format":fmt})
                self.send_payload(200,raw,"audio/wav" if fmt=="wav" else "application/octet-stream",
                    {"X-Sample-Rate":"24000","X-Channels":"1","X-Bits-Per-Sample":"16","X-SHA256":hashlib.sha256(raw).hexdigest()})
            elif method=="POST" and path=="/v1/watch/action":
                if self.headers.get("X-RIO-Session")!=str(gateway.epoch):raise APIError(409,"session_mismatch")
                if self.headers.get("Origin") is not None:raise APIError(403,"browser_origin_not_allowed")
                from gateway.watch_profile import configure_action
                try:result=configure_action(gateway.planner,self.data())
                except Exception:raise APIError(400,"watch_action_rejected") from None
                self.send_json(200,result)
            elif method=="POST" and path=="/v1/watch/profile":
                if self.headers.get_all("X-RIO-Session")!=[str(gateway.epoch)]:
                    raise APIError(409,"session_mismatch")
                if self.headers.get("Origin") is not None:raise APIError(403,"browser_origin_not_allowed")
                if __package__:
                    from .watch_profile import configure
                else:
                    from watch_profile import configure
                data=self.data()
                try:
                    configured=configure(gateway.planner,data)
                except APIError:raise
                except Exception:
                    raise APIError(400,"profile_rejected") from None
                self.send_json(200,configured)
            elif method=="POST" and path=="/v1/plan":
                self.send_json(200,gateway.planner.plan(self.data()))
            elif method=="POST" and path=="/v1/plan/async":
                res=gateway.planner.plan_async(self.data())
                self.send_json(202 if res.get("status")=="accepted" else 200,res)
            elif method=="GET" and (run:=re.fullmatch(r"/v1/plan/async/([A-Za-z0-9_.-]{1,80})",path)):
                if self.headers.get("X-RIO-Session")!=str(gateway.epoch):raise APIError(409,"session_mismatch")
                self.send_json(200,gateway.planner.plan_async_status(run[1],gateway.epoch))
            elif method=="GET" and path=="/v1/policy/trust":
                if self.headers.get("X-RIO-Session")!=str(gateway.epoch):
                    raise APIError(409,"session_mismatch")
                self.send_json(200,gateway.planner.trust_policy())
            elif method=="POST" and path=="/v1/policy/trust":
                if self.headers.get("X-RIO-Session")!=str(gateway.epoch):
                    raise APIError(409,"session_mismatch")
                self.send_json(200,gateway.planner.set_trust_policy(self.data()))
            elif method=="POST" and path=="/v1/plan/cancel":
                if self.headers.get("X-RIO-Session")!=str(gateway.epoch):
                    raise APIError(409,"session_mismatch")
                self.send_json(200,gateway.planner.cancel(self.data()))
            elif method=="GET" and (run:=re.fullmatch(r"/v1/plan/runs/([A-Za-z0-9_.-]{1,80})",path)):
                if self.headers.get("X-RIO-Session")!=str(gateway.epoch):raise APIError(409,"session_mismatch")
                self.send_json(200,gateway.planner.pi_run_status(run[1],gateway.epoch))
            elif method=="GET" and (proposal:=re.fullmatch(r"/v1/proposals/([0-9]{1,10})",path)):
                if self.headers.get("X-RIO-Session")!=str(gateway.epoch):raise APIError(409,"session_mismatch")
                self.send_json(200,gateway.planner.get(checked_id(int(proposal[1])),gateway.epoch))
            elif method=="POST" and (proposal:=re.fullmatch(r"/v1/proposals/([0-9]{1,10})/decision",path)):
                self.send_json(200,gateway.planner.decide(checked_id(int(proposal[1])),self.data()))
            elif method=="POST" and path=="/v1/chat":
                if self.headers.get("X-RIO-Session")!=str(gateway.epoch):
                    raise APIError(409,"session_mismatch")
                response=gateway.chat(self.data())
                self.send_json(200,response)
            elif method=="GET" and (m:=re.fullmatch(r"/v1/tasks/([0-9]{1,10})/attachments/([0-9]{1,10})(/preview)?",path)):
                if self.headers.get("X-RIO-Session") != str(gateway.epoch):
                    raise APIError(409,"session_mismatch")
                a,raw=gateway.attachment(checked_id(int(m[1])),checked_id(int(m[2])))
                if m[3]:
                    if not a["is_image"]:
                        raise APIError(400,"not_image")
                    raw=preview_rgb565(raw)
                    self.send_payload(200,raw,"application/octet-stream",{"X-SHA256":hashlib.sha256(raw).hexdigest(),"X-Width":"160","X-Height":"160"})
                else:
                    self.send_payload(200,raw,"application/octet-stream",{"X-SHA256":a["sha256"]})
            else:
                raise APIError(404,"not_found")
        except APIError as e:
            self.send_json(e.status,{"ok":False,"error":e.code})
        except (OSError,TimeoutError):
            self.close_connection=True
    def do_GET(self):
        self.route("GET")
    def do_POST(self):
        self.route("POST")

class RiOSServer(ThreadingHTTPServer):
    def server_close(self):
        if getattr(self,"gateway",None):
            self.gateway.begin_shutdown()
            personal=getattr(self.gateway,"personal",None)
            manager=getattr(personal,"automations",None)
            if manager is not None:manager.close()
            voice=getattr(self.gateway,"voice_provider",None)
            if callable(getattr(voice,"close",None)):voice.close()
            self.gateway.watch.close()
            planner=getattr(self.gateway,"planner",None)
            if planner:
                with planner.lock:providers=[p.get("provider") for p in planner.profiles.values()]
                for provider in providers:
                    if callable(getattr(provider,"close",None)):provider.close()
        super().server_close()

def serve(workspace,token,port=8765,provider=None,step_delay=.12,planner_provider=None,companion=None):
    # Default listener is loopback-only and never opens a LAN port implicitly.
    server=RiOSServer(("127.0.0.1",port),Handler)
    try:
        server.daemon_threads=True
        server.gateway=Gateway(workspace,token,provider,step_delay,planner_provider,companion)
        return server
    except BaseException:
        server.server_close();raise

class RiOSTLSServer(RiOSServer):
    def __init__(self,address,handler,context):
        self.context=context;self.slots=threading.BoundedSemaphore(16)
        super().__init__(address,handler)
    def process_request(self,request,client_address):
        if not self.slots.acquire(blocking=False):
            self.shutdown_request(request);return
        try:super().process_request(request,client_address)
        except BaseException:self.slots.release();raise
    def process_request_thread(self,request,client_address):
        wrapped=None
        try:
            request.settimeout(5)
            wrapped=self.context.wrap_socket(request,server_side=True)
            super().process_request_thread(wrapped,client_address)
        except (OSError,ssl.SSLError):
            self.shutdown_request(wrapped or request)
        finally:self.slots.release()

def serve_tls(workspace,token,address,certfile,keyfile,port=8765,provider=None,step_delay=.12,planner_provider=None,companion=None):
    """Explicit owner-operated private LAN TLS listener. No public/any-address bind.
    Owner must provision a CA/SAN matching the selected host; clients must verify it."""
    try: addr=ipaddress.IPv4Address(address)
    except ValueError: raise ValueError("TLS bind requires explicit IPv4 address") from None
    allowed=addr.is_loopback or any(addr in ipaddress.IPv4Network(n) for n in ("10.0.0.0/8","172.16.0.0/12","192.168.0.0/16"))
    if not allowed: raise ValueError("TLS bind requires explicit private LAN or loopback address")
    if not certfile or not keyfile:raise ValueError("TLS certificate and private key are required")
    if len(token)<32:raise ValueError("Private LAN TLS requires a strong (at least 32-character) paired token")
    context=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER);context.minimum_version=ssl.TLSVersion.TLSv1_2
    context.load_cert_chain(certfile,keyfile)
    server=RiOSTLSServer((str(addr),port),Handler,context)
    try:
        server.daemon_threads=True
        server.gateway=Gateway(workspace,token,provider,step_delay,planner_provider,companion)
        return server
    except BaseException:
        server.server_close();raise

def main():
    p=argparse.ArgumentParser()
    p.add_argument("--workspace",required=True)
    p.add_argument("--port",type=int,default=8765)
    p.add_argument("--tls-bind",help="Explicit private LAN address (requires cert/key and strong token)")
    p.add_argument("--tls-cert");p.add_argument("--tls-key")
    args=p.parse_args()
    if any((args.tls_bind,args.tls_cert,args.tls_key)) and not all((args.tls_bind,args.tls_cert,args.tls_key)):p.error("all --tls-bind, --tls-cert, --tls-key are required")
    provider=provider_from_environment()
    token=os.getenv("RIO_GATEWAY_TOKEN","")
    server=(serve_tls(args.workspace,token,args.tls_bind,args.tls_cert,args.tls_key,args.port,provider) if args.tls_bind else serve(args.workspace,token,args.port,provider))
    with server:
        if args.tls_bind:print("RiOS gateway on https://"+args.tls_bind+":"+str(server.server_address[1]),flush=True)
        else:print("RiOS gateway on http://127.0.0.1:"+str(server.server_address[1]),flush=True)
        server.serve_forever()
if __name__=="__main__":
    main()

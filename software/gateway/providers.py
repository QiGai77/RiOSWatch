#!/usr/bin/env python3
"""External LLM and speech provider clients for the RiOS gateway."""
import http.client
import json
import os
import secrets
import sys
import threading
import time
import urllib.error
import urllib.parse
import urllib.request
from pathlib import Path

_SOFTWARE_DIR = str(Path(__file__).resolve().parents[1])
if _SOFTWARE_DIR not in sys.path:
    sys.path.insert(0, _SOFTWARE_DIR)

from gateway.http_utils import (
    APIError,
    MAX_TTS,
    NoRedirect,
    provider_response_length,
    register_gateway_module,
    strict_provider_json,
    valid_voice_transcript,
    wav_duration,
    wav_from_pcm,
)

register_gateway_module(__name__, "providers")

DS_BASE = "https://api.deepseek.com"


def _ds_base():
    for name in ("gateway.rio_gateway", "rio_gateway"):
        mod = sys.modules.get(name)
        if mod is not None:
            patched = getattr(mod, "DS_BASE", None)
            if patched and patched != DS_BASE:
                return patched
    return DS_BASE


class Provider:
    def __init__(self, endpoint="", model="", token=""):
        self.endpoint = endpoint
        self.model = model
        self.token = token
        if any((endpoint, model, token)) and not all((endpoint, model, token)):
            raise ValueError("provider needs endpoint, model and token")
        if endpoint:
            url = urllib.parse.urlsplit(endpoint)
            if (
                url.scheme != "https"
                or not url.hostname
                or url.username
                or url.password
                or url.query
                or url.fragment
                or not url.path.endswith("/chat/completions")
            ):
                raise ValueError("provider endpoint must be HTTPS ending in /chat/completions")

    def chat(self, messages):
        if not self.endpoint:
            raise APIError(503, "provider_offline")
        body = json.dumps(
            {"model": self.model, "messages": messages, "max_tokens": 512, "stream": False},
            ensure_ascii=False,
        ).encode()
        req = urllib.request.Request(
            self.endpoint,
            data=body,
            method="POST",
            headers={"Authorization": "Bearer " + self.token, "Content-Type": "application/json"},
        )
        try:
            # No redirects, proxy environment, tools, workspace content or system secrets sent.
            opener = urllib.request.build_opener(NoRedirect(), urllib.request.ProxyHandler({}))
            with opener.open(req, timeout=20) as response:
                payload = response.read(256 * 1024 + 1)
            if len(payload) > 256 * 1024:
                raise ValueError("too large")
            text = json.loads(payload)["choices"][0]["message"]["content"]
            if not isinstance(text, str) or not text or len(text) > 8192:
                raise ValueError("bad result")
            return text
        except (OSError, ValueError, KeyError, IndexError, TypeError):
            raise APIError(502, "provider_error") from None


class DeepSeekProvider:
    def __init__(self, token="", model="deepseek-flash", opener=None, max_calls=64):
        if model not in ("deepseek-flash", "deepseek-v4-pro"):
            raise ValueError("DEEPSEEK_MODEL must be deepseek-flash or deepseek-v4-pro")
        if token and (len(token) > 256 or not token.isascii() or any(c.isspace() for c in token)):
            raise ValueError("invalid DEEPSEEK_API_KEY")
        self.endpoint = _ds_base() + "/chat/completions" if token else ""
        self.token = token
        self.model = model
        self.opener = opener or urllib.request.build_opener(NoRedirect(), urllib.request.ProxyHandler({}))
        self.max_calls = max_calls
        self.calls = 0
        self.lock = threading.Lock()

    @staticmethod
    def _read_bounded_response(response, limit, started):
        declared = provider_response_length(response.headers, limit)
        chunks = []
        total = 0
        while True:
            if time.monotonic() - started > 45:
                raise ValueError("response timeout")
            chunk = response.read(min(65536, limit + 1 - total))
            if not chunk:
                break
            total += len(chunk)
            if total > limit:
                raise ValueError("response size")
            chunks.append(chunk)
        if total == 0 or (declared is not None and total != declared):
            raise ValueError("empty or incomplete response")
        return b"".join(chunks)

    def post(self, path, body, ctype, limit, expected):
        if not self.endpoint:
            raise APIError(503, "provider_offline")
        with self.lock:
            if self.calls >= self.max_calls:
                raise APIError(429, "provider_call_limit")
            self.calls += 1
        req = urllib.request.Request(
            _ds_base() + path,
            data=body,
            method="POST",
            headers={"Authorization": "Bearer " + self.token, "Content-Type": ctype, "Accept": expected},
        )
        try:
            started = time.monotonic()
            with self.opener.open(req, timeout=20) as response:
                if response.status != 200 or response.headers.get("Content-Type", "").split(";")[0].lower() != expected:
                    raise ValueError("bad provider response")
                return self._read_bounded_response(response, limit, started)
        except urllib.error.HTTPError as exc:
            # HTTPError owns a live response stream. Close it explicitly
            # without reading or logging a potentially private error body.
            try:
                exc.close()
            except OSError:
                pass
            raise APIError(502, "provider_error") from None
        except (OSError, ValueError, TimeoutError, http.client.HTTPException):
            raise APIError(502, "provider_error") from None

    def chat(self, messages):
        body = json.dumps(
            {"model": self.model, "messages": messages, "max_tokens": 512, "stream": False, "thinking": {"type": "disabled"}},
            ensure_ascii=False,
        ).encode()
        try:
            response = strict_provider_json(
                self.post("/chat/completions", body, "application/json", 256 * 1024, "application/json")
            )
            choice = response["choices"][0]
            text = choice["message"]["content"]
            if (
                not isinstance(text, str)
                or not text
                or len(text) > 8192
                or choice.get("finish_reason") not in ("stop", "length")
            ):
                raise ValueError("bad chat")
            return text
        except (ValueError, KeyError, IndexError, TypeError):
            raise APIError(502, "provider_error") from None

    def asr(self, raw):
        duration = wav_duration(raw)
        boundary = secrets.token_hex(24)
        body = (
            ("--" + boundary + '\r\nContent-Disposition: form-data; name="file"; filename="speech.wav"\r\nContent-Type: audio/wav\r\n\r\n').encode()
            + raw
            + ("\r\n--" + boundary + "--\r\n").encode()
        )
        try:
            result = strict_provider_json(
                self.post("/v1/tools/asr", body, "multipart/form-data; boundary=" + boundary, 32768, "application/json")
            )
            text = result["text"]
            ms = result["duration_ms"]
            rid = result["request_id"]
            if (
                not valid_voice_transcript(text)
                or type(ms) is not int
                or not 0 <= ms <= 16000
                or abs(ms - duration) > 1500
                or not isinstance(rid, str)
                or not 1 <= len(rid) <= 256
            ):
                raise ValueError("bad transcript")
            return {"ok": True, "text": text, "duration_ms": ms}
        except (ValueError, KeyError, TypeError):
            raise APIError(502, "provider_error") from None

    def tts(self, text, voice, fmt):
        body = json.dumps(
            {"text": text, "voice_id": voice, "format": "pcm", "filter_markdown": True},
            ensure_ascii=False,
        ).encode()
        raw = self.post("/v1/tools/tts", body, "application/json", MAX_TTS, "audio/pcm")
        if not raw or len(raw) % 2:
            raise APIError(502, "provider_error")
        return wav_from_pcm(raw) if fmt == "wav" else raw


def provider_from_environment():
    return DeepSeekProvider(os.getenv("DEEPSEEK_API_KEY", ""), os.getenv("DEEPSEEK_MODEL", "deepseek-flash"))

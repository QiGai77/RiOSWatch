#!/usr/bin/env python3
"""Shared constants, errors, artifact I/O, audio/image validation, and HTTP decoders."""
import hashlib
import io
import json
import os
import re
import secrets
import stat
import struct
import sys
import tempfile
import urllib.request
import wave
from pathlib import Path

_SOFTWARE_DIR = str(Path(__file__).resolve().parents[1])
if _SOFTWARE_DIR not in sys.path:
    sys.path.insert(0, _SOFTWARE_DIR)


def register_gateway_module(module_name, short_name):
    """Ensure `gateway.<name>` and `<name>` always resolve to the same module object."""
    mod = sys.modules[module_name]
    full_name = f"gateway.{short_name}"
    sys.modules.setdefault(short_name, mod)
    if module_name != full_name:
        import gateway as _gateway_pkg

        sys.modules.setdefault(full_name, mod)
        setattr(_gateway_pkg, short_name, mod)
    return mod


register_gateway_module(__name__, "http_utils")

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


class NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        return None


def _same_artifact(info, current):
    return bool(
        info.st_ino
        and stat.S_ISREG(current.st_mode)
        and (current.st_dev, current.st_ino) == (info.st_dev, info.st_ino)
    )


def discard_owned_artifact(path, info):
    """Best effort cleanup; never remove a pre-existing or replaced file."""
    if info is not None:
        try:
            if _same_artifact(info, path.lstat()):
                path.unlink()
        except OSError:
            pass


def publish_verified_artifact(path, raw, *, private_part=None):
    """Stage remote output privately and verify actual bytes before publication.

    A same-directory hard link publishes the complete file without replacing
    an existing destination. Both the Linux and NTFS gateways support this;
    if the filesystem refuses the link, no success is reported.
    """
    part = private_part if private_part is not None else path.parent / (".artifact-" + secrets.token_hex(16) + ".part")
    info = None
    linked = False
    try:
        if private_part is not None:
            # Connector/MCP results may contain sensitive data. Keep the
            # existing restrictive creation mode, even with a permissive umask.
            fd = os.open(part, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
            try:
                info = os.fstat(fd)
                output = os.fdopen(fd, "wb")
            except BaseException:
                os.close(fd)
                raise
        else:
            output = part.open("xb")
        with output as f:
            if info is None:
                info = os.fstat(f.fileno())
            if f.write(raw) != len(raw):
                raise OSError("incomplete artifact write")
        with part.open("rb") as f:
            if not _same_artifact(info, os.fstat(f.fileno())) or f.read(MAX_FILE + 1) != raw:
                raise OSError("artifact write verification failed")
        if not _same_artifact(info, part.lstat()):
            raise OSError("artifact changed before publication")
        os.link(part, path)
        linked = True
        part.unlink()
        return info
    except BaseException:
        if linked:
            discard_owned_artifact(path, info)
        discard_owned_artifact(part, info)
        raise


def publish_json_archive(path, data):
    """Keep live state authoritative until a private archive is verified."""
    try:
        raw = json.dumps(data, ensure_ascii=False).encode("utf-8")
    except (TypeError, ValueError, UnicodeError) as exc:
        raise OSError("invalid archive data") from exc
    # A uniquely named stage lets a storage retry proceed even if a previous
    # operation's temporary file could not be removed. Never truncate it.
    part = path.parent / (".archive-" + path.name + "-" + secrets.token_hex(16) + ".part")
    publish_verified_artifact(path, raw, private_part=part)


def replace_verified_json_settings(path, data, prefix):
    """Atomically replace one mutable setting only after its bytes verify.

    Unlike immutable task/approval archives, this intentionally replaces the
    previous authorized setting, which remains intact on any staging failure.
    """
    try:
        raw = json.dumps(data, ensure_ascii=False).encode("utf-8")
    except (TypeError, ValueError, UnicodeError) as exc:
        raise OSError("invalid settings data") from exc
    path.parent.mkdir(parents=True, exist_ok=True)
    fd, name = tempfile.mkstemp(dir=str(path.parent), prefix=prefix)
    part = Path(name)
    info = None
    try:
        # mkstemp is exclusive and creates a private 0600 file.
        try:
            info = os.fstat(fd)
            output = os.fdopen(fd, "wb")
        except BaseException:
            os.close(fd)
            raise
        with output as f:
            if f.write(raw) != len(raw):
                raise OSError("incomplete settings write")
        with part.open("rb") as f:
            if not _same_artifact(info, os.fstat(f.fileno())) or f.read(MAX_FILE + 1) != raw:
                raise OSError("settings write verification failed")
        if not _same_artifact(info, part.lstat()):
            raise OSError("settings stage changed")
        os.replace(part, path)
    except BaseException:
        discard_owned_artifact(part, info)
        raise


def checked_name(value):
    if not isinstance(value, str) or not NAME.fullmatch(value) or value in (".", ".."):
        raise APIError(400, "bad_name")
    return value


def checked_id(value):
    if type(value) is not int or not 0 < value <= 0xFFFFFFFF:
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
    fd = os.open(path, os.O_RDONLY | getattr(os, "O_NOFOLLOW", 0) | getattr(os, "O_NONBLOCK", 0))
    try:
        info = os.fstat(fd)
        if not stat.S_ISREG(info.st_mode) or info.st_size > MAX_FILE or (info.st_dev, info.st_ino) != (linfo.st_dev, linfo.st_ino):
            raise APIError(400, "invalid_file")
        return os.fdopen(fd, "rb"), info.st_size
    except Exception:
        os.close(fd)
        raise


def wav_duration(raw):
    """Only short, mono, 16-bit uncompressed 16/24k WAV; return ms."""
    if (
        len(raw) > MAX_ASR
        or len(raw) < 44
        or raw[:4] != b"RIFF"
        or raw[8:12] != b"WAVE"
        or struct.unpack_from("<I", raw, 4)[0] != len(raw) - 8
    ):
        raise APIError(400, "invalid_wav")
    try:
        with wave.open(io.BytesIO(raw), "rb") as f:
            rate = f.getframerate()
            frames = f.getnframes()
            if (
                f.getnchannels() != 1
                or f.getsampwidth() != 2
                or f.getcomptype() != "NONE"
                or rate not in (16000, 24000)
                or not 1 <= frames <= rate * 15
                or len(f.readframes(frames)) != frames * 2
            ):
                raise ValueError("invalid audio")
            return round(frames * 1000 / rate)
    except (wave.Error, EOFError, ValueError, struct.error):
        raise APIError(400, "invalid_wav") from None


def valid_voice_transcript(text):
    # Native speech buffers count UTF-8 bytes, not Python code points, and
    # reject NUL. Never truncate a transcript which may contain a command.
    return isinstance(text, str) and "\0" not in text and len(text.encode("utf-8")) <= MAX_VOICE_TEXT_BYTES


def strict_provider_json(raw):
    def unique_object(pairs):
        data = {}
        for key, value in pairs:
            if key in data:
                raise ValueError("duplicate provider response field")
            data[key] = value
        return data

    def invalid_constant(_value):
        raise ValueError("invalid provider response number")

    return json.loads(raw.decode("utf-8"), object_pairs_hook=unique_object, parse_constant=invalid_constant)


def read_json_archive(path, max_bytes):
    """Bounded strict JSON for immutable gateway history, never a symlink."""
    path = Path(path)
    if path.parent.is_symlink():
        raise ValueError("invalid archive directory")
    before = path.lstat()
    if not stat.S_ISREG(before.st_mode) or not 0 < before.st_size <= max_bytes:
        raise ValueError("invalid archive file")
    flags = os.O_RDONLY | getattr(os, "O_BINARY", 0) | getattr(os, "O_NOFOLLOW", 0) | getattr(os, "O_NONBLOCK", 0)
    fd = os.open(path, flags)
    try:
        opened = os.fstat(fd)
        if (not stat.S_ISREG(opened.st_mode) or opened.st_size != before.st_size or
                (opened.st_dev, opened.st_ino) != (before.st_dev, before.st_ino)):
            raise ValueError("archive changed during open")
        with os.fdopen(fd, "rb", closefd=False) as stream:
            raw = stream.read(max_bytes + 1)
        if len(raw) != opened.st_size:
            raise ValueError("archive changed during read")
    finally:
        os.close(fd)
    try:
        return strict_provider_json(raw)
    except RecursionError as exc:
        raise ValueError("invalid archive nesting") from exc


def wav_from_pcm(raw):
    if not raw or len(raw) % 2 or len(raw) > MAX_TTS:
        raise APIError(502, "provider_error")
    output = io.BytesIO()
    with wave.open(output, "wb") as f:
        f.setnchannels(1)
        f.setsampwidth(2)
        f.setframerate(24000)
        f.writeframes(raw)
    return output.getvalue()


def provider_response_length(headers, limit):
    """Validate response framing shared by bounded HTTP provider readers."""
    def values(name):
        if hasattr(headers, "get_all"):
            return headers.get_all(name, [])
        value = headers.get(name)
        return [] if value is None else [value]

    lengths = values("Content-Length")
    encodings = values("Transfer-Encoding")
    # Do not accept an apparently valid audio/JSON prefix from an
    # ambiguously framed upstream response.
    if len(lengths) > 1 or len(encodings) > 1 or (lengths and encodings):
        raise ValueError("ambiguous provider response framing")
    if encodings and encodings[0].strip().lower() != "chunked":
        raise ValueError("unsupported transfer encoding")
    declared = None
    if lengths:
        raw_length = lengths[0].strip()
        if not re.fullmatch(r"[0-9]+", raw_length):
            raise ValueError("invalid length")
        declared = int(raw_length)
        if not 0 < declared <= limit:
            raise ValueError("invalid length")
    return declared


def context_size(messages):
    return len(json.dumps(messages, ensure_ascii=False).encode("utf-8"))


def bounded_context(history, message):
    messages = list(history[-14:]) + [message]
    while len(messages) > 1 and context_size(messages) > 24576:
        messages = messages[2:]
    return messages


def bounded_history(history):
    messages = list(history[-16:])
    while messages and context_size(messages) > 32768:
        messages = messages[2:]
    return messages


def validate_png(raw):
    try:
        from PIL import Image
    except ImportError:
        raise APIError(503, "image_support_offline") from None
    try:
        if len(raw) > MAX_FILE or not raw.startswith(b"\x89PNG\r\n\x1a\n"):
            raise ValueError("invalid PNG")
        with Image.open(io.BytesIO(raw)) as image:
            if (
                image.format != "PNG"
                or image.width * image.height > 4_000_000
                or image.width > 2048
                or image.height > 2048
                or getattr(image, "n_frames", 1) != 1
            ):
                raise ValueError("invalid dimensions")
            image.verify()
    except (ValueError, OSError, Image.DecompressionBombError):
        raise APIError(400, "invalid_png") from None


def preview_rgb565(raw):
    validate_png(raw)
    from PIL import Image

    try:
        with Image.open(io.BytesIO(raw)) as source:
            src = source.convert("RGBA")
            src.thumbnail((160, 160), Image.Resampling.LANCZOS)
            canvas = Image.new("RGB", (160, 160), "black")
            canvas.paste(src, ((160 - src.width) // 2, (160 - src.height) // 2), src)
            return b"".join(
                struct.pack("<H", ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3))
                for r, g, b in (canvas.get_flattened_data() if hasattr(canvas, "get_flattened_data") else canvas.getdata())
            )
    except (ValueError, OSError):
        raise APIError(400, "invalid_png") from None


def read_request_payload(handler, content_type, minimum, maximum, required_error):
    """Read precisely one unambiguous length-delimited request body.

    All mutations (including approval decisions) must see the same complete
    payload as the sender. Reject duplicate lengths/content types and any
    Transfer-Encoding header, even an empty one, before reading a body.
    """
    types = handler.headers.get_all("Content-Type", [])
    if (
        handler.headers.get_all("Transfer-Encoding") is not None
        or len(types) != 1
        or types[0].split(";", 1)[0].strip().lower() != content_type
    ):
        raise APIError(415, required_error)
    lengths = handler.headers.get_all("Content-Length", [])
    if len(lengths) != 1 or not re.fullmatch(r"[0-9]+", lengths[0].strip()):
        raise APIError(400, "bad_length")
    # Bound conversion as well as payload. Leading zeroes are legal.
    digits = lengths[0].strip().lstrip("0") or "0"
    if len(digits) > len(str(maximum)):
        raise APIError(413, "body_limit")
    length = int(digits)
    if not minimum <= length <= maximum:
        raise APIError(413, "body_limit")
    raw = handler.rfile.read(length)
    if len(raw) != length:
        raise APIError(400, "bad_length")
    return raw


def decode_request_json(handler, maximum=MAX_BODY, required_error="json_required"):
    """Strict UTF-8 JSON and unambiguous framing for every gateway mutation."""
    raw = read_request_payload(handler, "application/json", 1, maximum, required_error)

    def object_pairs(pairs):
        out = {}
        for key, value in pairs:
            if key in out:
                raise ValueError("duplicate JSON key")
            out[key] = value
        return out

    def no_constant(_value):
        raise ValueError("nonfinite JSON number")

    try:
        data = json.loads(raw.decode("utf-8"), object_pairs_hook=object_pairs, parse_constant=no_constant)
        if type(data) is not dict:
            raise ValueError("expected object")
        # Reject escaped unpaired surrogates and float overflow (1e999), not
        # just literal NaN/Infinity. This prevents malformed provider payloads
        # and avoids a later response-encoding failure after state mutation.
        json.dumps(data, ensure_ascii=False, allow_nan=False).encode("utf-8")
    except UnicodeEncodeError:
        # Preserve the existing v1 chat/TTS text-validation error contract.
        code = {"/v1/chat": "bad_message", "/v1/tts": "bad_voice"}.get(handler.path, "bad_json")
        raise APIError(400, code) from None
    except (ValueError, UnicodeError, RecursionError):
        raise APIError(400, "bad_json") from None
    return data

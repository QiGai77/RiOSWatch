"""Verify and format companion result bytes for an authorized task attachment.

Result construction only: callers own task-state transitions and publication.
Never construct synthetic screenshots or infer success from optional output.
"""
from __future__ import annotations

import hashlib
import hmac
import io
import json
from pathlib import Path

from gateway.connect_contract import FILE_SUFFIXES, FILENAME_RE, SCREENSHOT_KINDS
from gateway.http_utils import APIError, register_gateway_module, validate_png

register_gateway_module(__name__, "connect_artifacts")

def file_name(name, fallback):
    if isinstance(name, str) and FILENAME_RE.fullmatch(name):
        return name
    if isinstance(name, str) and Path(name).suffix.lower() in FILE_SUFFIXES:
        return "export" + Path(name).suffix.lower()
    return fallback


def actual_screen(raw, meta):
    """Verify source PNG first; normalize an oversized capture for native preview.

    Never substitute a synthetic picture. Source dimensions and hash remain metadata.
    """
    from PIL import Image

    with Image.open(io.BytesIO(raw)) as source:
        if (
            source.format != "PNG"
            or getattr(source, "n_frames", 1) != 1
            or not 1 <= source.width <= 8192
            or not 1 <= source.height <= 8192
            or source.width * source.height > 24_000_000
        ):
            raise ValueError("invalid screenshot dimensions")
        if (source.width, source.height) != (meta.get("width"), meta.get("height")):
            raise ValueError("screenshot metadata mismatch")
        if source.width <= 2048 and source.height <= 2048 and source.width * source.height <= 4_000_000:
            validate_png(raw)
            return raw, False
        image = source.convert("RGB")
        image.thumbnail((1950, 1950), Image.Resampling.LANCZOS)
        out = io.BytesIO()
        image.save(out, format="PNG")
        normalized = out.getvalue()
        validate_png(normalized)
        return normalized, True


def _terminal_subtitle(payload):
    result = payload.get("result")
    code = result.get("exit_code") if isinstance(result, dict) else None
    if payload["status"] == "cancelled":
        return "Cancelled; output ready"
    if type(code) is int:
        return f"Exit {code}; output ready"
    return "Command failed; output ready" if payload["status"] == "failed" else "Verified Connect result"


def _running_subtitle(payload):
    output_bytes = payload.get("output_bytes")
    age_ms = payload.get("last_output_age_ms")
    if type(output_bytes) is not int or not 0 <= output_bytes <= 2 * 1024 * 1024:
        return "Connect executing"
    if age_ms is None:
        return "Running; no output yet"
    if type(age_ms) is not int or not 0 <= age_ms <= 86400000:
        return "Connect executing"
    # Only bounded metadata on the watch. Never stream raw command text into task cards.
    amount = f"{output_bytes} B" if output_bytes < 1024 else f"{output_bytes // 1024} KiB"
    capped = " (capped)" if payload.get("truncated") is True else ""
    return f"Output {amount}; {age_ms // 1000}s ago{capped}"


def _build_connect_attachment(client, ref, payload):
    kind = payload["kind"]
    result = payload.get("result")
    if kind in SCREENSHOT_KINDS:
        raw_png, meta = client.artifact(ref)
        raw, scaled = actual_screen(raw_png, meta)
        extra = {
            "source_sha256": meta["sha256"],
            "source_width": meta["width"],
            "source_height": meta["height"],
            "frame_id": ref.id,
            "scaled": scaled,
        }
        return raw, f"screen-{ref.id}.png", "image/png", True, extra
    if kind == "workspace.export":
        raw, meta = client.artifact(ref)
        name = file_name(meta.get("name"), "export.bin")
        mime = "application/octet-stream"
        is_image = False
        if name.lower().endswith(".png"):
            try:
                validate_png(raw)
                is_image = True
                mime = "image/png"
            except APIError:
                pass  # Preserve exact selected bytes; don't advertise a bad preview.
        return raw, name, mime, is_image, {"source_sha256": meta["sha256"]}
    if kind == "workspace.read":
        if not isinstance(result, dict) or not isinstance(result.get("text"), str):
            raise ValueError("invalid read payload")
        raw = result["text"].encode("utf-8")
        expected_sha = result.get("sha256", "")
        if len(raw) != result.get("bytes") or not hmac.compare_digest(hashlib.sha256(raw).hexdigest(), expected_sha):
            raise ValueError("read payload failed integrity check")
        name = file_name(Path(payload["params"]["path"]).name, "result.txt")
        return raw, name, "text/plain", False, {}
    if kind == "terminal.run":
        # Nonzero/timeout also delivers actual output, not a fabricated 'done'.
        if not isinstance(payload.get("stdout"), str) or not isinstance(payload.get("stderr"), str):
            raise ValueError("bad terminal output")
        data = {
            "state": payload["status"],
            "result": result,
            "stdout": payload["stdout"],
            "stderr": payload["stderr"],
            "truncated": payload.get("truncated"),
            "error": payload.get("error"),
        }
        raw = json.dumps(data, ensure_ascii=False, indent=2).encode("utf-8")
        return raw, "terminal-result.json", "application/json", False, {}
    raw = json.dumps(result, ensure_ascii=False, indent=2).encode("utf-8")
    return raw, "connect-result.json", "application/json", False, {}

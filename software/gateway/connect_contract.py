"""Paired Connect action vocabulary and exact owner-visible scope validation.

Pure request validation: no transport, task state, or execution. The paired
companion still independently validates the authorized execution context.
"""
from __future__ import annotations

import json
import re
from pathlib import Path

from gateway.http_utils import APIError, register_gateway_module

register_gateway_module(__name__, "connect_contract")

DIRECT = {
    "电脑截图": ("windows.screenshot", {}),
    "截取电脑屏幕": ("windows.screenshot", {}),
    "手机截图": ("android.screenshot", {}),
    "截取手机屏幕": ("android.screenshot", {}),
    "检查手机连接": ("android.status", {}),
    "手机连接状态": ("android.status", {}),
    "查看工作区": ("workspace.list", {"path": "."}),
    "列出工作区文件": ("workspace.list", {"path": "."}),
    "computer screenshot": ("windows.screenshot", {}),
    "phone screenshot": ("android.screenshot", {}),
    "android status": ("android.status", {}),
    "list workspace": ("workspace.list", {"path": "."}),
    "手机相机截图": ("android.camera_screenshot", {}),
    "查看手机相机": ("android.camera_screenshot", {}),
}

CONNECT_KINDS = {
    "workspace.list",
    "workspace.read",
    "workspace.export",
    "workspace.write",
    "terminal.run",
    "windows.screenshot",
    "windows.click",
    "android.status",
    "android.screenshot",
    "android.tap",
    "android.swipe",
    "android.camera_screenshot",
    "android.camera_shutter",
}

SCREENSHOT_KINDS = {
    "windows.screenshot",
    "android.screenshot",
    "android.camera_screenshot",
}

SIMPLE_NOARG_KINDS = SCREENSHOT_KINDS | {"android.status"}
CAMERA_KINDS = {"android.camera_screenshot", "android.camera_shutter"}

FILE_SUFFIXES = {
    ".pdf", ".docx", ".pptx", ".xlsx", ".txt", ".md", ".csv", ".tsv", ".json",
    ".png", ".jpg", ".jpeg", ".webp", ".svg", ".py", ".c", ".cpp", ".h", ".hpp",
    ".js", ".ts", ".html", ".css", ".kicad_sch", ".kicad_pcb", ".dxf", ".step",
    ".stp", ".log",
}

HEX64 = re.compile(r"[a-f0-9]{64}\Z")
FRAME_ID_RE = re.compile(r"[a-f0-9]{12}\Z")
PERSONAL_SCOPE_RE = re.compile(r"personal-[a-f0-9]{48}\Z")
FILENAME_RE = re.compile(r"[A-Za-z0-9][A-Za-z0-9_.-]{0,39}\Z")
def canon(obj):
    return json.dumps(obj, ensure_ascii=False, separators=(",", ":"), sort_keys=True, allow_nan=False)


def problem(condition, code="bad_connect_parameters", status=400):
    if not condition:
        raise APIError(status, code)


def plain(s, n):
    try:
        return (
            isinstance(s, str)
            and 0 < len(s.encode("utf-8")) <= n
            and not any(
                ord(c) < 32 or 0x202A <= ord(c) <= 0x202E or 0x2066 <= ord(c) <= 0x2069
                for c in s
            )
        )
    except UnicodeError:
        return False


def integer(n, lo, hi):
    return type(n) is int and lo <= n <= hi


def path_check(value):
    # The actual companion independently validates paths, file status and owner scope.
    problem(
        plain(value, 100)
        and not value.startswith(("/", "\\"))
        and ":" not in value
        and not any(c in value for c in '<>|?*"')
    )
    parts = value.replace("\\", "/").split("/")
    problem(
        not any(
            p == ".."
            or (p != "." and p.startswith("."))
            or (p.endswith((" ", ".")) and p != ".")
            for p in parts
        )
    )
    return value


def _require_keys(params, *names):
    problem(set(params) == set(names))


def _reject_nonfinite(_value):
    raise ValueError("nonfinite JSON number")


def _validate_workspace_action(kind, params):
    if kind in ("workspace.list", "workspace.read", "workspace.export"):
        _require_keys(params, "path")
        target = path_check(params["path"])
        if kind == "workspace.export":
            problem(Path(target).suffix.lower() in FILE_SUFFIXES, "export_type_blocked")
        return f"{kind.split('.')[1]} {target}"
    _require_keys(params, "path", "text", "expected_sha256")
    path_check(params["path"])
    expected_sha = params["expected_sha256"]
    problem(
        plain(params["text"], 100)
        and (expected_sha is None or (isinstance(expected_sha, str) and HEX64.fullmatch(expected_sha)))
    )
    # A small write is fully displayed rather than hiding text or expected hash.
    # Larger edits stay in the local companion UI, with full review before approval.
    return "write " + canon(params)


def _validate_terminal_action(params):
    _require_keys(params, "argv", "cwd", "timeout")
    path_check(params["cwd"])
    argv = params["argv"]
    problem(
        isinstance(argv, list)
        and 1 <= len(argv) <= 12
        and all(plain(arg, 96) for arg in argv)
        and integer(params["timeout"], 1, 120)
    )
    # Never interpret a command string or choose an executable. Every argv,
    # working directory and timeout must be visible in the bounded scope.
    return f"cwd={params['cwd']} {params['timeout']}s {canon(argv)}"


def _validate_pointer_action(kind, params):
    is_swipe = kind == "android.swipe"
    extra_keys = ("x2", "y2", "duration_ms") if is_swipe else ()
    _require_keys(params, "screenshot_id", "x", "y", *extra_keys)
    problem(isinstance(params["screenshot_id"], str) and bool(FRAME_ID_RE.fullmatch(params["screenshot_id"])))
    coord_keys = ("x", "y", "x2", "y2") if is_swipe else ("x", "y")
    problem(all(integer(params[k], 0, 8191) for k in coord_keys))
    if is_swipe:
        problem(integer(params["duration_ms"], 100, 2000))
        action_desc = f"swipe {params['x']},{params['y']}->{params['x2']},{params['y2']} {params['duration_ms']}ms"
    else:
        action_desc = f"{kind.split('.')[1]} {params['x']},{params['y']}"
    return f"{action_desc} frame {params['screenshot_id']}"


def validate_direct(kind, p, workspace, camera_package=None):
    problem(isinstance(kind, str) and kind in CONNECT_KINDS and isinstance(p, dict), "bad_connect_kind")
    if kind.startswith("workspace."):
        scope = _validate_workspace_action(kind, p)
    elif kind == "terminal.run":
        scope = _validate_terminal_action(p)
    elif kind in SIMPLE_NOARG_KINDS:
        _require_keys(p)
        scope = kind.replace(".", " ") + "; local approval"
    else:
        scope = _validate_pointer_action(kind, p)

    # Workspace name identifies the paired local owner scope. Fail closed rather
    # than rendering an action whose arguments are truncated on a native watch.
    if kind in CAMERA_KINDS:
        problem(isinstance(camera_package, str) and plain(camera_package, 128), "camera_not_configured", 503)
        scope = f"{scope} @{camera_package}"
    if kind.startswith("workspace.") or kind == "terminal.run":
        problem(plain(workspace, 60), "bad_workspace_name")
        scope = f"@{workspace} {scope}"
    problem(plain(scope, 95), "connect_proposal_display_limit", 409)
    return scope

"""Owner-selected, immutable-at-approval build profiles for the Pi bridge.

A model may name a profile, but cannot choose a command, arguments, cwd,
timeout, or device. The actual command is shown on the wrist and independently
reviewed on the paired computer. Configuration is trusted local owner input;
it is not an OS sandbox and no shell expansion is applied.
"""
from __future__ import annotations

import json
import os
import re
import stat
from pathlib import Path

from gateway.http_utils import APIError
from gateway.tool_executor import unique_dict
from gateway.connect_contract import validate_direct, plain
from companion.connect.gateway_client import CompanionClientError, ConnectClient

PROFILE = re.compile(r"[A-Za-z0-9][A-Za-z0-9_.-]{0,23}/[A-Za-z0-9][A-Za-z0-9_.-]{0,23}\Z")
BLOCKED = {"sh","bash","dash","zsh","fish","cmd","cmd.exe","powershell","powershell.exe","pwsh","pwsh.exe","wscript","cscript"}
INTERPRETER_FLAGS = {"-c","-e","--eval","-enc","-encodedcommand","-command"}

def load_profiles():
    configured = os.environ.get("RIO_BUILD_PROFILES")
    if not configured:
        raise APIError(503,"build_profiles_not_configured")
    try:
        path=Path(configured)
        if not path.is_absolute() or path.is_symlink() or not path.is_file():
            raise ValueError
        fd=os.open(path,os.O_RDONLY|getattr(os,"O_NOFOLLOW",0)|getattr(os,"O_BINARY",0))
        with os.fdopen(fd,"rb") as f:
            info=os.fstat(f.fileno())
            if not stat.S_ISREG(info.st_mode) or (os.name!="nt" and (info.st_uid!=os.getuid() or info.st_mode&0o077)):
                raise ValueError
            raw=f.read(16385)
        if len(raw)>16384:raise ValueError
        data=json.loads(raw,object_pairs_hook=unique_dict,parse_constant=lambda _: (_ for _ in ()).throw(ValueError()))
        if not isinstance(data,dict) or not 1<=len(data)<=32:raise ValueError
        for key,p in data.items():
            if not PROFILE.fullmatch(key) or not isinstance(p,dict) or set(p)!={"workspace","argv","cwd","timeout"}:raise ValueError
            if not plain(p["workspace"],60):raise ValueError
            args=p["argv"]
            if not isinstance(args,list) or not args or not all(plain(a,96) for a in args):raise ValueError
            if args[0].replace("\\","/").split("/")[-1].lower() in BLOCKED or any(a.lower() in INTERPRETER_FLAGS for a in args[1:]):raise ValueError
            validate_direct("terminal.run",{k:v for k,v in p.items() if k!="workspace"},p["workspace"])
        return data
    except (OSError,TypeError,ValueError,APIError):
        raise APIError(503,"invalid_build_profiles") from None

def _resolve(gateway,target):
    if not isinstance(target,str) or not PROFILE.fullmatch(target):
        raise APIError(502,"invalid_build_target")
    p=load_profiles().get(target)
    if p is None:raise APIError(403,"unknown_build_profile")
    client=getattr(gateway,"connect_client",None)
    if not isinstance(client,ConnectClient):
        raise APIError(503,"connect_offline")
    try:client.status_info()
    except CompanionClientError:raise APIError(503,"connect_offline") from None
    if p["workspace"]!=client.workspace() or "terminal.run" not in client.capabilities():
        raise APIError(409,"build_workspace_mismatch")
    params={k:v for k,v in p.items() if k!="workspace"}
    exact=validate_direct("terminal.run",params,client.workspace(),client.camera_package())
    scope="Build "+target+" "+exact
    if not plain(scope,95):
        raise APIError(409,"connect_proposal_display_limit")
    return scope,{"profile":target,"terminal":params}

def normalize(gateway,target,messages):
    # Only the latest genuine user message can grant a new build review.
    # A previous conversation, assistant message, tool output, or skill text
    # cannot authorize a build. Do not infer a profile name from a project.
    latest=next((m.get("content","") for m in reversed(messages) if m.get("role")=="user"),"")
    if not isinstance(target,str) or not PROFILE.fullmatch(target) or not re.fullmatch(
            r"(?:(?:please[ \t]+)?(?:build|compile|rebuild)[ \t]+|(?:请|帮我|请帮我)?(?:编译|构建)[ \t]*)"+re.escape(target)+r"[ \t]*[。.!！]?",latest.strip(),re.IGNORECASE):
        raise APIError(502,"unprovided_build_profile")
    scope,params=_resolve(gateway,target)
    return "companion","build.project",scope,params

def approved_handoff(gateway,p):
    """Re-read profiles and paired status before any companion proposal."""
    params=json.loads(p.params_json)
    scope,expected=_resolve(gateway,params["profile"])
    if p.target!="companion" or p.action!="build.project" or p.scope!=scope or params!=expected:
        raise APIError(409,"build_profile_changed")
    return "terminal.run",params["terminal"]

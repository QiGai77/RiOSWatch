"""Explicit invocation of owner-selected local SKILL.md, never automatic script execution."""
from __future__ import annotations
import hashlib,json,os,re,stat,time
from pathlib import Path

ALIAS=re.compile(r"[A-Za-z0-9][A-Za-z0-9_-]{0,23}\Z")
REQUEST=re.compile(r"^(?:/?skill|技能)\s+([^\s]+)(?:\s+(.+))?$",re.I|re.S)
MAX_SKILL=8192
MAX_MESSAGE=12000
MAX_SCAN=64

class SkillError(Exception):
    def __init__(self,code,status=400):self.code=code;self.status=status;super().__init__(code)

def root_from_environment():
    value=os.environ.get("RIO_SKILLS_DIR")
    if not value:raise SkillError("skills_not_configured",503)
    try:
        p=Path(value)
        if not p.is_absolute() or p.is_symlink() or not p.is_dir():raise ValueError()
        return p.resolve(strict=True)
    except (OSError,ValueError):raise SkillError("skills_invalid_directory",503) from None

def _skill_path(root,alias):
    if not isinstance(alias,str) or not ALIAS.fullmatch(alias):raise SkillError("skill_invalid_alias")
    try:
        folder=root/alias;file=folder/"SKILL.md"
        if folder.is_symlink() or not folder.is_dir() or file.is_symlink() or not file.is_file():raise ValueError()
        if file.resolve(strict=True).parent!=folder:raise ValueError()
        return file
    except (OSError,ValueError):raise SkillError("skill_unavailable",404) from None

def read_skill(root,alias):
    p=_skill_path(root,alias)
    try:
        info=p.lstat()
        if not stat.S_ISREG(info.st_mode) or info.st_size>MAX_SKILL:raise SkillError("skill_size_limit",413)
        fd=os.open(p,os.O_RDONLY|getattr(os,"O_NOFOLLOW",0)|getattr(os,"O_NONBLOCK",0))
        with os.fdopen(fd,"rb") as f:
            actual=os.fstat(f.fileno())
            if not stat.S_ISREG(actual.st_mode) or (actual.st_dev,actual.st_ino)!=(info.st_dev,info.st_ino):raise SkillError("skill_changed",409)
            raw=f.read(MAX_SKILL+1)
        if len(raw)>MAX_SKILL:raise SkillError("skill_size_limit",413)
        text=raw.decode("utf-8")
        if not text.strip() or any(ord(c)<32 and c not in "\r\n\t" for c in text) or "\x7f" in text:raise SkillError("skill_invalid_text")
        return text,hashlib.sha256(raw).hexdigest()
    except SkillError:raise
    except (OSError,UnicodeError):raise SkillError("skill_unavailable",404) from None

def expand(message):
    # No file is read for ordinary dialogue, even if a mention looks like a skill.
    match=REQUEST.fullmatch(message) if isinstance(message,str) else None
    if not match:return message
    alias,task=match.groups()
    if not task or not task.strip():raise SkillError("skill_task_required")
    text,digest=read_skill(root_from_environment(),alias)
    # The planner continues to validate exact targets against the original user's
    # message, not this document. It is turn guidance, never a capability.
    result=json.dumps({"rio_owner_skill":{"alias":alias,"sha256":digest,"instructions":text},"request":task},ensure_ascii=False,separators=(",",":"))
    if len(result.encode())>MAX_MESSAGE:raise SkillError("skill_context_too_large",413)
    return result

def status():
    # Metadata-only discovery. A status poll never reads SKILL.md or its references.
    try:root=root_from_environment()
    except SkillError as e:return {"state":"not_configured" if e.code=="skills_not_configured" else "unavailable","aliases":[],"truncated":False}
    names=[];truncated=False
    try:
        with os.scandir(root) as entries:
            for i,entry in enumerate(entries):
                if i>=MAX_SCAN:truncated=True;break
                try:
                    _skill_path(root,entry.name)
                    names.append(entry.name)
                except SkillError:continue
    except OSError:return {"state":"unavailable","aliases":[],"truncated":False}
    names.sort();return {"state":"configured","aliases":names[:16],"truncated":truncated or len(names)>16}


def watch_status(gateway):
    """Bounded metadata for the watch, cached briefly; actual invocation revalidates."""
    key=os.environ.get("RIO_SKILLS_DIR")
    now=time.monotonic();cached=getattr(gateway,"owner_skills_watch_cache",None)
    if cached is None or cached[0]!=key or now-cached[1]>=5:
        data=status();aliases=data["aliases"]
        view={"state":data["state"],"aliases":aliases[:8],"truncated":data["truncated"] or len(aliases)>8}
        gateway.owner_skills_watch_cache=(key,now,view)
    else:view=cached[2]
    return {"state":view["state"],"aliases":list(view["aliases"]),"truncated":view["truncated"]}

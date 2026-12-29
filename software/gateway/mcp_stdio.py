"""Owner-configured MCP stdio capability; no model-selected executable or origin."""
from __future__ import annotations
import asyncio,hashlib,json,os,re
import importlib.metadata
from functools import lru_cache
from dataclasses import dataclass
from pathlib import Path

ALIAS=re.compile(r"[a-z][a-z0-9_-]{0,23}\Z")
FIELD=re.compile(r"[A-Za-z_][A-Za-z0-9_]{0,47}\Z")
TOOL=re.compile(r"[A-Za-z0-9_.-]{1,64}\Z")
MAX_CONFIG=32768
MAX_RESULT=32768
MCP_TIMEOUT=15
SDK_VERSION="2.4.1"

class McpError(Exception):
    def __init__(self,code,status=400,*,outcome_unconfirmed=False):
        self.code=code;self.status=status;self.outcome_unconfirmed=outcome_unconfirmed;super().__init__(code)

def _need(v,code="mcp_invalid_config",status=400):
    if not v:raise McpError(code,status)

def _pairs(items):
    result={}
    for k,v in items:
        _need(k not in result);result[k]=v
    return result

def _text(v,n,empty=False):
    return isinstance(v,str) and (empty or bool(v)) and len(v.encode("utf-8"))<=n and all(c.isprintable() for c in v)

def _canonical(v):return json.dumps(v,ensure_ascii=False,sort_keys=True,separators=(",",":"),allow_nan=False)

def _absolute(path,kind):
    _need(isinstance(path,str) and Path(path).is_absolute());p=Path(path).resolve(strict=True)
    _need(p.is_file() if kind=="file" else p.is_dir());return p

def _stamp(path):
    st=path.stat();return [str(path),st.st_dev,st.st_ino,st.st_size,st.st_mtime_ns]

@lru_cache(maxsize=1)
def sdk_available():
    try:return importlib.metadata.version("mcp")==SDK_VERSION
    except importlib.metadata.PackageNotFoundError:return False

def watch_state(gateway):
    """Cheap local status: never starts a server, lists tools or reads config contents."""
    p=os.environ.get("RIO_MCP_CONFIG")
    if not p:return "not_configured"
    if not sdk_available():return "unavailable"
    try:
        path=Path(p)
        if not path.is_absolute() or path.is_symlink() or not path.is_file():return "unavailable"
        stamp=_stamp(path)
        if os.name!="nt" and path.stat().st_mode&0o022:return "unavailable"
        return "verified" if getattr(gateway,"mcp_verified_stamp",None)==stamp else "unverified"
    except (OSError,ValueError):return "unavailable"

@dataclass(frozen=True)
class Tool:
    alias:str
    command:str
    args:tuple[str,...]
    cwd:str
    name:str
    argument:str|None
    fingerprint:str
    def target(self,value):
        if self.argument is None:_need(not value,"mcp_unexpected_argument")
        else:_need(_text(value,64) and value==value.strip(),"mcp_invalid_argument")
        return {} if self.argument is None else {self.argument:value}

class McpRegistry:
    def __init__(self,config_path):
        try:
            path=Path(config_path);_need(path.is_absolute() and not path.is_symlink())
            # Read a small explicit owner config. Never scan arbitrary MCP configs.
            _need(path.is_file() and (os.name=="nt" or not path.stat().st_mode&0o022))
            with path.open("rb") as f:raw=f.read(MAX_CONFIG+1)
            _need(len(raw)<=MAX_CONFIG)
            config=json.loads(raw,object_pairs_hook=_pairs,parse_constant=lambda _: (_ for _ in ()).throw(ValueError()))
            _need(type(config) is dict and set(config)=={"tools"} and type(config["tools"]) is dict and 0<len(config["tools"])<=8)
            self.tools={};self.path=str(path);self.config_stamp=_stamp(path)
            for alias,item in config["tools"].items():
                _need(ALIAS.fullmatch(alias) and type(item) is dict and set(item)=={"command","args","cwd","tool","argument"})
                cmd=_absolute(item["command"],"file");cwd=_absolute(item["cwd"],"dir")
                _need(os.name!="nt" or cmd.suffix.lower()==".exe")
                args=item["args"];_need(type(args) is list and len(args)<=16 and all(_text(v,512,True) for v in args) and sum(len(v.encode()) for v in args)<=2048)
                name=item["tool"];arg=item["argument"]
                _need(isinstance(name,str) and TOOL.fullmatch(name) and (arg is None or isinstance(arg,str) and FIELD.fullmatch(arg)))
                # Pin the executable and every absolute file argument (for example a
                # Python server script). Do not read file contents or expose paths to Pi.
                pinned=[_stamp(cmd)]
                for v in args:
                    a=Path(v)
                    if a.is_absolute() and a.is_file():pinned.append(_stamp(a.resolve(strict=True)))
                fingerprint=hashlib.sha256(_canonical([hashlib.sha256(raw).hexdigest(),alias,pinned]).encode()).hexdigest()
                self.tools[alias]=Tool(alias,str(Path(item["command"])),tuple(args),str(cwd),name,arg,fingerprint)
        except McpError:raise
        except (OSError,ValueError,TypeError,UnicodeError):raise McpError("mcp_invalid_config",503) from None
    @classmethod
    def from_environment(cls):
        p=os.environ.get("RIO_MCP_CONFIG")
        _need(bool(p),"mcp_not_configured",503)
        return cls(p)
    def prepare(self,target,message):
        _need(sdk_available(),"mcp_sdk_not_installed",503)
        _need(_text(target,90) and isinstance(message,str) and len(message.encode("utf-8"))<=8192,"mcp_invalid_target")
        alias,sep,value=target.partition(":");tool=self.tools.get(alias)
        _need(tool is not None,"mcp_tool_not_configured",503)
        _need(re.search(r"(?<![A-Za-z0-9_-])"+re.escape(alias)+r"(?![A-Za-z0-9_-])",message) and (not value or value in message),"mcp_unprovided_target",403)
        _need(bool(sep)==(tool.argument is not None),"mcp_invalid_target")
        tool.target(value)
        scope=self.review_scope(tool,target)
        return scope,{"target":target,"fingerprint":tool.fingerprint}
    @staticmethod
    def review_scope(tool,target):
        # Show the exact server-side tool name when the owner-facing alias differs.
        label=tool.alias if tool.name==tool.alias else tool.alias+"/"+tool.name
        scope="MCP "+label+target[len(tool.alias):]
        _need(len(scope.encode())<=95,"mcp_scope_too_long",409)
        return scope
    def resolve(self,params):
        _need(sdk_available(),"mcp_sdk_not_installed",503)
        _need(type(params) is dict and set(params)=={"target","fingerprint"},"mcp_invalid_target")
        target=params["target"];_need(_text(target,90),"mcp_invalid_target")
        alias,sep,value=target.partition(":");tool=self.tools.get(alias)
        _need(tool is not None and params["fingerprint"]==tool.fingerprint,"mcp_configuration_changed",409)
        _need(bool(sep)==(tool.argument is not None),"mcp_invalid_target")
        return tool,tool.target(value)
    def invoke(self,params,cancelled=lambda:False,on_call=lambda:True):
        # Reparse owner configuration at execution; never trust an old prepared entry.
        tool,args=McpRegistry(self.path).resolve(params)
        if cancelled():raise McpError("mcp_cancelled",409)
        _need(sdk_available(),"mcp_sdk_not_installed",503)
        try:return asyncio.run(_invoke(tool,args,cancelled,on_call))
        except McpError:raise
        except ImportError:raise McpError("mcp_sdk_not_installed",503) from None
        except Exception:raise McpError("mcp_tool_failed",502) from None

async def _invoke(tool,args,cancelled,on_call):
    from mcp import Client,StdioServerParameters,stdio_client
    # SDK v2 negotiates modern/legacy protocol, inherits only its documented
    # minimal env. No gateway/provider credentials are passed to the child.
    p=StdioServerParameters(command=tool.command,args=list(tool.args),cwd=tool.cwd,env={},encoding_error_handler="strict")
    call_started=False;verified_failure=False
    async def operation():
        nonlocal call_started,verified_failure
        with open(os.devnull,"w") as quiet:
            async with Client(stdio_client(p,errlog=quiet),read_timeout_seconds=MCP_TIMEOUT,cache=None) as client:
                try:
                    listed=await client.list_tools()
                    matches=[x for x in listed.tools if x.name==tool.name]
                    _need(len(matches)==1,"mcp_tool_schema_changed",409)
                    schema=matches[0].input_schema
                    _need(type(schema) is dict and schema.get("type")=="object","mcp_tool_schema_changed",409)
                    props=schema.get("properties",{});required=schema.get("required",[])
                    _need(type(props) is dict and type(required) is list and set(required)<=set(args) and set(props)==set(args),"mcp_tool_schema_changed",409)
                    if args:_need(all(type(props[k]) is dict and props[k].get("type")=="string" for k in args),"mcp_tool_schema_changed",409)
                    if cancelled() or not on_call():raise McpError("mcp_cancelled",409)
                    # This claim occurs immediately before the SDK call. Once
                    # admitted, a lost response cannot prove that the remote
                    # tool did not perform its operation.
                    call_started=True
                    result=await client.call_tool(tool.name,args,read_timeout_seconds=MCP_TIMEOUT)
                    row=result.model_dump(mode="json",exclude_none=True)
                    verified_failure=row.get("is_error") is True and row.get("result_type","complete")=="complete"
                    _need(not row.get("is_error") and row.get("result_type","complete")=="complete","mcp_tool_failed",502)
                    content=row.get("content",[])
                    _need(type(content) is list and all(type(x) is dict and x.get("type")=="text" and isinstance(x.get("text"),str) for x in content),"mcp_result_unsupported",502)
                    # Discard protocol metadata and resource/image blocks. No URL is fetched.
                    output={"tool":tool.alias,"content":[x["text"] for x in content]}
                    structured=row.get("structured_content")
                    if structured is not None:
                        _need(type(structured) is dict,"mcp_result_unsupported",502)
                        output["structured_content"]=structured
                    _need(len(_canonical(output).encode())<=MAX_RESULT,"mcp_result_too_large",413)
                    return output
                except McpError as failure:
                    return failure
    task=asyncio.create_task(operation());deadline=asyncio.get_running_loop().time()+MCP_TIMEOUT
    try:
        while not task.done():
            if cancelled():raise McpError("mcp_cancelled",409)
            if asyncio.get_running_loop().time()>=deadline:raise McpError("mcp_timeout",504)
            await asyncio.wait({task},timeout=.05)
        if cancelled():raise McpError("mcp_cancelled",409)
        result=task.result()
        if isinstance(result,McpError):raise result
        return result
    except McpError as failure:
        if call_started and not verified_failure:failure.outcome_unconfirmed=True
        raise
    except (asyncio.CancelledError,Exception):
        # SDK transport/process exceptions may be wrapped in an exception
        # group. Preserve the call boundary, never retry a possible side effect.
        raise McpError("mcp_tool_failed",502,outcome_unconfirmed=call_started and not verified_failure) from None
    finally:
        if not task.done():
            task.cancel()
            try:await task
            except (asyncio.CancelledError,Exception):pass

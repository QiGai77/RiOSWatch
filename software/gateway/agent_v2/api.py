"""Attach Agent v2 to the existing authenticated RiOS gateway, no new listener."""
import json, os, re
from ..rio_gateway import APIError, MAX_BODY
from ..personal_memory import mutation_condition
from .engine import Engine, BraveSearch, strict_object, request_id
from .native import install_native

PREFIX="/v2/agent"
def decode(handler):
    if handler.headers.get("Transfer-Encoding") or handler.headers.get("Content-Type","").split(";")[0].lower()!="application/json":
        raise APIError(415,"json_required")
    try:
        length=int(handler.headers.get("Content-Length",""))
    except ValueError:raise APIError(400,"bad_length") from None
    if not 0<length<=MAX_BODY:raise APIError(413,"body_limit")
    try:
        raw=handler.rfile.read(length)
        if len(raw)!=length:raise ValueError("incomplete body")
        def reject_constant(s):raise ValueError("nonfinite JSON")
        fields=json.loads(raw,object_pairs_hook=strict_object,parse_constant=reject_constant)
        if type(fields) is not dict:raise ValueError("expected object")
        return fields
    except (ValueError,UnicodeError):raise APIError(400,"bad_json") from None

def install(server,*,search_key=None,engine=None):
    """Install endpoint extension on an already configured gateway server."""
    if hasattr(server,"agent_v2"):raise ValueError("agent v2 already installed")
    agent=engine or Engine(server.gateway,search=BraveSearch(search_key if search_key is not None else os.getenv("BRAVE_SEARCH_API_KEY","")))
    install_native(server.gateway.planner,agent)
    base=server.RequestHandlerClass
    class Handler(base):
        def route(self,method):
            if self.path!=PREFIX and not self.path.startswith(PREFIX+"/"):
                return super().route(method)
            try:
                gw=self.server.gateway
                if not gw.auth(self.headers.get("Authorization")):raise APIError(401,"unauthorized")
                if self.headers.get("X-RIO-Session")!=str(gw.epoch):raise APIError(409,"session_mismatch")
                if self.headers.get("Origin"):raise APIError(403,"browser_origin_not_allowed")
                path=self.path[len(PREFIX):]
                status=200
                if method=="GET" and path=="/capabilities":
                    result={"ok":True,"model":agent.model.available,"search":agent.search.available,"memory":True,"ops":["text","read","search","compose","emit"],"formats":["docx","md","txt","json","csv","source"],"requires_exact_approval":True,"physical_device_control":False}
                elif method=="GET" and path=="/memory":
                    result={"ok":True,"notes":[{k:r[k] for k in ("id","text","updated","revision")} for r in agent.memory.records()]}
                elif method=="POST" and path=="/memory":
                    data=decode(self);condition=mutation_condition(data,("session_epoch","id","text","confirm"))
                    agent.epoch(data["session_epoch"])
                    if data["confirm"] is not True:raise APIError(403,"memory_confirmation_required")
                    agent.memory.put(data["id"],data["text"],**condition);result={"ok":True}
                elif method=="POST" and path=="/memory/delete":
                    data=decode(self);condition=mutation_condition(data,("session_epoch","id","confirm"))
                    agent.epoch(data["session_epoch"])
                    if data["confirm"] is not True:raise APIError(403,"memory_confirmation_required")
                    agent.memory.remove(data["id"],**condition);result={"ok":True}
                elif method=="POST" and path=="/propose":
                    result=agent.propose(decode(self))
                elif method=="POST" and path=="/approve":
                    result=agent.approve(decode(self))
                elif method=="POST" and path=="/retry":
                    result=agent.retry(decode(self))
                elif method=="GET" and (m:=re.fullmatch(r"/proposals/([a-f0-9]{24})",path)):
                    with gw.cv:
                        p=agent.proposal(m[1])
                        result={"ok":True,"proposal":agent._public(p)}
                elif method=="GET" and (m:=re.fullmatch(r"/jobs/([1-9][0-9]{0,9})",path)):
                    result=agent.status(int(m[1]))
                else:raise APIError(404,"not_found")
                if result.get("ok") is False:status=result.get("status",400)
                self.send_json(status,result)
            except APIError as e:self.send_json(e.status,{"ok":False,"error":e.code})
            except (OSError,TimeoutError):self.close_connection=True
    server.RequestHandlerClass=Handler
    server.agent_v2=agent
    prior_close=server.server_close
    def server_close():
        agent.close()
        prior_close()
    server.server_close=server_close
    return server

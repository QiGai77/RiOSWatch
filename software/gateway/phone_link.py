"""Explicit, short-lived Android companion link. No device discovery or hidden sync."""
from __future__ import annotations
import argparse,copy,hashlib,hmac,ipaddress,json,os,re,secrets,ssl,threading,time,sqlite3,unicodedata
from pathlib import Path
from gateway.rio_gateway import APIError,serve_tls,provider_from_environment
from services.watch_services import ServiceError
SESSION_TTL=900;ABSOLUTE_TTL=6*3600;PAIR_TTL=300;HEARTBEAT_TTL=25;NOTICE_TTL=120;COMMAND_TTL=30
ID=re.compile(r"[A-Za-z0-9_.-]{1,64}\Z")
PKG=re.compile(r"[A-Za-z][A-Za-z0-9_]*(?:\.[A-Za-z][A-Za-z0-9_]*)+\Z")
NOTICE_ID=re.compile(r"[0-9a-f]{24}\Z")
MEDIA={"media.play","media.pause","media.next","media.previous","media.stop","media.volume"}
CALL={"call.answer","call.hangup"}
def canon(o):return json.dumps(o,ensure_ascii=False,sort_keys=True,separators=(",",":"),allow_nan=False)
def digest(s):return hashlib.sha256(s.encode()).hexdigest()
def check(v,code="bad_phone_fields",status=400):
    if not v:raise APIError(status,code)
def strict(o,keys):check(isinstance(o,dict) and set(o)==set(keys))
def ident(v,rx=ID):return isinstance(v,str) and bool(rx.fullmatch(v))
def plain(s,n,empty=False):
    try:return isinstance(s,str) and len(s.encode())<=n and (empty or bool(s.strip())) and not any(ord(c)<32 or 0x202a<=ord(c)<=0x202e or 0x2066<=ord(c)<=0x2069 for c in s)
    except UnicodeError:return False
def package(v):return ident(v,PKG) and len(v)<=120
def integer(v,a,b):return type(v) is int and a<=v<=b
def boolean(v):return type(v) is bool
def sensitive(title,body):
    return bool(re.search(r"(?i)(verification code|one.time password|\botp\b|验证码|校验码|动态码|安全码)",title+" "+body))

class PhoneLink:
    def __init__(self,pair_token,clock=time.monotonic,wall=time.time):
        check(isinstance(pair_token,str) and 32<=len(pair_token)<=128 and pair_token.isascii() and not any(c.isspace() for c in pair_token),"bad_setup_token")
        self.lock=threading.RLock();self.clock=clock;self.wall=wall
        self.pair_hash=digest(pair_token);self.pair_until=clock()+PAIR_TTL;self.attempts=5
        self.session=None;self.link_state="not_paired";self.media_mode=False;self.notices={};self.commands={};self.requests={}
        self.call={"state":"unavailable","id":None,"control":False}
        self.media={"state":"unavailable","id":None,"control":False,"app":None}
    def revoke(self,reason="revoked"):
        with self.lock:
            self.pair_hash=None;self.session=None;self.link_state=reason;self.notices.clear();self.commands.clear();self.requests.clear()
            self.call={"state":"unavailable","id":None,"control":False}
            self.media={"state":"unavailable","id":None,"control":False,"app":None}
    def fresh(self):
        now=self.clock()
        if self.session:
            if now>=self.session["expires"]:self.revoke("lease_expired")
            elif now-self.session["heartbeat"]>HEARTBEAT_TTL:self.revoke("heartbeat_lost")
        for k in list(self.notices):
            if now>=self.notices[k]["until"]:self.notices.pop(k,None)
        for c in self.commands.values():
            if now>=c["deadline"] and c["status"] in ("pending","claimed"):c["status"]="expired" if c["status"]=="pending" else "unconfirmed"
    def issue_pair_code(self):
        with self.lock:
            self.fresh()
            check(self.session is None,"phone_already_connected",409)
            token=secrets.token_urlsafe(32)
            self.pair_hash=digest(token);self.pair_until=self.clock()+PAIR_TTL;self.attempts=5
            return {"ok":True,"pair_token":token,"expires_in":PAIR_TTL}
    def pair(self,bearer,b):
        base=("packages","media_package","media_details","call_state","call_control")
        allowed=base
        if isinstance(b,dict):
            if "renewable" in b:allowed=allowed+("renewable",)
            if "watch_relay" in b:allowed=allowed+("watch_relay",)
        strict(b,allowed)
        renewable=b.get("renewable",False)
        watch_relay=b.get("watch_relay",False)
        check(boolean(renewable) and boolean(watch_relay))
        pkgs,mp=b["packages"],b["media_package"]
        check(isinstance(pkgs,list) and len(pkgs)<=12 and all(package(p) for p in pkgs) and len(set(pkgs))==len(pkgs))
        check(mp is None or package(mp));check(all(boolean(b[k]) for k in ("media_details","call_state","call_control")))
        check(not b["call_control"] or b["call_state"]);check(not b["media_details"] or mp is not None)
        with self.lock:
            self.fresh();check(self.pair_hash and self.session is None and self.clock()<self.pair_until and self.attempts>0,"phone_pair_expired",403)
            self.attempts-=1;check(hmac.compare_digest(digest(bearer),self.pair_hash),"phone_pair_denied",403)
            self.pair_hash=None;self.media_mode=mp is not None;token=secrets.token_urlsafe(32);sid=secrets.token_hex(16);now=self.clock()
            absolute=ABSOLUTE_TTL if renewable else SESSION_TTL
            self.link_state="connected"
            self.session={"id":sid,"hash":digest(token),"expires":now+SESSION_TTL,"absolute_expires":now+absolute,"renewable":renewable,"watch_relay":watch_relay,"heartbeat":now,"packages":set(pkgs),
                "media_package":mp,"media_details":b["media_details"],"call_state":b["call_state"],"call_control":b["call_control"]}
            return {"ok":True,"session":sid,"token":token,"expires_in":SESSION_TTL,"absolute_expires_in":absolute,"renewable":renewable,"watch_relay":watch_relay}
    def renew(self,bearer,sid):
        with self.lock:
            s=self.auth(bearer,sid);check(s["renewable"],"phone_renewal_not_authorized",403)
            now=self.clock()
            s["expires"]=min(now+SESSION_TTL,s["absolute_expires"])
            s["heartbeat"]=now
            return {"ok":True,"expires_in":int(s["expires"]-now),"absolute_expires_in":int(s["absolute_expires"]-now)}
    def auth(self,bearer,sid):
        self.fresh();check(self.session and sid==self.session["id"] and hmac.compare_digest(digest(bearer),self.session["hash"]),"phone_unauthorized",401)
        return self.session
    def notice(self,nid,pkg,title,body,source):
        # RAM only, short retention. Preserve exact package internally for auth.
        old=self.notices.pop(nid,None)
        self.notices[nid]={"id":nid,"app":pkg[:48],"package":pkg,"title":title,"body":body,"source":source,
            "read":bool(old and old["read"]),"received_at":int(self.wall()),"until":self.clock()+NOTICE_TTL}
        while len(self.notices)>16:self.notices.pop(next(iter(self.notices)))
    def event(self,bearer,sid,b):
        with self.lock:
            s=self.auth(bearer,sid);check(isinstance(b,dict));kind=b.get("kind")
            if kind=="heartbeat":strict(b,("kind",))
            elif kind=="notice":
                mode=b.get("mode")
                strict(b,("kind","package","id","mode") if mode=="metadata" else ("kind","package","id","mode","title","body","selected"))
                pkg,nid=b["package"],b["id"];check(pkg in s["packages"] and ident(nid,NOTICE_ID),"phone_notice_scope",403)
                key="ph-"+nid
                previous=self.notices.get(key)
                check(not previous or previous["package"]==pkg,"phone_notice_id_conflict",409)
                if mode=="metadata":self.notice(key,pkg,"New notification","Content not shared","phone_metadata")
                elif mode=="selected":
                    old=self.notices.get(key)
                    check(b["selected"] is True and old and old["package"]==pkg,"phone_notice_not_selected",403)
                    check(plain(b["title"],96) and plain(b["body"],256,True) and not sensitive(b["title"],b["body"]),"sensitive_or_invalid_notice",403)
                    self.notice(key,pkg,b["title"],b["body"],"phone_selected")
                else:check(False)
            elif kind=="notice_remove":
                strict(b,("kind","id","package"));check(b["package"] in s["packages"] and ident(b["id"],NOTICE_ID),"phone_notice_scope",403)
                k="ph-"+b["id"]
                if k in self.notices and self.notices[k]["package"]==b["package"]:self.notices.pop(k)
            elif kind=="call":
                strict(b,("kind","id","state","control"))
                state,cid,control=b["state"],b["id"],b["control"]
                check(s["call_state"] and state in ("idle","ringing","active","held","dialing","unavailable") and boolean(control),"phone_call_scope",403)
                if state in ("idle","unavailable"):check(cid is None and not control)
                else:check(ident(cid) and (not control or s["call_control"]))
                old=self.call;self.call={"id":cid,"state":state,"control":control}
                for k in list(self.notices):
                    if k.startswith("ph-call-") and (state!="ringing" or k!="ph-call-"+str(cid)):self.notices.pop(k)
                if state=="ringing" and self.call!=old:self.notice("ph-call-"+cid,"Phone","Incoming call","Review and confirm on phone","phone_call")
            elif kind=="media":
                strict(b,("kind","package","id","state","title","artist","duration_ms","position_ms","volume","actions"))
                state,mid,acts=b["state"],b["id"],b["actions"]
                check(s["media_package"] is not None and b["package"]==s["media_package"] and state in ("playing","paused","stopped","unavailable"),"phone_media_scope",403)
                check((mid is None and state=="unavailable" and acts==[]) or (state!="unavailable" and ident(mid)))
                check(plain(b["title"],96,True) and plain(b["artist"],64,True) and integer(b["duration_ms"],0,0xffffffff) and integer(b["volume"],0,100))
                check(b["position_ms"] is None or integer(b["position_ms"],0,b["duration_ms"]))
                check(isinstance(acts,list) and len(acts)<=6 and all(a in MEDIA for a in acts) and len(set(acts))==len(acts))
                self.media={"state":state,"id":mid,"control":bool(acts),"app":b["package"],"title":(b["title"] if s["media_details"] else "") or "Phone media",
                    "artist":b["artist"] if s["media_details"] else "","duration_ms":b["duration_ms"],"position_ms":b["position_ms"],"volume":b["volume"],"actions":acts}
            else:check(False,"unknown_phone_event")
            if kind in ("call","media"):
                # A pending approval is for the previously observed exact
                # target. Once it becomes unavailable, do not let it block a
                # current target or revive if the old ID later reappears.
                # Claimed commands remain unconfirmed until result/expiry.
                for c in self.commands.values():
                    if c["status"]=="pending":
                        try:self.target(c["action"],c["target_id"])
                        except APIError:c["status"]="stale"
            s["heartbeat"]=self.clock();return {"ok":True,"expires_in":int(s["expires"]-self.clock())}
    def target(self,action,target):
        if action in CALL:
            check(self.call["control"] and self.call["id"]==target,"phone_call_unavailable",409)
            check((action=="call.answer" and self.call["state"]=="ringing") or (action=="call.hangup" and self.call["state"] in ("active","held","dialing")),"phone_call_changed",409)
            return "call"
        check(self.media["id"]==target and action in self.media.get("actions",[]),"phone_media_unavailable",409)
        return self.media["app"]
    @staticmethod
    def public(c):return {k:v for k,v in c.items() if k!="deadline"}
    def queue(self,b):
        strict(b,("request_id","action","target_id","value"))
        rid,a,target,val=b["request_id"],b["action"],b["target_id"],b["value"]
        check(ident(rid) and isinstance(a,str) and a in CALL|MEDIA and ident(target))
        check(integer(val,0,100) if a=="media.volume" else val is None)
        with self.lock:
            self.fresh();check(self.session,"phone_not_connected",503)
            sig=canon(b)
            if rid in self.requests:
                prior,jid=self.requests[rid];check(prior==digest(sig),"phone_request_conflict",409)
                check(jid in self.commands,"phone_replay_expired",409)
                return self.public(self.commands[jid])
            # retain compact request hashes for the entire explicitly bounded
            # phone pairing; old commands cannot be silently re-enqueued.
            check(len(self.requests)<4096,"phone_command_limit",429)
            while len(self.commands)>=32:
                old=next((key for key,c in self.commands.items() if c["status"] not in ("pending","claimed")),None)
                check(old is not None,"phone_command_limit",429)
                del self.commands[old]
            check(not any(c["status"] in ("pending","claimed") for c in self.commands.values()),"phone_confirmation_pending",409)
            app=self.target(a,target);jid=secrets.token_hex(12)
            p={"id":jid,"action":a,"target_id":target,"value":val,"app":app,"expires_at":int(self.wall()+COMMAND_TTL)}
            c={**p,"digest":digest(canon(p)),"deadline":self.clock()+COMMAND_TTL,"status":"pending"}
            self.commands[jid]=c;self.requests[rid]=(digest(sig),jid);return self.public(c)
    def pending(self,bearer,sid):
        with self.lock:
            s=self.auth(bearer,sid);s["heartbeat"]=self.clock();return {"ok":True,"commands":[self.public(c) for c in self.commands.values() if c["status"]=="pending"]}
    def claim(self,bearer,sid,b):
        strict(b,("id","digest","decision"))
        with self.lock:
            self.auth(bearer,sid);c=self.commands.get(b["id"]) if ident(b["id"]) else None
            check(c and isinstance(b["digest"],str) and hmac.compare_digest(c["digest"],b["digest"]) and c["status"]=="pending" and b["decision"] in ("approve","reject"),"phone_command_invalid",409)
            if b["decision"]=="reject":
                c["status"]="rejected";return {"ok":True,"command":self.public(c)}
            try:self.target(c["action"],c["target_id"])
            except APIError:c["status"]="stale";raise
            c["status"]="claimed";return {"ok":True,"command":self.public(c)}
    def result(self,bearer,sid,b):
        strict(b,("id","digest","status"))
        with self.lock:
            self.auth(bearer,sid);c=self.commands.get(b["id"]) if ident(b["id"]) else None
            check(c and isinstance(b["digest"],str) and hmac.compare_digest(c["digest"],b["digest"]) and c["status"]=="claimed","phone_command_invalid",409)
            check(b["status"] in ("dispatched","stale","unsupported","failed"));c["status"]=b["status"];return {"ok":True}
    def status(self):
        with self.lock:
            self.fresh();now=self.clock();s=self.session
            lease_seconds=max(0,int(s["expires"]-now)) if s else 0
            absolute_seconds=max(0,int(s["absolute_expires"]-now)) if s else 0
            return {"ok":True,"connected":s is not None,"link_state":self.link_state,"lease_seconds":lease_seconds,"absolute_lease_seconds":absolute_seconds,"renewable":bool(s and s["renewable"]),
                    "watch_relay":bool(s and s.get("watch_relay")),"call":copy.deepcopy(self.call),"media":copy.deepcopy(self.media),"commands":[self.public(c) for c in self.commands.values()]}
    @staticmethod
    def allowed_notice(row,policy):
        if row["source"]=="phone_call":return policy["allow_calls"]
        if policy["quiet_now"] or policy["mode"]=="off":return False
        if policy["mode"]=="all" or row["package"] in policy["packages"]:return True
        # Never inspect unshared notification content. Metadata can only match
        # an explicitly prioritized package, not title/body keywords.
        if row["source"]!="phone_selected":return False
        text=unicodedata.normalize("NFKC",row["title"]+" "+row["body"]).casefold()
        return any(term in text for term in policy["keywords"])
    def notice_snapshot(self,base,policy=None):
        if policy is None:policy={"mode":"all","packages":[],"keywords":[],"allow_calls":True,"quiet_now":False}
        with self.lock:
            self.fresh()
            visible=[n for n in reversed(list(self.notices.values())) if self.allowed_notice(n,policy)]
            rows=[{k:v for k,v in n.items() if k not in ("until","package")} for n in visible]
            personal=[n for n in base["items"] if n["id"].startswith("rio.personal.") and not n["read"]]
            other=[n for n in base["items"] if n not in personal]
            # Active ringing and unread events precede read history. Keep
            # personal reminders ahead of normal phone notifications.
            ringing=[n for n in rows if n["source"]=="phone_call" and not n["read"]]
            pending=[n for n in rows if not n["read"] and n not in ringing]
            if policy["mode"]=="important" and pending:
                # Reserve two of the eight native slots for explicitly matched
                # phone messages even during a burst of background task results.
                priority=personal[:4]+pending[:2]+personal[4:]+pending[2:]
            else:priority=personal+pending
            items=(ringing+priority+[n for n in other if not n["read"]]+[n for n in rows+other if n["read"]])[:16]
            return {**base,"status":"available","source":"paired_phone_and_owner_local","unread":sum(not n["read"] for n in items),"items":items,"phone_filter_status":policy.get("status","available")}
    def mark_read(self,nid,policy=None):
        with self.lock:
            self.fresh();check(nid in self.notices and (policy is None or self.allowed_notice(self.notices[nid],policy)),"phone_notice_not_found",404);self.notices[nid]["read"]=True
            return {k:v for k,v in self.notices[nid].items() if k not in ("until","package")}
    def media_selected(self):
        with self.lock:self.fresh();return self.media_mode
    def music_snapshot(self):
        with self.lock:
            self.fresh();m=self.media
            if not m.get("id"):return {"status":"unavailable","source":"paired_phone","state":"unavailable","playing":False,"volume":0,"position_ms":None,"selected":None,"playlist":[]}
            row={"id":m["id"],"title":m["title"],"artist":m["artist"],"duration_ms":m["duration_ms"]}
            return {"status":"available","source":"paired_phone","state":m["state"],"playing":m["state"]=="playing","volume":m["volume"],"position_ms":m["position_ms"],"selected":row,"playlist":[row]}
    def music_control(self,b):
        check(isinstance(b,dict));a=b.get("action")
        with self.lock:
            if a=="select":
                strict(b,("action","id"));check(b["id"]==self.media.get("id"),"phone_media_unavailable",409);return self.music_snapshot()
            strict(b,("action","volume") if a=="volume" else ("action",))
            cmd=self.queue({"request_id":secrets.token_hex(16),"action":"media."+("play" if a=="resume" else str(a)),"target_id":self.media.get("id"),"value":b.get("volume")})
            return {**self.music_snapshot(),"phone_confirmation":cmd}

class PhoneWatch:
    def __init__(self,base,link,policy_store=None):self.base=base;self.link=link;self.policy_store=policy_store
    def policy(self):
        try:policy=self.policy_store.phone_settings() if self.policy_store is not None else None
        except (OSError,sqlite3.Error,ValueError,TypeError,APIError):
            # Fail closed for paired notifications, not the ordinary inbox.
            policy={"mode":"off","packages":[],"keywords":[],"allow_calls":False,"quiet_now":True,"status":"unavailable"}
        return policy
    def notices(self,base):return self.link.notice_snapshot(base,self.policy())
    def __getattr__(self,k):return getattr(self.base,k)
    def snapshot(self):
        s=self.base.snapshot();s["notifications"]=self.notices(s["notifications"])
        if self.link.media_selected():s["music"]=self.link.music_snapshot()
        p=self.link.status();s["phone"]={"connected":p["connected"],"link_state":p["link_state"],"lease_seconds":p["lease_seconds"],"call":p["call"],"pending":p["call"]["control"] and any(c["action"] in CALL and c["status"] in ("pending","claimed") and c["target_id"]==p["call"]["id"] for c in p["commands"])}
        return s
    def handle(self,method,path,body=None,*,authenticated=False):
        if not authenticated:raise ServiceError(401,"unauthorized")
        try:
            if method=="GET":
                if path=="/v1/watch/snapshot":return self.snapshot()
                if path=="/v1/watch/notifications":return self.notices(self.base.notifications.snapshot())
                if path=="/v1/watch/music" and self.link.media_selected():return self.link.music_snapshot()
            if method=="POST" and path=="/v1/watch/notifications/read" and isinstance(body,dict) and isinstance(body.get("id"),str) and body["id"].startswith("ph-"):
                strict(body,("id",));return self.link.mark_read(body["id"],self.policy())
            if method=="POST" and path=="/v1/watch/music/control" and self.link.media_selected():return self.link.music_control(body)
            return self.base.handle(method,path,body,authenticated=authenticated)
        except APIError as e:raise ServiceError(e.status,e.code) from None
    def close(self):self.link.revoke();self.base.close()

def no_dup(pairs):
    o={}
    for k,v in pairs:
        if k in o:raise ValueError
        o[k]=v
    return o
def body(h):
    check(h.headers.get("Content-Type","").split(";")[0].lower()=="application/json" and not h.headers.get("Transfer-Encoding"),"json_required",415)
    try:n=int(h.headers.get("Content-Length",""))
    except ValueError:raise APIError(400,"bad_length") from None
    check(0<n<=4096,"body_limit",413);raw=h.rfile.read(n);check(len(raw)==n)
    try:o=json.loads(raw,object_pairs_hook=no_dup,parse_constant=lambda _: (_ for _ in ()).throw(ValueError()))
    except (ValueError,UnicodeError):raise APIError(400,"bad_json") from None
    check(isinstance(o,dict));return o
def install(server,pair_token):
    g=server.gateway;check(not hasattr(g,"phone_link") and pair_token!=g.token,"phone_token_must_be_separate")
    link=PhoneLink(pair_token);g.phone_link=link;g.watch=PhoneWatch(g.watch,link,g.personal.reminders)
    previous=server.RequestHandlerClass
    class PhoneHandler(previous):
        def route(self,method):
            path=self.path
            if not path.startswith("/v1/phone/"):return super().route(method)
            try:
                peer=ipaddress.ip_address(self.client_address[0]);local=ipaddress.ip_address(self.server.server_address[0])
                check(isinstance(self.connection,ssl.SSLSocket) or peer.is_loopback and local.is_loopback,"phone_tls_required",403)
                check(self.headers.get("Origin") is None,"cross_origin_blocked",403)
                auth=self.headers.get("Authorization","");check(auth.startswith("Bearer ") and len(auth)<=264 and auth.isascii(),"unauthorized",401)
                token=auth[7:];sid=self.headers.get("X-RIO-Phone-Session")
                if path.startswith("/v1/phone/watch/"):
                    check(g.auth(auth) and self.headers.get("X-RIO-Session")==str(g.epoch),"unauthorized",401)
                    if method=="GET" and path=="/v1/phone/watch/status":r=link.status()
                    elif method=="POST" and path=="/v1/phone/watch/request":r={"ok":True,"command":link.queue(body(self))}
                    elif method=="POST" and path=="/v1/phone/watch/revoke":
                        strict(body(self),());link.revoke();r={"ok":True}
                    elif method=="POST" and path=="/v1/phone/watch/pair-code":
                        strict(body(self),());r=link.issue_pair_code()
                    else:raise APIError(404,"not_found")
                elif method=="POST" and path=="/v1/phone/pair":r=link.pair(token,body(self))
                elif method=="POST" and path=="/v1/phone/event":r=link.event(token,sid,body(self))
                elif method=="POST" and path=="/v1/phone/renew":
                    strict(body(self),());r=link.renew(token,sid)
                elif method=="GET" and path=="/v1/phone/commands":r=link.pending(token,sid)
                elif method=="POST" and path=="/v1/phone/claim":r=link.claim(token,sid,body(self))
                elif method=="POST" and path=="/v1/phone/result":r=link.result(token,sid,body(self))
                elif method=="POST" and path=="/v1/phone/close":
                    strict(body(self),())
                    with link.lock:link.auth(token,sid);link.revoke()
                    r={"ok":True}
                elif path in ("/v1/phone/relay/snapshot","/v1/phone/relay/plan","/v1/phone/relay/plan/async") or path.startswith("/v1/phone/relay/plan/async/"):
                    with link.lock:
                        s=link.auth(token,sid)
                        check(s.get("watch_relay") is True,"phone_relay_not_authorized",403)
                    check(g.auth(self.headers.get("X-RIO-Watch-Auth","")),"watch_auth_required",401)
                    if method=="GET" and path=="/v1/phone/relay/snapshot":
                        r=g.snapshot()
                    elif method=="POST" and path in ("/v1/phone/relay/plan","/v1/phone/relay/plan/async"):
                        payload=body(self)
                        # On a weak link, reading a fragmented body may outlive
                        # revoke or lease/heartbeat expiry. Check authority at
                        # admission of the complete request, not just headers.
                        # Do not hold the phone lock during inference/dispatch.
                        with link.lock:
                            s=link.auth(token,sid)
                            check(s.get("watch_relay") is True,"phone_relay_not_authorized",403)
                        r=g.planner.plan_async(payload) if path.endswith("/async") else g.planner.plan(payload)
                        if path.endswith("/async") and r.get("status")=="accepted":
                            self.send_json(202,r);return
                    elif method=="GET" and (m:=re.fullmatch(r"/v1/phone/relay/plan/async/([A-Za-z0-9_.-]{1,80})",path)):
                        r=g.planner.plan_async_status(m[1],g.epoch)
                    else:
                        raise APIError(404,"not_found")
                else:raise APIError(404,"not_found")
                self.send_json(200,r)
            except APIError as e:self.send_json(e.status,{"ok":False,"error":e.code})
            except (OSError,TimeoutError):self.close_connection=True
            except (ValueError,TypeError,KeyError):self.send_json(400,{"ok":False,"error":"bad_phone_fields"})
    server.RequestHandlerClass=PhoneHandler
    return link

def show_setup(cert, pair):
    pem=Path(cert).read_text();first=pem[pem.index("-----BEGIN CERTIFICATE-----"):pem.index("-----END CERTIFICATE-----")+len("-----END CERTIFICATE-----")]
    fp=hashlib.sha256(ssl.PEM_cert_to_DER_cert(first)).hexdigest()
    print("Owner local one-time phone setup token (5 minutes):",pair,flush=True)
    print("Expected SHA-256 leaf certificate:",fp,flush=True)

def main():
    p=argparse.ArgumentParser();p.add_argument("--workspace",required=True);p.add_argument("--port",type=int,default=8765)
    p.add_argument("--tls-bind",required=True);p.add_argument("--tls-cert",required=True);p.add_argument("--tls-key",required=True)
    a=p.parse_args();token=os.getenv("RIO_GATEWAY_TOKEN","");pair=secrets.token_urlsafe(32)
    with serve_tls(a.workspace,token,a.tls_bind,a.tls_cert,a.tls_key,a.port,provider_from_environment()) as s:
        install(s,pair)
        print("Private phone endpoint: https://"+a.tls_bind+":"+str(s.server_port),flush=True)
        show_setup(a.tls_cert, pair)
        del pair
        try:s.serve_forever()
        except KeyboardInterrupt:pass
if __name__=="__main__":main()

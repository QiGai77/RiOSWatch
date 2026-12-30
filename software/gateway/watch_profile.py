"""Ephemeral watch profiles. Neither bearer keys nor settings enter planner history."""
import json
import hashlib
import urllib.parse
import secrets
import re

ROLES = ("Personal assistant", "Code reviewer", "Study coach", "Project lead")
TONES = ("Concise", "Warm", "Direct", "Detailed")
VOICES = ("stella", "tide")

LANGUAGES=("zh","en","ja")

def normalized_preferences(name,language,role,tone,voice):
    if not isinstance(name,str) or not 1<=len(name)<=32 or not name.isprintable() or any(c in "\r\n" for c in name) or language not in LANGUAGES or role not in ROLES or tone not in TONES or voice not in VOICES:
        raise ValueError("invalid preference")
    return dict(name=name,language=language,role=role,tone=tone,voice=voice)

def load_preferences(root):
    path=root/"watch-preferences.json"
    try:
        if path.is_symlink() or not path.is_file():return {}
        cfg=json.loads(path.read_text(encoding="utf-8"))
        return normalized_preferences(**cfg)
    except (OSError,TypeError,ValueError):return {}

def save_preferences(root,cfg):
    if __package__:
        from .rio_gateway import replace_verified_json_settings
    else:
        from rio_gateway import replace_verified_json_settings
    replace_verified_json_settings(root/"watch-preferences.json",cfg,".watch-pref-")

def preference_style(cfg):
    lang={"zh":"Chinese","en":"English","ja":"Japanese"}[cfg["language"]]
    # Data-delimited name never changes capability/approval rules.
    return f"Role: {cfg['role']}. Tone: {cfg['tone']}. Reply language: {lang}. Address user by display name {json.dumps(cfg['name'],ensure_ascii=False)}."


class Compatible:
    def __init__(self, base, model, key):
        parsed = urllib.parse.urlsplit(base)
        local = parsed.hostname in ("127.0.0.1", "::1", "localhost")
        if (not parsed.hostname or parsed.username is not None or parsed.password is not None
                or parsed.fragment or parsed.query or parsed.port == 0
                or (parsed.scheme != "https" and not (local and parsed.scheme == "http"))
                or not model.strip() or not base.isascii() or not key.isascii()
                or any(not field.isprintable() for field in (base, model, key))):
            raise ValueError("invalid endpoint")
        self.endpoint = base.rstrip("/")
        if not self.endpoint.endswith("/chat/completions"):
            self.endpoint += "/chat/completions"
        self.model = model
        self._key = key



def configure(planner, data):
    """Apply one owner-authorized profile mutation per native request ID."""
    if __package__:
        from .rio_gateway import APIError, REQUEST
    else:
        from rio_gateway import APIError, REQUEST
    if not isinstance(data,dict) or set(data)!={"request_id","session_epoch","conversation_id","message"}:
        raise APIError(400,"profile_rejected")
    planner._epoch(data["session_epoch"])
    cid=data["conversation_id"];rid=data["request_id"];message=data["message"]
    if (not isinstance(cid,str) or not re.fullmatch(r"watch-[A-Za-z0-9_-]{1,72}",cid)
        or not isinstance(rid,str) or not REQUEST.fullmatch(rid) or re.fullmatch(r"personal-[a-f0-9]{48}",rid)
        or not isinstance(message,str) or not 1<=len(message)<=4096):
        raise APIError(400,"profile_rejected")
    # The profile contains a possible API key. Neither the replay signature
    # cache nor its SQLite ledger should store the original message/key.
    digest=hashlib.sha256(json.dumps(data,sort_keys=True,separators=(",",":"),ensure_ascii=True).encode()).hexdigest()
    signature=json.dumps(["profile",digest],separators=(",",":"))
    with planner.lock:
        prior=planner._request(rid,signature)
        if prior is not None:return prior
    try:
        return _configure_profile(planner,cid,rid,message,signature,APIError)
    except Exception as exc:
        failure=exc if isinstance(exc,APIError) else APIError(400,"profile_rejected")
        with planner.lock:
            if planner.requests.cancelled(rid):raise APIError(409,"plan_cancelled") from None
            planner.requests[rid]=(signature,failure)
        raise failure from None

def _configure_profile(planner,cid,rid,message,signature,APIError):
    fields=message.split("\n");kind=fields[0]
    candidate=None;old=None;claimed=False;installed=False;reserved=False
    def ensure_live():
        if planner.requests.cancelled(rid):raise APIError(409,"plan_cancelled")
        if planner.gateway.closing:raise APIError(503,"gateway_closing")
    def close_provider(provider):
        try:
            if provider and callable(getattr(provider,"close",None)):provider.close()
        except Exception:pass
    try:
        with planner.lock:
            ensure_live()
            prior=planner.profiles.get(cid,{}).get("provider")
        if kind in ("model","reset") and prior and callable(getattr(prior,"expire_old",None)):
            prior.expire_old()
        if kind=="model":
            base,model,key=fields[1:]
            target=Compatible(base,model,key)
            from gateway.pi_bridge import compatible_provider
            # Reserve only the local scope. The actual SDK connectivity probe
            # must not hold either the planner lock or gateway condition.
            with planner.lock:
                ensure_live()
                if cid in planner.busy or len(planner.busy)>=planner.max_parallel or (cid not in planner.profiles and len(planner.profiles)>=16):raise ValueError("busy")
                if any(planner.plan_conversations.get(pid)==cid and planner._current(pid)["state"] in ("pending","submitting") for pid in planner.proposals):raise ValueError("busy")
                prior=planner.profiles.get(cid,{}).get("provider")
                if prior and getattr(prior,"turns",{}):raise ValueError("busy")
                if any(r.get("conversation_id")==cid and r["state"] in ("awaiting_approval","running") for r in planner.pi_runs.values()):raise ValueError("busy")
                reserved=cid not in planner.profiles
                planner.profiles.setdefault(cid,{})
                planner.busy.add(cid);claimed=True
            candidate=compatible_provider(planner.gateway.run,target)
        elif kind=="preferences":
            cfg=normalized_preferences(*fields[1:])
        elif kind=="style":
            role,tone,voice=fields[1:]
            if role not in ROLES or tone not in TONES or voice not in VOICES:raise ValueError("invalid preference")
        elif fields!=["reset"]:raise ValueError("unknown setting")
        safe="\n".join(fields[:-1] if kind=="model" else fields)
        result={"ok":True,"engine":"local","text":safe,"proposal":None}
        with planner.lock:
            ensure_live()
            if kind!="model" and (cid in planner.busy or (kind!="preferences" and cid not in planner.profiles and len(planner.profiles)>=16)):
                raise ValueError("busy")
            if kind=="reset":
                if any(r.get("conversation_id")==cid and r["state"] in ("awaiting_approval","running") for r in planner.pi_runs.values()):raise ValueError("busy")
                if any(planner.plan_conversations.get(pid)==cid and planner._current(pid)["state"] in ("pending","submitting") for pid in planner.proposals):raise ValueError("busy")
                prior=planner.profiles.get(cid,{}).get("provider")
                if prior and getattr(prior,"turns",{}):raise ValueError("busy")
            if kind=="preferences":
                # These are owner-global settings: a new watch session must
                # not consume a provider/style slot merely to save them.
                # plan() already projects the current global fallback.
                save_preferences(planner.gateway.profile_dir,cfg)
                planner.watch_preferences=cfg
                planner.gateway.watch_voice=cfg["voice"]
                # An explicit global Save supersedes this scope's older style
                # override, without dropping its provider or reset generation.
                profile=planner.profiles.get(cid)
                if profile is not None:
                    profile.pop("style",None)
                    if not profile:planner.profiles.pop(cid,None)
            else:
                profile=planner.profiles.setdefault(cid,{})
                if kind=="style":
                    profile["style"]=f"Role: {role}. Tone: {tone}. Use the user’s language."
                    planner.gateway.watch_voice=voice
                else:
                    planner.histories.pop(cid,None)
                    profile["generation"]=secrets.token_hex(16)
                    old=profile.get("provider")
                    if kind=="model":
                        profile["provider"]=candidate
                        planner.watch_model_cid=cid
                        installed=True
                    else:
                        profile.pop("provider",None)
                        if planner.watch_model_cid==cid:planner.watch_model_cid=None
            # Linearize the mutation and receipt against /v1/plan/cancel.
            planner.requests.finish_reserved(rid,signature,result.copy())
            if claimed:
                planner.busy.discard(cid);claimed=False
        close_provider(old)
        return result
    finally:
        if claimed:
            with planner.lock:
                planner.busy.discard(cid)
                if reserved and not installed:planner.profiles.pop(cid,None)
        if candidate is not None and not installed:close_provider(candidate)

def configure_action(planner, data):
    """Bind the entire authenticated watch mutation to one request receipt.

    A lost HTTP response may be retried after another setting or deletion.
    Return the original receipt rather than reapplying an old mutation or
    allowing the same request ID to acquire different authority.
    """
    from gateway.rio_gateway import APIError
    if not isinstance(data,dict):raise ValueError("invalid watch action")
    planner._epoch(data.get("session_epoch"))
    def work():
        if planner.gateway.closing:raise APIError(503,"gateway_closing")
        try:return _configure_action(planner,data)
        except APIError:raise
        except Exception:raise APIError(400,"watch_action_rejected") from None
    return planner.gateway._idempotent("watch_action",data,work)


def _configure_action(planner, data):
    """Narrow authenticated owner-watch commands. No freeform execution or model.
    The native Save button is explicit consent; replay IDs are deterministic.
    """
    import hashlib, re, time
    planner._epoch(data.get("session_epoch"))
    cid=data.get("conversation_id")
    rid=data.get("request_id")
    if set(data)!={"session_epoch","conversation_id","request_id","message"} or not isinstance(cid,str) or not re.fullmatch(r"watch-[A-Za-z0-9_-]{1,72}",cid) or not isinstance(rid,str) or not re.fullmatch(r"[A-Za-z0-9_.-]{1,80}",rid):
        raise ValueError("invalid scope")
    fields=data["message"].split("\n")
    if fields[:1]!=["action"] or fields[-1:]!=["confirm"]:
        raise ValueError("confirmation required")
    personal=planner.gateway.personal
    if fields[1:2]==["daily_reminder"] and len(fields)==6:
        minute=int(fields[2]);offset=int(fields[3]);title=fields[4]
        if not 0<=minute<1440 or not -840<=offset<=840 or title not in ("Daily reminder","Morning reminder","Study reminder"):
            raise ValueError("invalid schedule")
        rule_id="watch-"+hashlib.sha256(rid.encode("ascii")).hexdigest()[:18]
        existing=next((r for r in personal.automations.list()["rules"] if r["id"]==rule_id),None)
        if existing is not None:
            config=existing["config"]
            if existing["title"]!=title or config["interval_s"]!=86400 or config["action"]!={"kind":"reminder"} or (config["first_due"]+offset*60)%86400!=minute*60:
                raise ValueError("request conflict")
        else:
            now=int(time.time());local=now+offset*60
            due=(local//86400)*86400+minute*60-offset*60
            if due<=now:due+=86400
            personal.automations.put({"id":rule_id,"title":title,"kind":"schedule","interval_s":86400,"first_due":due,"action":{"kind":"reminder"},"confirm":True})
        text="action\ndaily_reminder"
    elif fields[1:2]==["weekly_reminder"] and len(fields)==7:
        minute=int(fields[2]);offset=int(fields[3]);title=fields[4];mask=int(fields[5])
        if not 0<=minute<1440 or not -840<=offset<=840 or not 1<=mask<=126 or title not in ("Daily reminder","Morning reminder","Study reminder"):
            raise ValueError("invalid weekly schedule")
        now=int(time.time());local=now+offset*60;day=local//86400;weekday=(day+3)%7
        days=("Mon","Tue","Wed","Thu","Fri","Sat","Sun")
        existing={r["id"]:r for r in personal.automations.list()["rules"]}
        bodies=[]
        for i in range(7):
            if not (mask & (1<<i)):continue
            rid_day="watch-"+hashlib.sha256((rid+":"+str(i)).encode("ascii")).hexdigest()[:18]
            day_title=title+" · "+days[i]
            due=(day+(i-weekday)%7)*86400+minute*60-offset*60
            if due<=now:due+=7*86400
            if rid_day in existing:
                old=existing[rid_day];cfg=old["config"]
                if old["title"]!=day_title or cfg["interval_s"]!=604800 or cfg["action"]!={"kind":"reminder"} or (cfg["first_due"]+offset*60)%86400!=minute*60 or ((cfg["first_due"]+offset*60)//86400+3)%7!=i:
                    raise ValueError("request conflict")
                due=cfg["first_due"]
            bodies.append({"id":rid_day,"title":day_title,"kind":"schedule","interval_s":604800,"first_due":due,"action":{"kind":"reminder"},"confirm":True})
        personal.automations.put_new_reminders(bodies)
        text="action\nweekly_reminder"
    elif fields[1:2]==["quiet"] and len(fields)==7:
        enabled,start,end,offset=map(int,fields[2:6])
        if enabled not in (0,1) or not 0<=start<1440 or not 0<=end<1440 or not -840<=offset<=840:
            raise ValueError("invalid quiet hours")
        personal.reminders.quiet({"enabled":bool(enabled),"start_min":start,"end_min":end,"utc_offset_min":offset})
        text="action\nquiet"
    else:
        raise ValueError("unsupported watch action")
    return {"ok":True,"engine":"local","text":text,"proposal":None}

"""Ephemeral watch profiles. Neither bearer keys nor settings enter planner history."""
import json
import urllib.parse
import urllib.request

ROLES = ("Personal assistant", "Code reviewer", "Study coach", "Project lead")
TONES = ("Concise", "Warm", "Direct", "Detailed")
VOICES = ("stella", "tide")


class NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, *args):
        return None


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

    def choose(self, messages):
        body = json.dumps(dict(model=self.model, messages=messages, stream=False)).encode()
        req = urllib.request.Request(self.endpoint, data=body, headers={"Content-Type":"application/json"})
        if self._key:
            req.add_header("Authorization", "Bearer " + self._key)
        opener = urllib.request.build_opener(NoRedirect(), urllib.request.ProxyHandler({}))
        with opener.open(req, timeout=18) as response:
            payload = response.read(262145)
        if len(payload) > 262144:
            raise ValueError("response too large")
        content = json.loads(payload)["choices"][0]["message"]["content"]
        if not isinstance(content, str) or not content.strip():
            raise ValueError("empty answer")
        return {"text": content}


def configure(planner, data):
    planner._epoch(data.get("session_epoch"))
    cid = data["conversation_id"]
    if not isinstance(cid, str) or not cid.startswith("watch-") or len(cid)>80:
        raise ValueError("invalid scope")
    fields = data["message"].split("\n")
    kind = fields[0]
    if kind == "model":
        base, model, key = fields[1:]
        candidate = Compatible(base, model, key)
        candidate.choose([{"role":"user","content":"Reply OK."}])
    elif kind == "style":
        role, tone, voice = fields[1:]
        if role not in ROLES or tone not in TONES or voice not in VOICES:
            raise ValueError("invalid preference")
    elif fields != ["reset"]:
        raise ValueError("unknown setting")
    with planner.lock:
        if planner.busy or (cid not in planner.profiles and len(planner.profiles)>=16):
            raise ValueError("busy")
        profile = planner.profiles.setdefault(cid, {})
        if kind == "style":
            profile["style"] = f"Role: {role}. Tone: {tone}. Use the user’s language."
            planner.gateway.watch_voice = voice
        else:
            planner.histories.pop(cid, None)
            if kind == "model":
                profile["provider"] = candidate
            else:
                profile.pop("provider", None)
    safe = "\n".join(fields[:-1] if kind=="model" else fields)
    return {"ok":True, "engine":"local", "text":safe, "proposal":None}

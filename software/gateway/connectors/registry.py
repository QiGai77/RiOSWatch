"""Bounded typed tool registry for user-authorized, read-only service access."""
import base64
import binascii
import datetime as dt
import json
import os
import re
import threading
from email.message import Message
from types import MappingProxyType
from .transport import ConnectorError, HttpTransport, valid_token

MAX_TARGET_BYTES = 128
MAX_RESULTS = 8
MAX_MAIL_RESULTS = 5
MAX_OUTPUT_BYTES = 8192
_TOKEN_ENV = {
    "github": "RIO_CONNECT_GITHUB_TOKEN",
    "gmail": "RIO_CONNECT_GMAIL_TOKEN",
    "calendar": "RIO_CONNECT_CALENDAR_TOKEN",
    "drive": "RIO_CONNECT_DRIVE_TOKEN",
}
SCOPES = {
    "github": "fine-grained token: selected repositories, Metadata read, Issues read",
    "gmail": "https://www.googleapis.com/auth/gmail.readonly",
    "calendar": "https://www.googleapis.com/auth/calendar.events.readonly",
    "drive": "https://www.googleapis.com/auth/drive.metadata.readonly",
}
# The same exact {action,target} representation is used by Pi, the review
# card/digest and the trusted gateway. No arbitrary URLs, HTTP methods or scopes.
ACTIONS = MappingProxyType({
    "github.repos": ("github", "List accessible GitHub repositories", "all"),
    "github.repo_search": ("github", "Search accessible GitHub repositories", "GitHub search query"),
    "github.issues": ("github", "List open issues in one GitHub repository", "owner/repo"),
    "github.issue_search": ("github", "Search accessible GitHub issues", "GitHub issue search query"),
    "gmail.search": ("gmail", "Search Gmail and return up to five message summaries (From, Subject, Date)", "Gmail search query or all"),
    "gmail.message_metadata": ("gmail", "Read one Gmail message's metadata, not message body", "message ID"),
    "gmail.message": ("gmail", "Read one Gmail message's plain-text body; no attachments", "message ID"),
    "calendar.events": ("calendar", "Search primary calendar events over next 30 days", "literal keyword or upcoming"),
    "drive.files": ("drive", "Search Drive file names, metadata only; no downloads", "literal keyword or all"),
})
_ID = re.compile(r"[A-Za-z0-9_-]{1,128}\Z")
_OWNER = re.compile(r"[A-Za-z0-9][A-Za-z0-9-]{0,38}\Z")
_REPO = re.compile(r"[A-Za-z0-9_.-]{1,100}\Z")
_SENSITIVE = re.compile(
    r"(?i)\b(?:gh[pousr]_[A-Za-z0-9]{20,}|github_pat_[A-Za-z0-9_]{20,}|"
    r"ya29\.[A-Za-z0-9_./+-]{16,}|Bearer\s+[A-Za-z0-9._~+/-]{16,}={0,2})"
)
_MAIL_METADATA_FIELDS = "id,threadId,internalDate,payload(headers(name,value))"
# Only headers and inline bodies up to a bounded depth. No attachments API.
_PART_FIELDS = "mimeType,filename,headers(name,value),body(data,attachmentId)"
_MAIL_BODY_FIELDS = "id,threadId,internalDate,payload(" + _PART_FIELDS + ",parts(" + _PART_FIELDS + ",parts(" + _PART_FIELDS + ",parts(" + _PART_FIELDS + "))))"


def _clean_target(value):
    if not isinstance(value, str) or not value or value != value.strip():
        raise ConnectorError(400, "connector_invalid_target")
    try:
        if len(value.encode("utf-8")) > MAX_TARGET_BYTES:
            raise ConnectorError(400, "connector_invalid_target")
    except UnicodeError:
        raise ConnectorError(400, "connector_invalid_target") from None
    if any(not c.isprintable() for c in value):
        raise ConnectorError(400, "connector_invalid_target")
    return value


def _is_repo(value):
    parts = value.split("/")
    return (len(parts) == 2 and _OWNER.fullmatch(parts[0]) and _REPO.fullmatch(parts[1])
            and parts[1] not in (".", ".."))


def normalize(action, args):
    if not isinstance(action, str) or action not in ACTIONS:
        raise ConnectorError(400, "connector_action_denied")
    if not isinstance(args, dict) or set(args) != {"target"}:
        raise ConnectorError(400, "connector_invalid_args")
    target = _clean_target(args["target"])
    if action == "github.repos" and target != "all":
        raise ConnectorError(400, "connector_invalid_target")
    if action == "github.issues" and not _is_repo(target):
        raise ConnectorError(400, "connector_invalid_target")
    if action in ("gmail.message", "gmail.message_metadata") and not _ID.fullmatch(target):
        raise ConnectorError(400, "connector_invalid_target")
    return {"target": target}


def tool_schemas(actions=None):
    return [
        {"action": action, "provider": ACTIONS[action][0], "description": ACTIONS[action][1],
         "parameters": {"type": "object", "properties": {"target": {"type": "string", "description": ACTIONS[action][2],
            "minLength": 1, "maxLength": MAX_TARGET_BYTES}}, "required": ["target"], "additionalProperties": False},
         "read_only": True, "requires_exact_approval": True}
        for action in (ACTIONS if actions is None else actions)
    ]


def _obj(value):
    if not isinstance(value, dict):
        raise ConnectorError(502, "connector_invalid_response")
    return value


def _rows(value):
    if not isinstance(value, list):
        raise ConnectorError(502, "connector_invalid_response")
    return [_obj(row) for row in value[:MAX_RESULTS]]


def _utf8(value, limit):
    if not isinstance(value, str):
        return ""
    # Remove control chars while retaining natural line breaks and tabs.
    value = "".join(c if (c.isprintable() or c in "\n\t") else " " for c in value)
    return value.encode("utf-8", errors="replace")[:limit].decode("utf-8", errors="ignore")


def _integer(value):
    return value if type(value) is int and 0 <= value <= 2**53-1 else None


def _headers(payload, redact):
    hs = payload.get("headers", [])
    if not isinstance(hs, list):
        return {}
    result = {}
    for row in hs[:64]:
        if isinstance(row, dict):
            name, value = row.get("name"), row.get("value")
            if isinstance(name, str) and name.lower() in ("from", "subject", "date", "content-disposition") and isinstance(value, str):
                result.setdefault(name.lower(), _utf8(redact(value), 300))
    return result


def _attachment_part(payload):
    if payload.get("filename"):
        return True
    # Inspect original MIME metadata before truncation, and do not let the
    # first of conflicting duplicate headers hide an attachment disposition.
    headers = payload.get("headers", [])
    if not isinstance(headers, list) or len(headers) > 64:
        return True
    dispositions = 0
    for row in headers:
        if not isinstance(row, dict) or not isinstance(row.get("name"), str) or not isinstance(row.get("value"), str):
            return True
        name = row["name"].strip().casefold()
        value = row["value"]
        if name == "content-disposition":
            dispositions += 1
            # Only unqualified inline content is in scope; named inline parts
            # and ambiguous/malformed dispositions remain excluded.
            if dispositions > 1 or value.strip().casefold() != "inline":
                return True
        elif name == "content-type":
            try:
                msg = Message()
                msg["Content-Type"] = value
                if msg.get_param("name", header="Content-Type") is not None:
                    return True
            except (TypeError, ValueError):
                return True
    return False


def _plain(payload, redact, depth=0):
    if depth > 3 or not isinstance(payload, dict) or _attachment_part(payload):
        return ""
    mime = payload.get("mimeType")
    if mime == "text/plain":
        body = payload.get("body")
        if not isinstance(body, dict) or body.get("attachmentId"):
            return ""
        text = body.get("data")
        if not isinstance(text, str) or len(text) > 64 * 1024 or not re.fullmatch(r"[A-Za-z0-9_-]*={0,2}", text):
            return ""
        try:
            decoded = base64.b64decode(text + "=" * (-len(text) % 4), altchars=b"-_", validate=True)
            return _utf8(redact(decoded.decode("utf-8", errors="replace")), 4096)
        except (ValueError, UnicodeError, binascii.Error):
            return ""
    if isinstance(mime, str) and mime.startswith("multipart/"):
        parts = payload.get("parts", [])
        if isinstance(parts, list):
            for p in parts[:12]:
                value = _plain(p, redact, depth+1)
                if value:
                    return value
    return ""


class ConnectorRegistry:
    """Opt-in token store. The caller is a trusted owner-approved gateway path.

    Tokens are scoped to their named service. Discovery reports config presence,
    not a successful connection; actual calls occur only on dispatch.
    """
    def __init__(self, tokens=None, *, transport=None, clock=None):
        self._tokens = {}
        for name, token in (tokens or {}).items():
            if name not in _TOKEN_ENV:
                raise ConnectorError(400, "connector_invalid_config")
            if token:
                if not valid_token(token):
                    raise ConnectorError(400, "connector_invalid_config")
                self._tokens[name] = token
        self._state_lock = threading.Lock()
        self._states = {name: "unverified" if name in self._tokens else "not_configured" for name in _TOKEN_ENV}
        self._transport = transport if transport is not None else HttpTransport()
        self._clock = clock or (lambda: dt.datetime.now(dt.timezone.utc))

    @classmethod
    def from_environment(cls, env=None, **kwargs):
        # Deliberately do not read standard app/CLI tokens, credential caches,
        # cookies or refresh tokens; only dedicated owner-supplied env variables.
        env = os.environ if env is None else env
        return cls({name: env.get(key) for name, key in _TOKEN_ENV.items()}, **kwargs)

    def status(self):
        with self._state_lock:
            return {name: {"configured": name in self._tokens, "read_only": True, "scope": SCOPES[name],
                           "connection_state": self._states[name]} for name in _TOKEN_ENV}

    def schemas(self):
        return tool_schemas(action for action, (provider, _, _) in ACTIONS.items() if provider in self._tokens)

    def normalize(self, action, args):
        result = normalize(action, args)
        if any(secret in result["target"] for secret in self._tokens.values()) or _SENSITIVE.search(result["target"]):
            raise ConnectorError(400, "connector_sensitive_target_denied")
        return result

    def _get(self, provider, path, params):
        token = self._tokens.get(provider)
        if token is None:
            raise ConnectorError(503, "connector_not_configured")
        # Transport is host-owned; no model identity or arbitrary URL can enter.
        with self._state_lock:
            if self._states[provider] == "reauthorize_required":
                raise ConnectorError(401, "connector_reauth_required")
        try:
            result = self._transport.get(provider, path, params, token)
        except ConnectorError as exc:
            state = ("reauthorize_required" if exc.code == "connector_reauth_required" else
                     "scope_denied_or_rate_limit" if exc.status == 403 else
                     "rate_limited" if exc.status == 429 else "unavailable")
            with self._state_lock:
                # Reauthorization is a sticky fence for this token instance.
                # A late timeout/rate-limit/scope error cannot reopen access.
                if self._states[provider] != "reauthorize_required":
                    self._states[provider] = state
            raise
        with self._state_lock:
            # A concurrently expired request cannot be masked by an older response.
            if self._states[provider] != "reauthorize_required":
                self._states[provider] = "verified"
        return result

    def _redact(self, value):
        if isinstance(value, str):
            for secret in self._tokens.values():
                value = value.replace(secret, "[redacted]")
            return _SENSITIVE.sub("[redacted]", value)
        if isinstance(value, list):
            return [self._redact(item) for item in value]
        if isinstance(value, dict):
            return {key: self._redact(item) for key, item in value.items()}
        return value

    def _display_text(self, value, limit):
        # Redact complete credentials before byte clipping can leave only a
        # prefix that no longer matches the secret or token pattern.
        return _utf8(self._redact(value), limit) if isinstance(value, str) else ""

    def _repo(self, row):
        return {"repo": self._display_text(row.get("full_name"), 140), "private": row.get("private") is True,
                "description": self._display_text(row.get("description"), 200),
                "default_branch": self._display_text(row.get("default_branch"), 64),
                "updated_at": self._display_text(row.get("updated_at"), 40)}

    def _issue(self, row):
        return {"number": _integer(row.get("number")), "title": self._display_text(row.get("title"), 240),
                "state": self._display_text(row.get("state"), 12), "updated_at": self._display_text(row.get("updated_at"), 40),
                "pull_request": "pull_request" in row,
                "repository": self._display_text(row.get("repository_url", "").removeprefix("https://api.github.com/repos/") if isinstance(row.get("repository_url"), str) else "", 140)}

    def _mail(self, message_id, body=False):
        if not isinstance(message_id, str) or not _ID.fullmatch(message_id):
            raise ConnectorError(502, "connector_invalid_response")
        path = "/gmail/v1/users/me/messages/" + message_id
        params = {"format": "full", "fields": _MAIL_BODY_FIELDS} if body else {
            "format": "metadata", "metadataHeaders": ["From", "Subject", "Date"],
            "fields": _MAIL_METADATA_FIELDS,
        }
        row = _obj(self._get("gmail", path, params))
        payload = row.get("payload", {})
        if not isinstance(payload, dict) or row.get("id") != message_id:
            raise ConnectorError(502, "connector_invalid_response")
        headers = _headers(payload, self._redact)
        result = {"id": message_id, "thread_id": self._display_text(row.get("threadId"), 128),
                  "from": headers.get("from", ""), "subject": headers.get("subject", ""), "date": headers.get("date", "")}
        if body:
            txt = _plain(payload, self._redact)
            result["plain_text"] = txt
            result["plain_text_available"] = bool(txt)
            result["body_limit_bytes"] = 4096
            result["attachments_fetched"] = False
        return result

    def _perform(self, action, target):
        if action == "github.repos":
            rows = self._get("github", "/user/repos", {"per_page": MAX_RESULTS, "sort": "updated", "direction": "desc"})
            return {"items": [self._repo(x) for x in _rows(rows)]}
        if action in ("github.repo_search", "github.issue_search"):
            kind = "repositories" if action == "github.repo_search" else "issues"
            query = target if kind == "repositories" else target + " is:issue"
            row = _obj(self._get("github", "/search/"+kind, {"q": query, "per_page": MAX_RESULTS, "sort": "updated", "order": "desc"}))
            project = self._repo if kind == "repositories" else self._issue
            return {"items": [project(x) for x in _rows(row.get("items"))],
                    "incomplete": row.get("incomplete_results") is True,
                    "total": _integer(row.get("total_count"))}
        if action == "github.issues":
            rows = self._get("github", "/repos/"+target+"/issues", {"state": "open", "per_page": MAX_RESULTS, "sort": "updated", "direction": "desc"})
            return {"items": [self._issue(x) for x in _rows(rows) if "pull_request" not in x]}
        if action == "gmail.search":
            params = {"maxResults": MAX_MAIL_RESULTS, "includeSpamTrash": "false", "fields": "messages(id,threadId),nextPageToken"}
            if target != "all":
                params["q"] = target
            row = _obj(self._get("gmail", "/gmail/v1/users/me/messages", params))
            messages = _rows(row.get("messages", []))[:MAX_MAIL_RESULTS]
            return {"items": [self._mail(x.get("id")) for x in messages], "more": bool(row.get("nextPageToken"))}
        if action in ("gmail.message_metadata", "gmail.message"):
            return {"message": self._mail(target, action == "gmail.message")}
        if action == "calendar.events":
            now = self._clock()
            end = now + dt.timedelta(days=30)
            params = {"timeMin": now.isoformat(), "timeMax": end.isoformat(), "singleEvents": "true",
                      "orderBy": "startTime", "maxResults": MAX_RESULTS,
                      "fields": "items(id,summary,start,end,status,location),nextPageToken"}
            if target != "upcoming":
                params["q"] = target
            row = _obj(self._get("calendar", "/calendar/v3/calendars/primary/events", params))
            def date(x):
                return self._display_text(x.get("dateTime", x.get("date", "")), 64) if isinstance(x, dict) else ""
            return {"items": [{"id":self._display_text(x.get("id"),128),"title":self._display_text(x.get("summary"),240),
                               "start":date(x.get("start")),"end":date(x.get("end")),"status":self._display_text(x.get("status"),24),
                               "location":self._display_text(x.get("location"),180)} for x in _rows(row.get("items", []))],
                    "more":bool(row.get("nextPageToken")),"window_days":30}
        if action == "drive.files":
            q = "trashed = false"
            if target != "all":
                literal = target.replace("\\", "\\\\").replace("'", "\\'")
                q += " and name contains '" + literal + "'"
            params = {"q":q,"pageSize":MAX_RESULTS,"orderBy":"modifiedTime desc","spaces":"drive",
                      "fields":"nextPageToken,files(id,name,mimeType,modifiedTime,size)"}
            row = _obj(self._get("drive", "/drive/v3/files", params))
            return {"items":[{"id":self._display_text(x.get("id"),128),"name":self._display_text(x.get("name"),240),
                              "mime_type":self._display_text(x.get("mimeType"),100),"modified_at":self._display_text(x.get("modifiedTime"),40),
                              "size":self._display_text(x.get("size"),24)} for x in _rows(row.get("files", []))],
                    "more":bool(row.get("nextPageToken")),"metadata_only":True}
        raise ConnectorError(400, "connector_action_denied")

    def dispatch(self, action, args):
        """Trusted host-only call after exact owner approval. No network on failure."""
        target = self.normalize(action, args)["target"]
        provider = ACTIONS[action][0]
        if provider not in self._tokens:
            raise ConnectorError(503, "connector_not_configured")
        try:
            data = self._redact(self._perform(action, target))
            result = {"ok": True, "provider": provider, "action": action,
                      "untrusted_external_content": True, "data": data}
            if len(json.dumps(result, ensure_ascii=False).encode("utf-8")) > MAX_OUTPUT_BYTES:
                # Preserve JSON structure rather than slicing bytes or returning
                # partial sensitive raw upstream text.
                if isinstance(data.get("items"), list):
                    result["truncated"] = True
                    while data["items"] and len(json.dumps(result, ensure_ascii=False).encode("utf-8")) > MAX_OUTPUT_BYTES:
                        data["items"].pop()
                else:
                    raise ConnectorError(413, "connector_output_limit")
            return result
        except ConnectorError:
            raise
        except (ValueError, TypeError, KeyError, AttributeError, UnicodeError, OSError, RecursionError):
            raise ConnectorError(502, "connector_invalid_response") from None

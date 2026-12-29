"""Fixed-origin HTTPS GET transport; no redirects, proxies or arbitrary URLs."""
import http.client
import json
import re
import ssl
import urllib.error
import urllib.parse
import urllib.request

MAX_RESPONSE = 256 * 1024
HOSTS = {
    "github": "api.github.com",
    "gmail": "gmail.googleapis.com",
    "calendar": "www.googleapis.com",
    "drive": "www.googleapis.com",
}
_PATHS = {
    "github": re.compile(r"(?:/user/repos|/search/(?:repositories|issues)|/repos/[A-Za-z0-9][A-Za-z0-9-]{0,38}/[A-Za-z0-9_.-]{1,100}/issues)\Z"),
    "gmail": re.compile(r"/gmail/v1/users/me/messages(?:/[A-Za-z0-9_-]{1,128})?\Z"),
    "calendar": re.compile(r"/calendar/v3/calendars/primary/events\Z"),
    "drive": re.compile(r"/drive/v3/files\Z"),
}
_TOKEN = re.compile(r"[A-Za-z0-9._~+/-]{16,4096}={0,2}\Z")


class ConnectorError(Exception):
    """Generic sanitized error code; never embeds service responses or tokens."""
    def __init__(self, status, code):
        self.status = status
        self.code = code
        super().__init__(code)


def valid_token(token):
    return isinstance(token, str) and bool(_TOKEN.fullmatch(token))


class NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, *args, **kwargs):
        return None


def _pairs(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError("duplicate")
        result[key] = value
    return result


def _bad_constant(_):
    raise ValueError("nonfinite")


class HttpTransport:
    def __init__(self, opener=None):
        # Explicitly do not transmit owner credentials through inherited proxy
        # configuration. Standard Python TLS verification remains enabled.
        self._opener = opener or urllib.request.build_opener(
            urllib.request.ProxyHandler({}), NoRedirect(),
            urllib.request.HTTPSHandler(context=ssl.create_default_context()),
        )

    def get(self, provider, path, params, token):
        if provider not in HOSTS or not isinstance(path, str) or not _PATHS[provider].fullmatch(path):
            raise ConnectorError(403, "connector_endpoint_denied")
        if ".." in path.split("/") or "." in path.split("/"):
            raise ConnectorError(403, "connector_endpoint_denied")
        if not isinstance(params, dict) or not valid_token(token):
            raise ConnectorError(400, "connector_invalid_config")
        # Registry supplies all parameter names, never an origin or a raw URL.
        query = urllib.parse.urlencode(params, doseq=True)
        if len(query) > 8192:
            raise ConnectorError(400, "connector_query_limit")
        url = "https://" + HOSTS[provider] + path + ("?" + query if query else "")
        headers = {
            "Authorization": "Bearer " + token,
            "Accept": "application/json",
            "User-Agent": "RiOS-ReadOnly-Connector/1",
            "Accept-Encoding": "identity",
        }
        if provider == "github":
            headers["Accept"] = "application/vnd.github+json"
            headers["X-GitHub-Api-Version"] = "2026-03-10"
        req = urllib.request.Request(url, headers=headers, method="GET")
        try:
            with self._opener.open(req, timeout=8) as response:
                if response.geturl() != url:  # defensive even for injected openers
                    raise ConnectorError(403, "connector_redirect_denied")
                if response.getcode() != 200:
                    raise ConnectorError(502, "connector_upstream_error")
                ctype = response.headers.get("Content-Type", "").split(";", 1)[0].strip().lower()
                if ctype not in ("application/json", "application/vnd.github+json"):
                    raise ConnectorError(502, "connector_invalid_response")
                lengths = response.headers.get_all("Content-Length", [])
                if len(lengths) > 1 or (lengths and response.headers.get("Transfer-Encoding") is not None):
                    raise ConnectorError(502, "connector_invalid_response")
                declared = None
                if lengths:
                    clength = lengths[0]
                    if not clength.isdigit():
                        raise ConnectorError(502, "connector_invalid_response")
                    declared = int(clength)
                    if declared > MAX_RESPONSE:
                        raise ConnectorError(413, "connector_response_limit")
                # No transparent decompression; prohibit compressed responses.
                if response.headers.get("Content-Encoding", "").lower() not in ("", "identity"):
                    raise ConnectorError(502, "connector_invalid_response")
                raw = response.read(MAX_RESPONSE + 1)
                if len(raw) > MAX_RESPONSE:
                    raise ConnectorError(413, "connector_response_limit")
                if declared is not None and len(raw) != declared:
                    raise ConnectorError(502, "connector_invalid_response")
                return json.loads(raw.decode("utf-8"), object_pairs_hook=_pairs, parse_constant=_bad_constant)
        except ConnectorError:
            raise
        except urllib.error.HTTPError as exc:
            code = exc.code
            # No upstream response body, Location, or message is read or exposed.
            exc.close()
            if 300 <= code < 400:
                raise ConnectorError(403, "connector_redirect_denied") from None
            if code == 401:
                raise ConnectorError(401, "connector_reauth_required") from None
            if code == 403:
                raise ConnectorError(403, "connector_scope_denied_or_rate_limit") from None
            if code == 429:
                raise ConnectorError(429, "connector_rate_limit") from None
            if code == 404:
                raise ConnectorError(404, "connector_not_found") from None
            raise ConnectorError(502, "connector_upstream_error") from None
        except (urllib.error.URLError, OSError, TimeoutError):
            raise ConnectorError(503, "connector_unreachable") from None
        except (http.client.HTTPException, UnicodeError, ValueError, RecursionError, TypeError):
            raise ConnectorError(502, "connector_invalid_response") from None

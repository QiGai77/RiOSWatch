"""Owner-only trusted phone management over the private, verified TLS listener."""
import argparse
import ipaddress
import json
import os
import re
import ssl
import urllib.request
import urllib.error
from urllib.parse import urlsplit


class NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        return None


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--endpoint", required=True, help="Private HTTPS Gateway URL")
    parser.add_argument("--ca", required=True, help="Trusted certificate CA PEM")
    parser.add_argument("action", choices=("list", "confirm", "revoke"))
    parser.add_argument("device_id", nargs="?")
    args = parser.parse_args()
    url = urlsplit(args.endpoint)
    try:
        ip = ipaddress.IPv4Address(url.hostname)
        private = ip.is_private or ip in ipaddress.IPv4Network("100.64.0.0/10")
        if not (url.scheme == "https" and private and url.port and url.path in ("", "/")
                and not any((url.username, url.password, url.query, url.fragment))):
            raise ValueError
    except (ValueError, TypeError):
        parser.error("Use a private IPv4 HTTPS endpoint with an explicit port")
    if args.action != "list" and not re.fullmatch(r"[a-f0-9]{64}", args.device_id or ""):
        parser.error("Compare the full device id on your phone before confirming or revoking")
    token = os.environ.get("RIO_GATEWAY_TOKEN", "")
    if not token:
        parser.error("Set RIO_GATEWAY_TOKEN locally; do not pass it on the command line")
    opener = urllib.request.build_opener(urllib.request.ProxyHandler({}), NoRedirect(),
                                         urllib.request.HTTPSHandler(context=ssl.create_default_context(cafile=args.ca)))
    base = args.endpoint.rstrip("/")
    def call(path, payload=None, epoch=None):
        headers = {"Authorization": "Bearer " + token}
        if epoch is not None:
            headers["X-RIO-Session"] = str(epoch)
        data = None
        if payload is not None:
            data = json.dumps(payload).encode()
            headers["Content-Type"] = "application/json"
        with opener.open(urllib.request.Request(base + path, data=data, headers=headers), timeout=5) as response:
            raw = response.read(65537)
            if len(raw) > 65536:
                raise ValueError("Response too large")
            return json.loads(raw)
    try:
        epoch = call("/v1/snapshot")["session_epoch"]
        path = "/v1/phone/watch/devices"
        if args.action == "list":
            result = call(path, epoch=epoch)
        else:
            payload = {"device_id": args.device_id}
            if args.action == "confirm":
                payload["confirm"] = True
            result = call(path + "/" + args.action, payload, epoch)
        print(json.dumps(result, ensure_ascii=False, indent=2))
    except (urllib.error.URLError, ValueError, KeyError, OSError):
        parser.exit(1, "Gateway request failed; no action confirmed. Check TLS, owner token and binding status.\n")


if __name__ == "__main__":
    main()

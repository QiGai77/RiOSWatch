"""Explicit owner-local authorization. Never prints or persists access tokens."""
import argparse
import getpass
import os
import subprocess
import sys

from .registry import SCOPES, _TOKEN_ENV
from .transport import valid_token


def _google_token(client_file, service):
    # Optional dependency; imported only for an explicitly selected Google login.
    from google_auth_oauthlib.flow import InstalledAppFlow
    flow = InstalledAppFlow.from_client_secrets_file(
        client_file, scopes=[SCOPES[service]], autogenerate_code_verifier=True)
    credentials = flow.run_local_server(
        host="127.0.0.1", port=0, open_browser=False,
        authorization_prompt_message="Open this Google authorization URL in your browser:\n{url}",
        success_message="Authorization complete. Return to the RiOS terminal.",
        timeout_seconds=180, include_granted_scopes="false",
    )
    if not valid_token(credentials.token):
        raise ValueError("invalid authorization")
    return credentials.token


def main(argv=None, *, google_token=None, prompt=None, launch=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--github", action="store_true", help="Prompt privately for a GitHub fine-grained token")
    parser.add_argument("--google-client", help="Owner-created OAuth Desktop client JSON (kept outside repo)")
    parser.add_argument("--google", choices=("gmail", "calendar", "drive"), action="append", default=[])
    parser.add_argument("gateway_args", nargs=argparse.REMAINDER, help="Gateway options after --")
    args = parser.parse_args(argv)
    if args.google and not args.google_client:
        parser.error("--google requires --google-client")
    if not args.github and not args.google:
        parser.error("choose at least one connector")
    if len(set(args.google)) != len(args.google):
        parser.error("do not repeat a service")
    gateway_args = args.gateway_args
    if not gateway_args or gateway_args[0] != "--":
        parser.error("gateway options must follow --")
    env = dict(os.environ)
    # Explicitly selected authorizations override their own credential only.
    # Other providers' credentials must be selected again in this wrapper.
    for var in _TOKEN_ENV.values():
        env.pop(var, None)
    try:
        if args.github:
            token = (prompt or getpass.getpass)("GitHub fine-grained token (hidden): ")
            if not valid_token(token):
                raise ValueError("invalid authorization")
            env[_TOKEN_ENV["github"]] = token
        for service in args.google:
            token = (google_token or _google_token)(args.google_client, service)
            if not valid_token(token):
                raise ValueError("invalid authorization")
            env[_TOKEN_ENV[service]] = token
    except ImportError:
        print("Install the optional google-auth-oauthlib package before Google login.", file=sys.stderr)
        return 2
    except (Exception, KeyboardInterrupt):
        # OAuth implementations may include private endpoint responses in their
        # exceptions. Never print those responses or the granted credentials.
        print("Connector authorization failed or was cancelled; no gateway started.", file=sys.stderr)
        return 2
    # Child environment only; no command-line secrets or files. Pi subprocess
    # receives a separate allowlisted environment from the gateway adapter.
    return (launch or subprocess.call)(
        [sys.executable, "-m", "gateway.agent_v2", "--connectors", *gateway_args[1:]], env=env)


if __name__ == "__main__":
    raise SystemExit(main())

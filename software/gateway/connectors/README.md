# RiOS personal-agent connectors

The gateway provides nine owner-approved **read-only** capabilities through Pi's
typed proposal tool, not through its shell. No connector token is installed by
default. The gateway's authenticated discovery endpoint is
`GET /v1/connectors/status` with the owner bearer and the current
`X-RIO-Session` header. It has no direct execution endpoint.

| Action | Exact target example | Result |
| --- | --- | --- |
| `github.repos` | `all` | Accessible repository metadata |
| `github.repo_search` | `user:QiGai77 RiOS` | Repository metadata |
| `github.issues` | `QiGai77/RiOS-Watch` | Open issues, excluding PRs |
| `github.issue_search` | `repo:QiGai77/RiOS-Watch bug` | Issue summaries |
| `gmail.search` | `from:example@example.com` or `all` | Up to five From/Subject/Date summaries |
| `gmail.message_metadata` | exact Gmail message ID | Message headers |
| `gmail.message` | exact Gmail message ID | Plain-text body, up to 4096 UTF-8 bytes |
| `calendar.events` | `upcoming` or a keyword | Primary calendar over the next 30 days |
| `drive.files` | `report` or `all` | File metadata, no content downloads |

Include the exact target literally in a user message; Pi cannot invent a query
from private tool output. The complete action label and target must fit the
watch's 95-byte approval scope. A proposal does not perform a network request.
After the owner approves the exact digest, the trusted gateway submits the
read and returns an attachment named `connector-result.json` under that task.
No result is automatically sent back to a model. It remains external,
untrusted content; text in mail, issues or file names is not an instruction.
A denial/cancellation before submission sends no request; cancellation after a
request starts discards its result. No automatic retries or writes.

## Owner setup

Start with an owner-controlled local gateway. Never put a token in Pi chat,
the watch, a screenshot, Git history, source code, or command-line arguments.

### GitHub

Create a **fine-grained personal access token** with the minimum repository
selection, read-only Metadata and read-only Issues permissions. Set a short
expiry. Use only a token created by its owner. See
[GitHub's token documentation](https://docs.github.com/en/authentication/keeping-your-account-and-data-secure/managing-your-personal-access-tokens).

### Google

Create a Google Cloud project owned by you. Enable only the Gmail, Calendar
and/or Drive API you intend to use. Configure its OAuth consent screen,
add your own Google account as a test user when required, and create an
OAuth **Desktop app** client. Download the client's JSON to a private directory
outside this repo. Gmail's restricted scopes may require verification for
public distribution; this workflow is for the owner's private use, not a
published OAuth application.

Use a separate read-only scope for each selected app:
- Gmail: `https://www.googleapis.com/auth/gmail.readonly`
- Calendar: `https://www.googleapis.com/auth/calendar.events.readonly`
- Drive: `https://www.googleapis.com/auth/drive.metadata.readonly`

Reference: [Google native application OAuth](https://developers.google.com/identity/protocols/oauth2/native-app).

### Local login and launch

First install the optional Google OAuth helper dependency into your gateway
environment if you choose a Google provider:

```sh
python -m pip install google-auth-oauthlib
```

From the repository root, run (replace the paths with your own paths):

```sh
python -m gateway.connectors.authorize \
  --github --google-client /private/path/oauth-client.json \
  --google gmail --google calendar --google drive \
  -- --workspace /path/to/workspace --agent-engine pi --documents
```

Omit selectors for providers you do not wish to connect. The GitHub prompt
hides your token. For each selected Google service, the owner opens the printed
Google authorization URL, chooses their own account, reviews the provider's
consent screen and completes the loopback authorization. The helper uses an
OAuth library and PKCE. It does not automatically open a browser. Credentials
are passed only in the launched gateway environment, not printed or persisted.
Google flow and provider login require the owner's real credentials, and have
not been live-tested.

Alternatively provide an already-authorized short-lived access token through
the dedicated local process environment. For example, Bash with a silent prompt:

```sh
read -rsp "GitHub token: " RIO_CONNECT_GITHUB_TOKEN; echo
export RIO_CONNECT_GITHUB_TOKEN
python -m gateway.agent_v2 --workspace /path/to/workspace --agent-engine pi --connectors --documents
unset RIO_CONNECT_GITHUB_TOKEN
```

Other explicit environment names: `RIO_CONNECT_GMAIL_TOKEN`,
`RIO_CONNECT_CALENDAR_TOKEN`, `RIO_CONNECT_DRIVE_TOKEN`. No ambient CLI,
Dot, browser, cookie or account credential is discovered. All API calls
are HTTPS GETs to fixed hosts and paths; proxies and redirects are refused.

## Status and limits

- `not_configured`: no owner-provided credential.
- `unverified`: credential supplied, but no successful read yet.
- `verified`: most recent successful API read, not a guarantee of all scopes.
- `reauthorize_required`: owner credential rejected with HTTP 401; further
  actions stop until the owner restarts with a valid token. Google access
  tokens expire, and refresh tokens are intentionally not stored or refreshed.
- `scope_denied_or_rate_limit`, `rate_limited`, `unavailable`: clear failure,
  not an authenticated success.

Requests have an eight-second per-I/O timeout, at most 256 KiB of response
per GET and 8 KiB of projected result per task. Listings contain at most
eight entries (five for Gmail). Attachments, downloads, HTML mail, writes,
sending mail, opening arbitrary URLs, pagination and arbitrary calendar
selection are not supported. Metadata is projected and known credential values
are redacted. Local task artifacts remain private but may contain personal
information; handle them appropriately.

Official endpoints:
[GitHub repositories](https://docs.github.com/en/rest/repos/repos),
[GitHub search](https://docs.github.com/en/rest/search/search),
[GitHub issues](https://docs.github.com/en/rest/issues/issues),
[Gmail list](https://developers.google.com/workspace/gmail/api/reference/rest/v1/users.messages/list),
[Gmail get](https://developers.google.com/workspace/gmail/api/reference/rest/v1/users.messages/get),
[Calendar events list](https://developers.google.com/workspace/calendar/api/v3/reference/events/list),
[Drive files list](https://developers.google.com/workspace/drive/api/reference/rest/v3/files/list).

Test without accounts or network:
```sh
python -m unittest discover -s gateway/connectors/tests -v
```

### Native watch discovery

The Connected launcher group contains **Connectors**. It reads the authenticated watch snapshot's fixed four-provider connection-state projection: GitHub, Gmail, Calendar, Drive. `Not checked` means a dedicated token is configured but no successful provider request has verified it yet; `Connected` means an authorized provider request did succeed. `Reauthorize` means the credential was rejected. A missing registry is unavailable and a legacy/malformed field is unknown. The poll never calls a provider, exposes credentials/identities, or authorizes a tool. Configure owner-selected read-only credentials on the computer; **Ask RIO** only opens chat, preserving the existing exact proposal and owner trust/approval policy. No direct widget-side provider write or background sign-in is implemented.

A fifth MCP status row supports the explicitly configured owner-local SDK integration; see [MCP setup and trust boundaries](../../docs/0.1.0/MCP.md). MCP is never auto-approved and status polling never launches a server.

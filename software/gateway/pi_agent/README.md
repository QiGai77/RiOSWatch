# RiOS Pi agent runtime (0.1.0)

The RiOS 0.1.0 Personal Agent host bridge embeds the **actual** Pi Durable 1.12.0 SDK. The user-facing launcher defaults to Pi; legacy/native is an explicit compatibility option.
Run it on the trusted PC/gateway, never on the ESP32. The authenticated
Python gateway is its only RPC caller. The JSONL protocol is deliberately
**not** a public HTTP service.

## Install

Node >=22.19.0, tested with Node 24.24.0.

```sh
npm ci --ignore-scripts
npm test
```

No actual model credentials are used by the tests. The tests include a
process killed with SIGKILL while an approval is parked, then reopened
with the same SQLite storage and resubmitted request ID.

## Owner model setup

Default model is DeepSeek Flash. Provide the key through a trusted
local process environment. This runner requires explicit live enable;
there is no automatic billing fallback.

```sh
export RIO_PI_STORAGE=/absolute/owner-private/rios-pi
export RIO_PI_ENABLE_LIVE=1
export RIO_PI_PROVIDER=deepseek
export RIO_PI_MODEL=deepseek-flash
# Set DEEPSEEK_API_KEY securely on the owner's host (not in the repository).
node src/rpc.mjs
```

For a supported ChatGPT subscription, stop the runner, choose a separate
**owner-private directory outside the repository** (Unix mode 0700 / owner
ACL on Windows), and run the upstream Pi provider's interactive sign-in:

```sh
export RIO_PI_CREDENTIAL_STORE=/absolute/owner-private/rios-auth
node src/auth-cli.mjs login
node src/auth-cli.mjs status
export RIO_PI_PROVIDER=openai-codex
export RIO_PI_MODEL=gpt-6-sol
node src/rpc.mjs
```

The user performs account sign-in, following the provider's own OAuth
flow. It is not a token scraper. The SQLite credential store is local
and never sent to the watch or other app. `logout` deletes the local
credential; revoke provider access through the account if needed.
Subscription credentials and speech/API credits are separate. This
project does **not** make live subscription calls in automated tests.

## Internal RPC

Each input is a JSON line with a unique ASCII `id`, `op` and trusted
owner-scoped `scope`. Replies echo `id`, contain `ok`, and return
`result` or a bounded error code. Allowed operations:

- submit: request_id, message; returns durable submission ID.
- status/wait: submission_id; terminal answer or queued/placed/unanswered.
- pending: exact task ID, proposal digest, action, target and expiry.
- decision: task_id, digest, allow; only the authenticated gateway can
  submit this decision. Pi's signal is durable, and replay is harmless.
- result: task_id, digest, outcome; a strict content-free terminal state plus artifact verification flag from the trusted gateway.
- cancel: abort the selected scope; no sibling scope is cancelled.
- release: close the handle; persisted work can resume later.

The runner registers no arbitrary shell/file tools. `rio_request_review`
is an audited proposal-only tool with gateway-verified terminal outcome feedback. It cannot execute device operations or
network requests. The Gateway remains the authority for dispatch;
its exact task approvals are still required. Direct credential and
network access are not model tools.

The current provider wrapper enforces a hard per-process model invocation
ceiling (`RIO_PI_MAX_MODEL_CALLS`, maximum 64), and avoids silent retries
into a different paid provider. The selected model is bound to the
session scope; changing the owner's provider requires a new scope.
Real OAuth login, live model quality and physical watch/phone remain
owner-device acceptance steps.

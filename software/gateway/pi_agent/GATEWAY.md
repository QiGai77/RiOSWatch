# RiOS 0.1.0 · Pi Gateway

RiOS embeds the actual pinned Pi Durable 1.12.0 SDK in an optional Node
sidecar on the owner computer. This is not a model prompt that imitates Pi.
The ESP32 and LVGL watch continue using the existing authenticated gateway.
No Node runtime, provider key, or OAuth credential is installed in the watch.

## Start

Node >=22.19 and the existing Python gateway dependencies are required.
Install the pinned dependencies in the owner's local checkout:

```sh
cd gateway/pi_agent
npm ci --ignore-scripts
npm test
cd ../..
```

Set the owner gateway token using the existing deployment procedure.
With an owner-supplied `DEEPSEEK_API_KEY` and valid configured DeepSeek model:

```sh
python rios.py --workspace /absolute/private/rios-workspace --agent-engine pi --pi-provider deepseek
```

The 0.1.0 user-facing `python rios.py` launcher defaults to Pi. Use
`--agent-engine native` for the legacy/offline gateway. The standalone
`python -m gateway.agent_v2` entry point keeps its compatibility default.
Pi fails closed when dependencies or credentials are missing;
it never silently falls back or imports credentials from other applications.
DeepSeek and the legacy planner share the preallocated total calls budget:
half of remaining calls are reserved for Pi and the other half retained by
the native provider. Pi additionally limits each submission to four generation turns. SDK recovery attempts count toward the hard process invocation ceiling; provider-level retries are disabled.

## Optional OpenAI Codex subscription integration

Use the provider's own interactive owner login. The user must own the account
and comply with its actual provider usage limits. The directory must be a
private, owner-controlled location outside the source repository.

```sh
cd gateway/pi_agent
RIO_PI_CREDENTIAL_STORE=/absolute/private/pi-credentials node src/auth-cli.mjs login
RIO_PI_CREDENTIAL_STORE=/absolute/private/pi-credentials node src/auth-cli.mjs status
cd ../..
python rios.py --workspace /absolute/private/rios-workspace --agent-engine pi --pi-provider openai-codex --pi-model <supported-model-id> --pi-credential-store /absolute/private/pi-credentials
```

Use the actual supported model ID for the logged-in account. No claim of
unlimited requests or free ASR/TTS is made. Speech recognition and synthesis
remain separate from the text-model subscription. Logout using
`node src/auth-cli.mjs logout` with the same private store environment setting.

## Execution and approval

Pi stores its local durable Chord state in the private workspace directory
`pi-durable`. A scope is derived from the gateway session epoch and conversation
ID. An owner-local sidecar reopening in the same gateway epoch can reopen its
durable scope. If the sidecar crashes, this release fails closed instead of
automatically restarting or replaying decisions. A gateway restart creates a
new epoch; prior approvals are invalid and old conversation scope is not reused.

One submission now supports **up to two distinct, sequential reviewed actions**.
For example, stage two local test files in the owner's inbox and ask
`hash report.txt then hash other.txt`. The watch shows the first exact
immutable proposal. Only its owner approval can start the actual task.
After the task reaches a terminal state, the gateway verifies the artifact
using the same scoped attachment API used by the watch. It sends Pi only
`{"state":"completed","artifact_verified":true}` (or a failure/cancel/
unconfirmed status). No result bytes, filenames, digests, token or raw
connector data cross this boundary.

When Pi requests a second distinct operation, the gateway validates its
target against **the original user message**, creates a fresh proposal and
publishes it via the existing snapshot/approval pathway. It never grants
its execution automatically. The same proposal, repeated action, invalid
scope, denied step, failed integrity check, timeout, or competing pending
review cannot cause an additional dispatch. The approval deadline is
absolute; a slow task may finish independently on its task card but cannot
trigger another action after the review-result deadline. Requests remain
idempotent. Cancellation fences further proposals; previously dispatched
tasks retain their own task-level cancellation/verification semantics.

A trusted owner client can inspect the run with:
`GET /v1/plan/runs/<original-request-id>` (Bearer authentication plus
`X-RIO-Session`). It returns local run status, proposal/task IDs, bounded
outcome metadata and final model text, not the original user prompt.
The native watch already receives the next proposal and real task cards
through its unchanged snapshot transport. The new aggregate run-status
endpoint is available to clients; the native UI does not yet render a
separate orchestration transcript.

Pi's actual durable signal persists the verified outcome, and an SDK
process killed while the next gate is parked can reopen the same storage
and request identity without reapproving or replaying the first gate.
The production gateway still fails closed if the sidecar crashes, rather
than respawning it and potentially resetting the process model budget.
A full gateway restart rotates the epoch and invalidates earlier approvals;
cross-epoch task resumption is intentionally not implemented.

Optional `--connectors` enables separately configured read-only GitHub,
Gmail, Calendar and Drive operations. Dedicated credentials are never
forwarded to Pi. Connector targets must be explicit and separately
reviewed. Actual content stays in the owner's verified file delivery;
a future model-content sharing path must have independent data-flow
consent, never simply reuse the task-operation approval.

## Reproducible tests (no live provider credentials)

```sh
python -m unittest -v gateway.test_pi_bridge
python tests/pi_native_integration.py /path/to/built/rios_watch
```

The tests use the actual Pi Durable SDK with deterministic fixture provider,
the real owner-authenticated native HTTP gateway and actual local file hashing.
The native test exercises the LVGL host executable with the same wire as the
watch. Connector dispatch uses a fake transport, not a real third-party account.
The live DeepSeek/Codex model calls, actual owner OAuth login, physical watch,
and real external connector accounts require owner acceptance testing.

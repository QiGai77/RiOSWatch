# RiOS Agent v2 · owner-local real workflow

Builds on the existing RiOS authenticated gateway without opening a second listener.
It exposes persistent, deliberately saved notes; real configurable Brave Search;
one approved multi-step plan with bounded dependencies; actual source/text/OOXML Word
file generation; parallel jobs, exact proposals, progress, targeted pause/resume/cancel,
and explicit retry from a failed step. An owner-local CLI is the real entry point.
No model or search key is required for deterministic literal/read/emit workflows.

## Start

From repository root (Python 3.10+), choose an **isolated workspace you own**.
Set `RIO_GATEWAY_TOKEN` to a strong private token in your local environment.
Optional `DEEPSEEK_API_KEY` and `DEEPSEEK_MODEL` activate actual model requests;
optional `BRAVE_SEARCH_API_KEY` activates real public search queries. No keys in source,
URLs or command arguments. Start without keys to test free deterministic workflows:

```sh
python -m gateway.agent_v2 --workspace /path/to/your/rios-workspace
```

The existing gateway listener is loopback-only by default. Explicit private LAN TLS
can reuse `--tls-bind`, `--tls-cert`, `--tls-key`; clients verify certificates
with the supplied `--ca` (or the OS trust store). Never expose a gateway publicly.
The Agent v2 CLI rejects public endpoints. To use the separately installed modules,
add `--documents` (authorized task files only), `--document-root /owner/approved/root`
(explicit resource tree), and/or `--connect-url https://192.168.1.20:8767/ --connect-ca /path/ca.pem`.
Connect pairing code is entered privately at the terminal and used once, and explicit local
operator approval remains mandatory for actual device actions. No credentials are sent to DeepSeek.

## Reproduce a real free task

Run the following CLI in a second terminal using the same token environment.
Example `example-workflow.json` included in this folder:

```sh
python -m gateway.agent_v2.client capabilities
python -m gateway.agent_v2.client propose gateway/agent_v2/example-workflow.json
# Print and inspect the entire exact proposal (all step inputs, names, and data flows).
python -m gateway.agent_v2.client review PROPOSAL_ID
# Substitute proposal_id and digest printed above; this explicitly approves this one plan.
python -m gateway.agent_v2.client approve PROPOSAL_ID DIGEST
# Use returned job_id (and attachment.id from final status)
python -m gateway.agent_v2.client status JOB_ID
python -m gateway.agent_v2.client snapshot
python -m gateway.agent_v2.client download JOB_ID ATTACHMENT_ID output.docx
```

The actual Word file contains the supplied Unicode content. Its SHA-256 is verified
client-side before writing to a new local file. Existing `/v1/snapshot` shows the
real task state and attachment metadata, and `/v1/tasks/{id}/attachments/{id}` serves
the genuine bytes. The old LVGL task center can display this task/metadata via the
existing gateway. For short explicitly named draft requests, the native v1 approval
screen now also supports actual model-generated artifacts (see below). Full v2 multi-step
plan review is CLI-only and is not squeezed into the tiny screen.

`pause JOB_ID`, `resume JOB_ID`, `cancel JOB_ID` use the existing targeted v1
action route. Stop prevents subsequent work and discards a late result, but cannot
undo a provider request already sent. `retry JOB_ID` creates a fresh proposal showing
the failed-step boundary; approve it explicitly to rerun from that step, reusing the
earlier successful results. At most two retries in a chain; no automatic paid retry.

## Native wrist voice entry (existing /v1/plan)

After starting the combined gateway and enabling the owner's DeepSeek key, the watch
voice transport can submit explicit requests such as `生成一份 report.docx 报告` or
`生成 report.docx：电气竞赛学习计划` (English: `draft report.docx: Study plan`).
The adapter recognizes only explicit short filename/prompt grammar. It creates a
regular v1 proposal with action `DeepSeek draft file` and exact scope
`File: report.docx | Prompt: 电气竞赛学习计划`, digest bound to the immutable
plan and both displayed fields. Scope cannot exceed 95 UTF-8 bytes or contain
invisible formatting/control characters; the existing native UI additionally suppresses
Approve if glyphs or height do not fit. Oversized or invalid proposals fail closed; use
the CLI full review for longer workflows. Nothing is sent to the model until v1
exact approval, and no hidden conversation history, memory, files, or search results
are included. The only executed steps are DeepSeek compose with that prompt and one
local artifact output, using normal task snapshot/attachment routes. Connect's explicit
voice commands still delegate to its existing planner (separate local operator approval).

### Memory and actual AI

```sh
python -m gateway.agent_v2.client memory-put language "Use simplified Chinese."
python -m gateway.agent_v2.client memory-list
# This command intentionally sends the prompt and *only the listed notes* to DeepSeek.
python -m gateway.agent_v2.client plan-model "Write a short project report" --memory language
# Review complete proposed workflow and recipient/query/prompt data flows, then approve.
python -m gateway.agent_v2.client memory-delete language
```

Memory writes and deletes require the exact current revision (a null revision creates a new note only), or the API must explicitly request unconditional mutation with `unconditional: true` and `confirm: true`. The CLI reads the current revision, presents the selection for confirmation and guards the mutation; stale requests return a conflict. No HTTP caller can silently fall back to an unconditional edit.

Memory is an owner-workspace SQLite file (`agent-v2/memory.sqlite3`), not automatically
learned, never silently sent to a model. Notes persist across restart, but jobs,
proposals and their result cache are per running process. Explicit memory keys selected
by the CLI for planning are sent once to configured DeepSeek. The compose step sends
only its approved prompt and exact referenced prior step results (including search
snippets if selected). Untrusted snippets are data, never executable instructions. Model
outputs are **content only**; no automatic command execution or hidden tool calls.

## Supported workflow steps

| op | Meaning |
|---|---|
| text | Literal UTF-8 file source |
| read | Explicitly staged inbox UTF-8 file plus original SHA-256; reject changes |
| search | Official Brave Search REST endpoint, exact public query and max 1–5 results; no arbitrary URL fetch |
| compose | Actual DeepSeek request with prompt and up to three explicitly approved previous result references |
| emit | Final single artifact, real text/source files or valid DOCX package |

A multi-step plan may include search, analysis, a review prompt and corrected composition,
but the whole plan and dependency list must be approved before execution; no unsupervised
dynamic expansion. Up to six steps, six simultaneous original gateway tasks, one attachment
per task to preserve the existing wearable wire bounds. Input text, output size, proposals,
memory and provider calls are bounded. Professional CAD/PCB native file generation,
actual code execution and PDF conversion are not silently imitated: create code artifacts,
then explicitly approve a separate Connect operation for a genuine configured local tool.
The CLI includes `connect-request OPERATION.json`, `connect-review PROPOSAL_ID`, and
`connect-approve PROPOSAL_ID DIGEST` when Connect v2 is installed. Physical input and shell
actions are intentionally separate from model planning, require existing scoped proposals
and a second local operator approval. No implicit shell, device actions or arbitrary internet fetch.

Brave endpoint reference: [official Web Search API](https://api-dashboard.search.brave.com/api-reference/web/search/get).
The actual HTTPS transport uses no redirect, no proxy environment, bounded response
and fixed endpoint. API key/billing and Internet access must be configured by the owner.

## Module integration

```python
from gateway.rio_gateway import serve
from gateway.agent_v2 import install
server = serve(owner_workspace, token, provider=provider)
# Other independently installed route wrappers may be installed before this.
install(server) # wraps server.RequestHandlerClass, delegates any non-v2 path
server.serve_forever()
```

All v2 routes require existing Bearer token and exact current `X-RIO-Session`;
Origin-bearing cross-site requests are refused. GET `/v2/agent/capabilities`,
`/memory`, `/proposals/{proposal_id}`, `/jobs/{id}`. POST `/propose`,
`/approve`, `/retry`, `/memory`, `/memory/delete`. The CLI is the executable
reference. Exact approval digest covers epoch, expiry, actual plan, data flow descriptions
and retry boundary; malformed/expired/replayed/changed proposal decisions are rejected.
Proposals expire in three minutes; a request-id replay returns the prior response without
rerunning the step.

## Tests and boundary

```sh
PYTHONDONTWRITEBYTECODE=1 python -m unittest -v gateway.agent_v2.test_agent_v2
```

Tests run genuine localhost HTTP server + the CLI client, old task snapshot/actions/
attachment routes, actual staged files, SQLite and DOCX. Search and model transports are
explicit fixtures; no live paid API calls, private files, Windows/Android physical
devices, or ESP32 hardware exercised. Neither full native multi-step v2 approval UI nor unbounded
autonomous multi-agent execution is claimed. Existing production gateway/v1 behavior
remains unchanged unless the new launcher or install function is used.

### Long-session lifecycle

The 64 proposal / 64 gateway task limits are resident working-set sizes,
not lifetime completion quotas. Terminal proposals and exited task/workflow
records are archived locally in the private gateway run directory, and older
verified task attachments retain their scoped IDs. Pending approvals and
active workers are never evicted. The 512 recent request-response cache is
backed by scoped request fingerprints: expired replay bodies fail closed
with `replay_expired` and cannot trigger a second model call, proposal, or job.
A retry still requires a new exact approval; an already approved retry cannot
be proposed again merely because the earlier records became archived.

### Approval lifetime and reconnect safety

A v2 proposal expires after 180 seconds of monotonic elapsed time, independent of wall-clock adjustments. The signed wall-clock expiry remains display/audit metadata. Replaying a proposal/retry request returns its current authoritative state and original job identity, without a new provider call or approval. Pending permissions do not survive gateway epochs.

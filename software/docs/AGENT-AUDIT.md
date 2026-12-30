# Agent architecture review log

Scope: RiOSWatch software on Waveshare ESP32-S3-Touch-LCD-1.46. Findings below
come from local code review and deterministic test fixtures, not physical-board
or live-model measurements. Never merge a failed or unreviewed change.

## 2026-12-29 · Round 1 · Approval integrity

Baseline: `26ed7cc` (merged hardware-platform migration).

| Priority | Reproduced problem | Change | Verification |
| --- | --- | --- | --- |
| P0 | V1 HTTP accepted ambiguous approval JSON and incomplete/ambiguous body framing. An isolated, authenticated local fixture unexpectedly submitted a harmless test-file task. | Shared strict UTF-8 JSON and exact length decoder for V1/V2; reject duplicated keys, nonfinite values, unpaired surrogates, repeated framing headers, any transfer encoding and short bodies before business logic. Preserve existing V1 chat/TTS error codes for malformed text. | Genuine loopback HTTP tests assert rejected malformed requests, pending proposal unchanged, zero submitted tasks, and later valid rejection/submit accepted. |
| P1 | V2 approval deadline derived from wall-clock time; a simulated backwards adjustment allowed an expired approval. | Use monotonic elapsed time for the 180-second authorization window, retain the wall timestamp in displayed/audited digest fields. Missing internal deadlines fail closed. | Loopback V2 regression advances an injected monotonic clock and moves wall time backwards/forwards independently; expiry remains authoritative. No real system-clock change. |
| P1 | Replaying an identical V2 proposal or retry request could return a stale pending card after a terminal decision. | Replay the same proposal identity/digest but project current authoritative state and original job ID. | HTTP tests assert rejected, expired and approved states, same ID, no duplicate job, and retry uses the completed prefix without re-running the search. |

### Local regression

- Targeted gateway, planner, V2 engine, provider recovery, lifecycle and async-limit suite: 52/52 passed on the final changes (including the new HTTP regressions).
- Round 1 commit dbfa96f: full GitHub host regression and target-changes succeeded (run 52336891151); ESP32 compile correctly skipped for Python-only changes.

### Verification limits

- The regression fixtures operate on disposable workspaces, local TCP and
  deterministic model/search adapters; no real API billing, user files or
  physical hardware was involved.
- Actual display/touch, BOOT, Wi-Fi/TLS over the board, microphone/speaker,
  IMU, RTC/microSD, battery/charging and power/sleep behavior: **pending
  physical board bring-up**.
- Real provider accounts, long-running physical watch reconnect and
  owner-authorized computer/phone control: **pending end-to-end field
  qualification**. Do not treat host tests or target compilation as proof.
- Next review areas: interrupted task recovery across gateway restarts,
  asynchronous cancellation/late provider results, persistent memory and
  connector scope, then UI/service-state and resource usage. Only call
  something a defect after reproducing or demonstrating its code path.


## 2026-12-29 · Round 2 · Cancellation and reconnect state

Baseline: PR #4 `dbfa96f`.

| Priority | Reproduced issue | Change | Verification |
| --- | --- | --- | --- |
| P0 | An async proposal cancelled after planning completed was still returned as pending by the polling/replay endpoint. | Return authoritative cancellation and never retain stale proposal results; refresh current approval state on all polls/replays. Existing completion notices become read on cancellation. | Authenticated loopback HTTP: cancel a pending proposal, then poll and resend the same request; both return cancelled with null result, and no task is dispatched. |
| P0 | A fast-path local mutation could execute after a successful concurrent cancellation. The fixture created a reminder even after cancel acknowledged. | Serialize local reminder/task-stop commit and request ledger under the established gateway-condition/Planner lock order. Cancel before commit prevents mutation; after commitment reports completed. Fence late read-only results and record errors without replaying uncertain work. | Controlled concurrent threads plus real local reminder database; early cancellation creates nothing, late cancellation waits for commit, identical retry adds no second reminder. |
| P1 | A sidecar cancellation/release transport failure could hide the local fence or retain stale provider bookkeeping. Long request identifiers could also collide in completion notices. | Preserve authoritative local cancellation while indicating remote cancellation unconfirmed; quarantine unclear Pi scope; release provider bookkeeping; use collision-resistant notice IDs for long requests. | Provider/sidecar disconnect fixtures, no late task or result; scope quarantine checked; distinct notices for matching-prefix request IDs. |

- Six added tests (five async/fast-path, one Pi sidecar failure) passed against local gateway/fixture transports. Final focused suite: 78 collected, 69 passed, 0 failed, 9 real Pi SDK cases skipped because pinned Node dependencies were not installed locally. The repository CI installs the pinned SDK; full host regression and target-changes succeeded on 30c2308 (run 52339495270), target compile skipped as expected.
- No physical board, real API, or externally controlled device was used.
- Session-scoped deduplication intentionally does not imply re-execution/continuation across gateway process restarts. Next round should first establish which durable local tasks can be safely recovered without replaying any uncertain external effects.

## 2026-12-29 · Round 3 · Restart fencing and retry receipts

Baseline: PR #4 `30c2308`.

| Priority | Reproduced issue | Change | Verification |
| --- | --- | --- | --- |
| P0 | POST /v1/tasks ignored the old epoch after a gateway restart. Replaying a prior request actually created a second local task (HTTP 201) with the reused numeric ID. | Require exactly one current session header before submission. Update the local web and native host integration callers; no automatic task replay or restoration of prior approvals. | Real localhost gateway stop/start, completed test file in the first run, resend with old/missing/duplicate headers and assert 409 with zero new tasks. Explicit fresh current-epoch request succeeds. |
| P1 | Chat first returned HTTP 503 but the identical retry returned 502. Voice first returned 429 provider_call_limit but retry returned 502 provider_error. | Cache a detached status/code receipt, replay before provider readiness checks, preserve the original error and reject changed intent even while offline. | Real HTTP requests against injected failing model/voice adapters: initial and repeated statuses match, changed payload returns 409, provider call count remains exactly one. |
| P1 | Synchronous planner retry hid a previously rejected proposal when the model disconnected, returning provider_offline instead. | Project the existing receipt before checking readiness; only new requests require an online provider, and a pre-dispatch offline reservation is removed. | Fixture: rejection, simulated disconnect, same request returns rejected, changed request conflicts, new request fails offline, reconnect and explicit new request succeeds; no rejected work executes. |

- Four additional tests reproduced failures before changes; all passed after changes. Focused regression: 92 tests collected, 82 passed, 10 skipped for unavailable pinned Pi dependency, 0 failed. Full local Python regression: 222 collected, 192 passed, 30 skipped (optional dependencies/fixture prerequisites), 0 failed; full CI with the pinned SDK succeeded on 46bd7c1 (run 52357354269); target compile skipped as expected.
- Real localhost web viewer integration passed: two completed artifacts and SHA-256 verified, isolated companion fixture result, read-only routes and credential revocation checks.
- Session fencing is not durable job recovery. Old task files remain in private run directories; no prior in-flight job/approval is silently resumed. Investigation of safe interrupted-work receipts and bounded history remains separate from re-execution.
- Hardware and real external models/devices remain pending; only local software fixtures were used.

## 2026-12-29 · Round 4 · Terminal receipts and scheduler recovery

Baseline: PR #4 `46bd7c1`.

| Priority | Reproduced issue | Change | Verification |
| --- | --- | --- | --- |
| P1 | At the resident task limit, a temporary notification database failure allowed an exited task to be archived before its durable completion receipt and automation hook were recorded. When storage recovered, the archived task was never considered again. | Retry receipt persistence before eviction. Archive only terminal tasks whose notification and hook receipts have both settled; use explicit 429 task_alert_backlog if no such candidate exists, without dispatching the new request or raising the resident limit. | Real authenticated loopback HTTP and local SQLite/worker fixtures, bounded resident limit: simulated SQLite failure originally lost the first completion; after fix the new request is rejected until recovery, then the same request succeeds, first artifact remains archived and all three notices arrive exactly once. Independent hook-outbox backlog fixture verifies an already recorded notice is not duplicated and the actual hook completes once after recovery. |
| P1 | Reconciliation of a submitted automation whose task record is absent dereferenced None, raising TypeError and potentially terminating the scheduler thread. | Classify an absent record as unconfirmed, settle the existing occurrence with its durable notice, never redispatch it; preserve other scheduling work. | Deterministic SQLite occurrence fixture with missing task record reproduced TypeError before fix; two ticks now settle the old occurrence as unconfirmed and complete a separate reminder, with zero dispatch attempts and one notice per event. |

- Three added regressions pass. Local full Python suite: 225 collected, 195 passed, 30 optional-dependency/fixture skips, 0 failed. Full pinned-SDK host and target-changes CI succeeded on 17f8875 (run 52432125122); target compile skipped for Python-only changes.
- This is runtime receipt retention and conservative reconciliation, not cross-process recovery of arbitrary in-flight tasks. A crash before persistence can still leave an unconfirmed outcome; never replay uncertain local or external effects.
- Local software fixtures only; physical board, real account/provider and hardware timing remain pending.


## 2026-12-29 · Round 5 · Personal context and historical receipts

Baseline: PR #4 `17f8875`.

| Priority | Reproduced issue | Change | Verification |
| --- | --- | --- | --- |
| P1 | An unexpected model exception during a personal-context request dropped the HTTP connection and left the request reserved as in progress. | Settle a bounded error receipt, validate the text-only result, return the same error on identical retry, and never dispatch it again. Preserve the terminal status even when its cached response is evicted. | Authenticated loopback HTTP with synthetic RuntimeError: originally disconnected; now 502 on the first request and replay, exactly one provider call. Invalid text and eviction regression verifies no repeated provider call. |
| P1 | Cancelling a memory question could fail to return any response when the provider disconnected, and could target a replacement provider instead of the one holding the active scope. A late failure could obscure a committed cancellation. | Bind the exact provider used for consent verification and scope to the active request, commit the local cancellation before contacting it, return provider_cancel unconfirmed if transport fails, and fence late answers and errors. | Controlled real HTTP concurrency: replace synthetic provider during a blocked request, cancellation throws on the original provider, local HTTP returns cancelled with unconfirmed remote termination, late failure and replay return 409 plan_cancelled, no task dispatch. |
| P1 | A preserved completion notice delivered after gateway restart claimed its result was ready in Tasks, although numeric task IDs may have been reused and the old task is no longer addressable. | Record run provenance in a bounded side table; render previous or unknown-session receipts as unavailable, preserve receipt identity/read state, avoid changing the original receipt table shape for rollback, and delete provenance with its parent. Automation messages are unaffected. | Real gateway restart with quiet hours, numeric ID reuse and read acknowledgement. Legacy SQLite fixture verifies unknown provenance, automation body preservation, rollback-compatible insert and deletion cleanup. |

- Round 5 added four tests and strengthened the existing restart regression. Initial three failure cases reproduced on the unchanged baseline; all passed on the correction. Final focused local suite: 44 collected, 43 passed, 1 optional SDK skip, 0 failed. Final full local Python suite: 229 collected, 199 passed, 30 optional-dependency/fixture skips, 0 failed; full pinned-SDK CI pending.
- No real provider accounts or board used. Local cancellation does not recall memory already shared with a model, nor prove upstream termination. Persistent task notices are not recovery of arbitrary in-flight tasks.

## PR #4 follow-up · R6–R36

Concise summary of R6–R36; per-round evidence is recorded in the PR history.

- R6–R8 close weak-link cancellation and approval races, keep snapshot sequence authoritative when approvals expire, and retire stale review receipts. R9–R18 add durable terminal receipts, scope and framing checks for documents and connectors, bounded worker shutdown, and explicit unknown outcomes after an external operation may have started. R19–R29 extend the same receipt, replay, and verified-artifact rules across MCP, Connect, watch automation, local task output, profile persistence, and history eviction. The recorded regressions use real localhost HTTP, SQLite contention, subprocess fixtures, and native host flows. They do not establish physical-board or live-provider behavior.
- R30–R35 harden ASR/TTS and legacy-chat framing, shutdown admission, provider response validation, and receipt settlement. R36 (`5a39bee`) applies the firmware's 4096-byte UTF-8, NUL, and nonblank contract to native voice replies while preserving other clients' behavior.
- Final reported PR #4 CI run `52619141182` passed host and target-change jobs. ESP32-S3 compilation was skipped for the Python-only R36 change. The final segmented Python/connector suite recorded 438 passed and one expected native fixture skip, with 30/30 repeated cases and 5/5 root checks. Live providers, physical microphone/audio, and board behavior remain unverified.

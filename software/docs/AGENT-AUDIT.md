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
- Broader repository CI is required before merge.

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

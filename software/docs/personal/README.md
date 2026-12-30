# RiOS Personal · Owner-controlled memory and reminders

An incremental feature on top of 0.1.0. No model credentials on the watch, no automatic harvesting, no public listener. Uses the existing authenticated private gateway and SQLite.

## What is implemented

- Five owner-selected note categories: preference / project / task / short / note.
- Existing Agent V2 explicit memory shares the same database, including revision-guarded writes. Add/edit/search/list/delete locally. Existing databases migrate without dropping records; all notes remain owner-local unless explicitly selected and approved. “short” is an explicit note category, not automatic expiring history.
- Bounded, lightweight lexical retrieval: at most 64 notes, 2048 UTF-8 bytes each, up to six suggestions, no embeddings or network. In 100 searches of 64 synthetic notes, P50 0.153 ms, max 2.819 ms on the cloud host; not a watch radio benchmark.
- Pi personal-context question: select exact notes, preview the provider/message/records, authorize the digest, then send a single text-only request in a distinct Pi scope. Tool proposals are rejected, never executed. Changed notes invalidate a preview. Same request ID replays its result; explicit cancellation fences a pending request. Ordinary watch conversation never silently receives memory.
- One-shot reminders stored across gateway restarts: explicit due time, quiet hours (including midnight crossing), stable notice IDs, durable delivered/read state, deduplication. Due notices appear during the existing authenticated watch notification poll. Unread personal reminders precede ordinary notifications; at most eight pending personal notices at a time. Acknowledging one frees capacity for another.
- Automatic Agent alerts for real gateway task completion or failure (enabled by default, switchable by the owner). A task's terminal state is recorded locally once using a run-scoped identity, even when no watch is connected. No model request, notification-content analysis or external message send occurs. Intentional cancellation is silent. Quiet hours defer new task alerts; manual reminders are prioritized when allocating the shared eight-unread capacity. Delivered/read state survives gateway restarts. Keep up to 128 task-event records, reclaim the oldest acknowledged entry when full; remaining unread records are not evicted. Storage contention or a temporarily full queue retries on later state changes and authenticated watch polls while the task remains in the current gateway. Persistence after a crash is guaranteed only for committed rows; old task artifacts are not automatically reopened by a historical notification.
- Owner-configurable phone message relevance: all (the compatible default), important (explicit package allowlist or selected-text keywords), or off; incoming-call notice override is separate. For unshared notifications, only authorized package metadata can match; keyword matching uses explicitly selected title/body only, Unicode NFKC and case-fold locally, not a model. Quiet hours hide new/current non-call phone notifications from the watch, without changing the phone's original inbox. Only rules persist; actual phone events remain RAM-only with the existing 120-second retention and revoke/session expiry. Filtered events expire rather than replaying old private content. Important mode reserves two of the eight native visible slots during task-result bursts. The toggle affects call **notifications**, not the separate authenticated call-status/control screen. If rule storage is unavailable, paired phone notices are hidden, while local notification service still works.
- The native notification view works with the existing watch firmware without adding another UI or network protocol.

![Actual native reminder notification](reminder-native.png)

The above is a real due reminder delivered to a native LVGL client through localhost HTTP and acknowledged using the existing UI action, with a persisted read receipt. No hardware or background phone pairing was tested. The watch must be online and polling to receive notifications; this is **not yet** a push wake, vibration scheduling, or AI semantic/email relevance classifier. A committed one-shot reminder is kept until delivery, even after offline/quiet-hours delay or a gateway restart. Delivery at least one minute late is explicitly marked in the notice body with a stable delay calculated from its stored due and delivery times; the notice is not presented as a new on-time event. Manual reminders cannot bypass the eight-unread quota.

## Use

Start the existing authorized Pi gateway. The new CLI reuses the existing private-loopback / trusted private HTTPS client, with the token in its environment.

```sh
python -m gateway.personal_cli remember pcb project "Study circuit design first"
python -m gateway.personal_cli search "circuit"
python -m gateway.personal_cli memory-list
python -m gateway.personal_cli ask "What should I study next?" --memory pcb
python -m gateway.personal_cli remind review "Review circuit notes" "2027-01-01T09:00:00+08:00"
python -m gateway.personal_cli quiet-hours --enabled yes --start-min 1380 --end-min 420 --utc-offset-min 480
python -m gateway.personal_cli reminder-list
python -m gateway.personal_cli task-alerts no  # turn off future automatic alerts
python -m gateway.personal_cli task-alerts yes
python -m gateway.personal_cli phone-alerts important --package com.example.notes --keyword "deadline" --keyword "截止" --calls yes
python -m gateway.personal_cli phone-alerts-show
# restore all explicitly paired notifications:
python -m gateway.personal_cli phone-alerts all --calls yes
python -m gateway.personal_cli forget pcb
```

### Exact memory edit/delete

The personal CLI now uses compare-and-swap for every memory mutation. Creating
a new ID uses a null expected revision (create-only); if another client creates
the ID before the request, the command fails rather than overwrite. For an
existing note, `remember` displays that exact stored record locally and asks
for `UPDATE`; `forget` displays the selected record and asks for `DELETE`.
Concurrent edits or delete/recreate under the same ID cause a 409 conflict;
inspect the latest version and choose again. For explicit noninteractive use,
pass the note's exact 24-character revision from the owner list/get result:

```sh
python -m gateway.personal_cli remember pcb project "Revised study plan" --revision <exact_revision>
python -m gateway.personal_cli forget pcb --revision <exact_revision>
```

The owner REST endpoint `POST /v1/personal/memory/get` accepts only
`{"id":"pcb"}` and returns the exact record, or null for missing. Both
`memory/put` and `memory/delete` accept the existing fields plus
`expected_revision`: a lowercase 24-hex revision for precise update/delete,
or JSON null **only for create-only put**. Confirmation must still be true.
A stale/missing compared revision produces HTTP 409 `memory_revision_conflict`;
invalid revision produces 400. Error responses never include current or old
note text. The compare and write occur under one SQLite write transaction.
A no-op update preserves the revision; real edits and delete/recreate change
it. Old databases' empty revisions migrate under one transaction without
changing notes or timestamps.

Every HTTP mutation must supply exactly one policy: `expected_revision`
(recommended), or `unconditional: true` for explicitly authorized legacy
overwrites/deletes. Missing policy, both policies, false or non-boolean
unconditional values are rejected (HTTP 400). Unconditional operations still
require `confirm: true` and can overwrite concurrent changes, so clients
should use revisions and never automatically fall back on conflict.
HTTP routes `POST /v2/agent/memory` and `POST /v2/agent/memory/delete`
enforce the same rule and continue to require the current session epoch.
`GET /v2/agent/memory` now includes each note's revision. The older Agent V2
CLI also reads and displays the exact selected record before prompting;
`memory-put` and `memory-delete` support `--revision` for noninteractive use.
Previously disclosed model context cannot be recalled.

```sh
python -m unittest -v gateway.test_memory_cas gateway.test_personal_context
```

The ask command prints the exact selected records and provider and requires typing SHARE. A live model may cost money and retain text previously disclosed; deleting a local note prevents future automatic retrieval, not recall or deletion of content already intentionally shared with a provider. One-off Pi scopes are not reused as regular conversations; their internal request/conversation namespaces are explicitly rejected by the regular planner. Local SQLite is private under OS permissions, not a comprehensive encrypted vault. Do not store secrets; deletion is not a guarantee of secure erasure of backups or model logs.

REST routes under /v1/personal require Bearer and the current X-RIO-Session. Browser Origin requests are denied. Memory mutation, deletion and reminder changes require explicit confirm. Context ask requires matching preview digest and unique request ID; cancel is /context/cancel. These are owner-client operations, not an unrestricted tool exposed to Pi. The local cancellation fence prevents late answers from publishing or replaying. If the original model cannot confirm termination, the cancel response includes `provider_cancel: "unconfirmed"`; already shared text cannot be recalled. Unexpected provider failures settle the request as a replayable error instead of leaving it in progress.

## Test

```sh
python -m unittest -v gateway.test_personal_context
python tests/personal_native_integration.py /path/to/rios_watch
python tests/task_alert_native_integration.py /path/to/rios_watch
python -m unittest -v gateway.test_phone_link
python tests/phone_filter_native_integration.py /path/to/rios_watch
```

Actual Pi Durable SDK used deterministic fixture responses with synthetic notes. Tests verify migration, CRUD, unrelated memory not transmitted, invalid consent and stale digest rejected, normal conversation isolation, cancellation fence, quiet hours, stable notification identity, restart and acknowledgement. The task test additionally hashes a real file, checks the exact artifact, then reads the genuine native notice. Next: owner-approved semantic and email relevance (not connected), user-facing memory management directly on wrist, and authorized visual Computer Use. Live camera remains a separate future feature.

If the personal reminder database temporarily fails, the ordinary notification inbox remains available; owner requests return a bounded storage-unavailable error. Reminder titles are bounded to the existing native display's UTF-8 field. The CLI's exact-confirmation flow includes an explicit cancel command for a pending personal question. No new credentials or model permissions are required.

## Task completion on the native display

![Native task completion notification](task-alert.png)

Actual local file hash and read acknowledgement; no synthetic progress or model call. Task notices are durable receipts, not durable job recovery: after a gateway restart, older notices explicitly say the task details are unavailable in the current session. Legacy receipts without session metadata are shown as session unknown. The session metadata is stored separately so an earlier gateway can still write the original receipt table on rollback. Notification IDs and read receipts are preserved; no prior task is restarted.

## Phone relevance on the native display

![Native phone notice filtering](phone-filter.png)

A real private HTTP pair using synthetic owner-selected messages; an ordinary message is filtered, the matching deadline is shown, and mark-read uses the real LVGL gateway. Physical Android pairing remains untested.

## Optional external Agent notifications

Inspired by [MCPWatch's wrist inbox and sleep queue](https://github.com/suleymangunel/MCPWatch),
[OpenClaw ESP node's separated transport and operator-facing reader](https://github.com/openclaw/esp-openclaw-node),
and [ESP-Claw's lightweight event-driven architecture](https://github.com/espressif/esp-claw).
RiOS implements its own small, source-scoped **send-only** bridge; it does not
bundle or copy those runtimes, and Pi remains the primary task engine.

A local hook which the owner explicitly installs can send a status notice
from Codex, Claude Code, OpenClaw, Hermes, Pi or another local process. The
watch receives it via the existing authenticated native notification feed,
even if it was offline when the message was queued. There is no model call,
remote shell, permission grant, external inbox read or automatic hook setup.

1. In the owner's gateway environment, configure
   `RIO_AGENT_NOTIFY_TOKENS` as a JSON object mapping explicit source names
   (`codex`, `claude-code`, `openclaw`, `hermes`, `pi`, `local`) to
   independent random secrets of at least 32 printable ASCII characters.
   Do not reuse the gateway owner token, phone/PC pairing tokens, a model API
   key, or a token from another integration. Omit the setting to disable
   the bridge. Restart the gateway after changing it.
2. Give a chosen local Agent hook only its own token via
   `RIO_AGENT_NOTIFY_TOKEN` in the hook process environment; do not give it
   the gateway owner token. Send one explicitly selected, short JSON event
   through stdin:

   ```sh
   # Example with harmless synthetic status; never forward entire prompts/logs.
   python -c 'import json,time;print(json.dumps({"event_id":"local-check-1","created_at":int(time.time()),"title":"Verification finished","body":"Check the result on your computer"}))' |
     python -m gateway.agent_notify_cli local
   ```

3. Connect the watch as usual and open Notifications. Mark read uses the
   actual native action and persists the read receipt. The label (e.g.
   "Codex relay") identifies a configured credential scope, **not proof
   that the named third-party Agent generated or verified the notice**.

The local CLI uses loopback HTTP only. The gateway REST contract is
`POST /v1/agent-notify/<source>` with the *separate* Bearer credential,
no browser Origin, and exact JSON fields event_id (1–80 ASCII characters),
created_at (integer Unix seconds), title (max 79 UTF-8 bytes), and body
(max 159 UTF-8 bytes). Owners may run the gateway over its existing verified
private LAN TLS mode, but the provided CLI intentionally does not connect to
a remote server. Never expose the listener publicly. Clock must be correct.

Receipts are idempotent for an identical event within its 24-hour lifetime;
a changed payload conflicts. New events older than 24 hours or in the future
are rejected. Keep at most 16 events per source in that window (including read
events for replay protection). At most two unread external notices occupy
the eight-slot personal feed; manual reminders and RiOS task results are
delivered first. Quiet hours defer new delivery. Expired events are removed;
a disabled source stops displaying its events (retained only until expiry,
so re-enabling within the window may make them visible again). No watch
wake interrupt, external permission approval, or live third-party integration
has been verified. Native approval for RiOS's own exact proposals is unchanged.

![Actual local status delivered to native RiOS](external-agent-native.png)

```sh
python -m unittest -v gateway.test_agent_notices
python tests/agent_notice_native_integration.py /path/to/rios_watch
```

The native integration starts a harmless real process, checks its exit code,
passes the selected status via the scoped CLI and verifies the persistent
LVGL read receipt. Third-party Agent hooks are not installed on the user's
computer; explicit per-Agent hookup remains an opt-in integration step.

### Codex hook adapter (optional)

Based on the [upstream notify configuration](https://github.com/openai/codex/blob/main/codex-rs/core/src/config/mod.rs)
and [legacy event payload](https://github.com/openai/codex/blob/main/codex-rs/hooks/src/legacy_notify.rs),
the provided `gateway.codex_notify` adapter consumes the turn-end event only.
It never reads session files or forwards prompt text, outputs, or project
paths. The notice says the turn ended, not that work succeeded. Codex may
emit turns from subagents; this compatibility adapter does not infer that
an event ended the main task.

To opt in, install the RiOS package or make the repository importable in
your chosen Python environment. Supply the Codex-specific send-only token
to that process, and set the local port using `RIO_AGENT_NOTIFY_PORT` if
needed. After reviewing any existing notifier, the owner can configure the
following in their user-level Codex settings (substitute their actual
Python path, and preserve any existing notifier through an owner-selected
wrapper rather than replacing it blindly):

```toml
notify = ["/absolute/path/to/python", "-m", "gateway.codex_notify"]
```

This is the upstream legacy argv interface; large payloads may encounter
operating-system command-line limits. The adapter performs only a bounded
two-second loopback request, returns without blocking a Codex turn on failure,
and does not approve any permissions. Set `RIO_AGENT_NOTIFY_DIAGNOSTICS=1`
in the hook process environment for a bounded static stderr failure category
(no credentials, payload, session IDs, server body, or paths). The default
is silent. The test uses the official event shape
and verifies actual ingestion, opaque deduplication and content omission.
No actual Codex user configuration has been changed.

## Opt-in offline reminder cues

For an explicitly selected one-shot reminder, the owner can add --offline to the remind command (or pass the boolean offline=true to the confirmed reminders/put API). --online-only disables it. A changed title or due time creates a new revision and does not inherit the previous offline consent. The authenticated wrist snapshot projects only up to four opaque reminder revision keys and UTC due times, within a six-hour lease. It never caches the title, message body, account data, or executable actions. Quiet hours are evaluated when the plan is issued.

If the watch is awake, has a trusted UTC clock, and a known Wi-Fi transport interruption occurs, the UI may display a generic Offline reminder cue at its due time (up to one minute late). The desktop host fixture similarly retains cues on a known loopback transport failure. DND suppresses the local cue; explicit sign-out, a changed remote epoch, invalid clock or protocol/auth failure clears the cache. Nothing persists across app restart or deep-sleep reset. A reminder edited or deleted while disconnected may still have a previously authorized local cue until the lease expires: the local screen explicitly asks the owner to reconnect to verify. The delivered gateway notice remains the authoritative inbox item and is never automatically marked read. A local cue suppresses a duplicate banner for its same revision when the original gateway session returns.

The gateway projection/quiet/revision controls, bounded wire and native LVGL transport-loss path are regression-tested; this is not evidence of physical RTC retention, a haptic alert, deep-sleep wake, or an online guarantee.

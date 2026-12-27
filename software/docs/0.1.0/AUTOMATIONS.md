# Owner automations & task hooks

RiOS runs owner-confirmed recurring schedules locally on the Gateway,
even while the watch is disconnected. The **Automations** app shows actual
schedule/hook counts, pending occurrences and the next due time. Rules are
created/edited/deleted using the authenticated owner CLI (or exact HTTP
routes); the watch is presently a status/notification client, not a
background push-wake scheduler.

## Recurring schedules

Set your private Gateway bearer in the owner environment, then run:

```sh
python -m gateway.personal_cli automation-list
python -m gateway.personal_cli schedule study "Daily review" 2027-01-01T09:00:00+08:00 --interval-seconds 86400
python -m gateway.personal_cli schedule verify-notes "Verify notes" 2027-01-01T18:00:00+08:00 --interval-seconds 3600 --hash-file notes.txt
python -m gateway.personal_cli automation-delete study
```

The CLI shows the proposed rule (and existing exact revision when editing)
and requires APPLY, or a deliberately supplied `--confirm`.
The interval is elapsed UTC seconds, not a time-zone-aware cron expression;
first due time requires an explicit offset. Bounds are 60 seconds through
30 days, maximum 16 rules. Recurring reminders persist in the authenticated
owner inbox. A fixed local **hash** task opens only a named Gateway inbox
regular file via the existing scope-checked task engine and delivers the
real SHA-256 artifact in Tasks. It never runs a shell, invokes a model, or
calls an external provider.

## Lifecycle hooks

```sh
python -m gateway.personal_cli hook pcb-done "PCB work finished" completed --match PCB
python -m gateway.personal_cli hook failed-jobs "Check failed task" failed
```

A hook is an explicitly enabled, literal task-title filter over a completed,
failed or cancelled task. Its only action in this version is a local
notification; it does not execute scripts, send mail, or recursively trigger
another action. Explicit automation notices are independent of the default
task-alert toggle. Both honor quiet hours and the same bounded unread
notification feed. Rules and notices carry stable identities.

## Durability & boundaries

The rules, occurrences and notification outbox use the Gateway's owner-private
SQLite database. One due occurrence is claimed durably before dispatch;
missed intervals coalesce into a single occurrence rather than flooding the
watch or replaying a batch of old actions. A crash after dispatch claim
makes a previous outcome **unconfirmed**, not blindly re-executed. Local
task completion is reconciled against the actual run/task identity. Outbox
insertion and settlement occur in one transaction. A rule edit/delete checks
its exact revision; removal cancels pending occurrences, not an operation
already claimed or an existing running task (which can be stopped in Tasks).
The worker sleeps until a due rule or hook event, with a bounded recheck;
the ordinary task path avoids automation DB work when no hooks are enabled.

The watch receives persisted notices on its existing authenticated poll after
reconnecting. This is not physical wake/vibration scheduling, unattended
model access, arbitrary cron/shell, or automatic third-party MCP execution.
The actual localhost HTTP regression exercises offline scheduling, a real
file hash, a real terminal hook, explicit rule revision, cancellation,
coalescing, restart and no-replay recovery without real external accounts.

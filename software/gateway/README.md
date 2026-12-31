# RiOS local gateway
A real, owner-authorized **localhost-only** application service, not a remote-control server. Standard library Python 3.10+; no dependency installation or external calls in the default mode.

## Run and test
```sh
cd gateway
PYTHONDONTWRITEBYTECODE=1 python3 -m unittest -v test_gateway
# Set a strong token in your local environment; never commit or send this value.
export RIO_GATEWAY_TOKEN="$(python3 -c 'import secrets; print(secrets.token_urlsafe(32))')"
python3 rio_gateway.py --workspace ./local-workspace --port 8765
```
Use a dedicated directory under your own control, not an existing personal documents directory. Place **only explicitly authorized test inputs** in `local-workspace/inbox/` for hashing. Generated files and hash reports live in a fresh private run directory per process; they survive locally but task state and request deduplication are intentionally process-local. No automatic resume, deletion, external network actions, shell commands, desktop/phone control, or scanning other paths. The server runs on 127.0.0.1 only and never accepts a remote bind option.

## HTTP v1
All routes require `Authorization: Bearer <RIO_GATEWAY_TOKEN>` (24–256 ASCII non-whitespace chars); unauthorized requests receive 401. JSON POST with Content-Type application/json and one explicit Content-Length, max 32KiB. V1 and V2 reject duplicate object keys, nonfinite numbers, ambiguous framing, truncated bodies and invalid UTF-8 before mutations. Responses are JSON with `ok:true` for mutations or `ok:false,error:<fixed code>` for errors. No CORS or token logging.

- **GET /v1/snapshot** — {session_epoch: nonzero uint32 randomly chosen at process start, seq: positive increasing mutation counter, service:"online", status:"Local gateway", active: total active, tasks:[...], attachments:[...]}. The same seq may appear on repeated reads with no mutation. Up to 6 tasks, active first. Each task: {id:positive uint32 unique in epoch, kind:"files",state:"queued"|"running"|"paused"|"completed"|"cancelled"|"failed",progress:0..100,title,subtitle,shots:0,files,can_resume,can_stop}. Attachments: {id:uint32,task_id:uint32,is_image:false,name,size,sha256}.
- **POST /v1/tasks** — Requires exactly one `X-RIO-Session: <session_epoch>` header from the current snapshot; missing, duplicated or stale headers return 409 session_mismatch before task creation. {request_id:"unique-request-id",kind:"generate"|"hash"|"image",name:"sample.txt",steps:1..20 (optional, default10)}. Explicit submission is the approval to perform exactly this restricted local operation, not other actions. Returns 201 {ok:true,task_id}. Generate writes real deterministic chunks to a private task file. Hash reads an explicitly staged regular inbox file, produces a real SHA256 report. Hash files max 8MiB. Optional image job imports an explicitly staged PNG (Pillow dependency; <=8MiB, <=2048×2048, <=4M pixels, single frame), validates it and reports shots=1,files=0, is_image=true. This is an imported image, never a claim of live screenshot acquisition. Only safe ASCII basename of <=40 chars; no path traversal, symlink final component, devices, directories, arbitrary paths or executable actions. Six active tasks (including workers cleaning up cancellation), 64 resident task records. Completed workers are archived on demand without discarding verified attachments. Terminal tasks whose notification and hook receipts have not yet been accepted by the persistent store are not evicted. At the resident limit, a new submission may receive 429 task_alert_backlog until storage recovers or the owner acknowledges queued notifications; retry the original request only after this pre-dispatch error. Worker admission now records a durable identity before dispatch. Known terminal outcomes survive a crash if the terminal receipt was committed; otherwise an exited run's outstanding task is conservatively unconfirmed. This does not automatically rerun work or recover an unstored result.
- **POST /v1/actions** — {request_id,session_epoch,task_id,action:"pause"|"resume"|"cancel"}. Current epoch required; mismatches return 409 session_mismatch. Pause stops new chunks, resume continues, cancel prevents publishing output. An already in-flight chunk may finish; cancelled partial files removed. Terminal state immutable. Returns 200 {ok:true,task_id,state}. Approval/reject and arbitrary actions unsupported and rejected. 
- **GET /v1/tasks/history** — Read-only task receipt history (current bearer token and current `X-RIO-Session`, no browser Origin). Returns up to 64 recent entries from a bounded 512-entry journal; each includes `run_id`, `task_id`, `current_run`, kind/title, last recorded state, and Unix millisecond timestamps. Exited runs with no terminal receipt become `unconfirmed`; live peer runs are not treated as dead. Old task IDs are not addressable in the current run and no receipt grants approval or replays an operation.
- **GET /v1/tasks/{task_id}/attachments/{attachment_id}** — include `X-RIO-Session: <session_epoch>`. For imported images, append /preview to request bounded raw 160×160 RGB565 little-endian, black letterbox preserving aspect ratio; X-Width, X-Height and X-SHA256 of preview bytes. Only exact owning task can obtain bytes; wrong task→404, wrong epoch→409, changed bytes→409. Returns verified byte payload, Content-Length and X-SHA256, not a fake URL. No live screenshot captures; image imports can increment shots.
- **POST /v1/chat** — include `X-RIO-Session: <session_epoch>`; JSON {request_id,message,conversation_id?}, 1–4096 chars, returns {ok:true,text} only from configured DeepSeek. If no key: 503 provider_offline (no external request). Explicit chat sends current message and bounded prior turns in the same conversation only, model, max_tokens=512, thinking disabled; up to 16 recent owner-local conversations in an LRU cache and 8 recent exchanges per retained conversation, request context <=24KiB, retained <=32KiB. Default conversation_id "default". Concurrent same-conversation requests rejected; no tools, workspace data, gateway token, other conversations, or automatic attachments sent.
- **POST /v1/asr** — include `X-RIO-Session` and `X-Request-ID`, Content-Type audio/wav. Body is explicitly selected complete short WAV, mono 16-bit PCM at 16 or 24kHz, <=15 seconds, bounded byte size. Validates RIFF, format and declared frame data before submitting multipart field file to official DeepSeek. Returns JSON {ok:true,text,duration_ms}. No microphone recording, background listening, or auto-upload.
- **POST /v1/tts** — JSON {request_id,session_epoch,text,voice_id:"stella"|"tide",format:"wav"|"pcm"}; nonblank text <=512 characters. DeepSeek official TTS returns raw PCM; validates response content type, byte size, even sample alignment and max 45 seconds. For requested wav wraps verified PCM into a standard complete WAV locally. Returns binary audio/wav or application/octet-stream, X-Sample-Rate=24000, X-Channels=1, X-Bits-Per-Sample=16, X-SHA256 of actual response bytes. Failed/uncertain provider calls are not retried automatically; request ID deduplication applies to voice operations too, with 8MiB bounded voice replay cache (evicted replies return 409 replay_expired, never re-bill).
 
## DeepSeek setup and explicit CLI

Set your own key in the gateway process environment, never in the watch or CLI:
```sh
# DEEPSEEK_API_KEY is optional; ASR/TTS are independently configured and disabled until selected (see LOCAL_VOICE.md).
# DEEPSEEK_MODEL defaults to deepseek-flash (V4.1 Flash).
# Explicit alternative: DEEPSEEK_MODEL=deepseek-v4-pro
python3 rio_gateway.py --workspace ./local-workspace --port 8765
# Separate terminal, same RIO_GATEWAY_TOKEN as gateway.
python3 rio_cli.py --port 8765 --conversation default chat --message "你好，介绍一下RiOS"
python3 rio_cli.py --port 8765 --conversation default voice --input ./selected.wav --output ./new-reply.wav
```
The voice CLI sends a user-selected WAV through ASR, chat with scoped context, then TTS (first 512 reply characters), validates returned WAV and refuses to overwrite an output. It does not play audio or access the microphone. Every explicit external provider operation can incur cost; default per-process cap 64 total DS chat/ASR/TTS attempts, 20s socket timeout, bounded response read, serialized voice calls. Only fixed official HTTPS endpoints, no redirects or environment proxy, normal certificate verification. No key or actual provider calls in tests. Tests use an injected HTTP opener for DeepSeek request/response fixtures and actual authenticated local TCP client; silence is a deterministic test signal, not a real ASR/TTS result. Real model inference requires an owner-supplied API key. Live microphone/speaker, physical device control and cancellation of an already-sent or billed provider operation are not implied by the protocol tests. The separate approval planner and Companion bridge below can propose only their explicitly bounded operations.

Official API references (verified 2026-12-26): [DeepSeek chat completions](https://api-docs.deepseek.com/api/create-chat-completion), [speech-to-text](https://api-docs.deepseek.com/api/asr/), [text-to-speech](https://api-docs.deepseek.com/api/tts/).


Request IDs enforce same-operation retry within the current gateway epoch. The most recent 1024 gateway and 128 planner responses remain in RAM; private SQLite request fingerprints fence older evicted responses (409 replay_expired) and reject changed intent (409 request_conflict). A pending provider retry returns 409 and an uncertain/failed provider operation is never automatically repeated. Retained chat and voice failure receipts replay the original HTTP status and error code; retained chat, voice and synchronous plan receipts are checked before provider availability, including conflicting request IDs. New requests that have not contacted an offline provider may be explicitly retried later. After a process restart, the old epoch is rejected; obtain a new snapshot and explicitly submit a new operation only when intended. A new epoch exposes only bounded task outcome history; it does not restore prior approval authority, recover arbitrary task checkpoints, or automatically re-run previously approved work. Gateway tokens are shared-owner credentials, not multi-user identities. Protect the workspace against other local users; this is not a sandbox against an adversarial account with direct write access. Linux supports O_NOFOLLOW; other platforms require exclusively owner-controlled workspace. No persistence of credentials or general chat history. Private run directories retain explicit proposal/decision records, task and workflow metadata, generated artifacts, and opaque request fingerprints. They grow with completed work; owners should manage offline archival/storage after stopping the session, not delete a live replay ledger. Keep the run directory private. Unit tests use a local injected fixture provider to verify context isolation, not real model inference. Optional Pillow imports are tested using generated fixtures; set RIO_TEST_FRAME to an existing actual LVGL PNG for real image import acceptance.

## DeepSeek Agent proposals

The watch's DS Agent additionally supports bounded function selection (not arbitrary execution).
`agent_planner.Planner(gateway, provider=None, companion=None)` wraps the same configured DS
ChatCompletion transport and its shared call budget; an absent key is offline. The model receives
the owner's current message, recent bounded same-conversation turns and a six-tool allowlist.
No file contents, screenshots, companion credentials, or task artifacts are automatically sent.
Tool arguments are independently validated (including duplicate JSON keys, exact permitted fields,
type checks and safe basename); a filename proposed by the model must occur in a recent user turn.
Unknown tools, multiple calls and malformed/truncated results are rejected. Model tool output never
executes a capability, never approves an action, and cannot create a device session.

- **POST /v1/plan** JSON `{request_id,session_epoch,message,conversation_id?}`.
  Returns `{ok:true,text,proposal:null}` for a chat response, or
  `{ok:true,text,proposal:{id,session_epoch,target,action,scope,params,expires_at,expires_in_ms,digest,state}}`.
  target is gateway or companion. Exact action <=39 UTF-8 bytes and visible scope <=95 bytes,
  so a watch can display the proposed object and operation without hidden truncation.
- **POST /v1/plan/cancel**, current epoch in X-RIO-Session, JSON `{request_id,session_epoch}` using the original plan request ID. Cancellation preempting a plan or while the model is in flight fences the result and prevents pending proposal execution; a still-pending proposal is cancelled. Response `{ok:true,status:"cancelled"|"completed"}` describes the authoritative local fence; `provider_cancel:"unconfirmed"` is additionally returned if the sidecar cancellation/release cannot be verified. It does not promise termination of an already-sent/billed provider request. Quick reminders and local task stops are serialized with cancellation: a cancel that wins before commitment prevents execution; after commitment it observes a completed command. Async polling/replay projects the current proposal state and clears cancelled results. A submitted approval cannot be undone here; use the task's independent cancellation route. Reusing a cancelled request returns 409 plan_cancelled.
- **GET /v1/proposals/{id}**, current epoch in X-RIO-Session: returns `{ok:true,proposal}`.
  `Planner.snapshot()` exposes the latest pending proposal with monotonic remaining TTL;
  a caller can query a known earlier proposal ID separately. Default 90-second deadline.
- **POST /v1/proposals/{id}/decision** JSON
  `{request_id,session_epoch,digest,decision:"approve"|"reject"|"cancel"}`.
  Owner must explicitly approve the same ID/epoch and full 64-hex SHA256 digest. Reject/cancel
  only pending proposals, never submit. Expired/failed/terminal proposals cannot execute.
  Recent replays of the same request ID return the original outcome/current proposal without a second
  model or task call; a changed request with the same ID is rejected. Archived terminal proposals remain queryable but cannot be approved again. Older response bodies return replay_expired rather than repeating an action.
- Local capability: create a test file (1–20 blocks), hash a staged inbox file, import a staged
  PNG. Actual approved submission calls `Gateway.submit` once and returns state submitted plus
  task_id. List the task, cancel/pause/resume or obtain verified artifacts using existing endpoints.
- Optional companion capability: list staged text basenames, read one named staged bounded text
  file, or render a RiOS demo framebuffer. The watch's confirmation creates exactly one paired
  companion proposal and registers the corresponding gateway task, returning awaiting_operator,
  task_id and exact companion_ref (id/digest/session). This is not device permission and not an
  assertion that the device acted. The separately authenticated local operator must inspect and
  approve the actual companion target and digest. No companion configured -> 503 companion_offline.
  A failed/uncertain handoff registration retains the known reference for diagnosis and does not
  retry or claim remote cancellation. Generic shell, desktop capture, arbitrary remote inputs,
  credential selection and other device operations are not exposed by this planner.

Run planner validation: `PYTHONDONTWRITEBYTECODE=1 python3 -m unittest -v test_agent_planner`.
The suite injects local provider/companion fixtures, checks tool schemas/arguments, immutable digest,
approval expiry, isolation and one-shot execution, and exercises a real Gateway file-generation
task and verified result. No provider or owner-controlled device was accessed. Companion actual
operator approval and transport tests live in the companion project's suite.

Official API contracts: [DeepSeek tool calls](https://api-docs.deepseek.com/guides/tool_calls/),
[Chat Completion API](https://api-docs.deepseek.com/api/create-chat-completion/).

## Private LAN TLS (explicit opt-in)

Default is still loopback-only HTTP. To enable an owner-controlled private LAN listener for a future ESP32 client, provision a certificate with an IP/DNS subjectAltName for the selected address, retain the private key in an owner-only location, and install the corresponding CA on the device. Use a strong gateway token (at least 32 characters).

```sh
python3 gateway/rio_gateway.py --workspace "$HOME/.local/share/rios-watch/work"   --tls-bind 192.168.1.20 --tls-cert /owner/path/cert.pem --tls-key /owner/path/key.pem
```

Replace the example address and paths with your actual private IP and provisioned files. TLS is never enabled with a blind certificate or public/any-address binding. Do not expose the listener to the Internet or disable certificate validation. The TLS test uses an isolated temporary local certificate and verifies server trust, bearer authentication and invalid bind rejection.

The real Companion integration tests use a temporary paired client and independent operator token. A watch approval calls the exact proposal, not the local operator approval endpoint. The gateway only executes after the operator independently authorizes the companion's exact digest, returns verified actual artifacts, and never automatically retries uncertain side effects.

For the same planning route through the CLI, use `rio_cli.py plan --message "Generate report.txt"` to receive a pending proposal, or `voice --agent --input input.wav --output response.wav` to use ASR and the planner. Neither immediately executes a proposed action; confirm its exact ID/digest through the watch approval UI or explicitly through the CLI `decision` command.


## Optional phone pairing lifecycle

The phone bridge defaults to one-time pairing and a 15-minute session.
The phone owner may explicitly send `renewable:true` with the original
pair configuration to enable bounded renewal. Authenticated
`POST /v1/phone/renew` with empty JSON and the same phone bearer/session
returns remaining lease and absolute lifetime in seconds. It preserves the
original package/media/call scopes and requires a fresh heartbeat (25 seconds);
each renewal extends the lease at most 15 minutes and never beyond 6 hours
from initial pairing. No automatic action approval; short disconnect recovery probes only the still-valid original lease.
After expiration, revoke or phone-side close, an owner-authenticated
`POST /v1/phone/watch/pair-code` with current gateway epoch and empty JSON
can issue a fresh one-time setup token (5 minutes), only when disconnected.
It invalidates the previous unused setup token; it never returns a phone
session credential or silently reconnects a device. Keep setup codes private.

Optional owner-confirmed 30-day binding and explicit one-tap resume are documented in
[Phone link and recovery](../docs/PHONE-LINK.md). It is disabled by default.

### Optional local Agent status relay

See [personal notifications](../docs/personal/README.md#optional-external-agent-notifications)
for a source-scoped, opt-in send-only CLI and durable wrist inbox. Separate
credentials cannot call owner, approval, workspace or phone APIs. No automatic
third-party hook configuration or model call is performed.

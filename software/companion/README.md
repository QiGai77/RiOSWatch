# RiOS Companion · authorized local device actions

A working Python 3.10+ standard-library companion service. It is independent of the AI gateway and MCU firmware; it never turns model-generated text into an executable command. It binds **only 127.0.0.1**, default port **8766** (gateway defaults to 8765). No external network listener, TLS termination, cloud relay or remote phone application is built in.

## Capabilities

| Action | Enabled when | Actual behavior |
| --- | --- | --- |
| `pc.list_text_files` | Operator selects a dedicated directory | Lists up to 100 visible bounded text-file basenames (no nested scanning). |
| `pc.read_text` | Same, and approved proposal | Reads one regular UTF-8 .txt/.md/.json/.csv/.log file, ≤64 KiB; returns content and SHA256. |
| `pc.capture_rios_frame` | Explicit local RiOS executable and separate artifact directory | Runs only `rios_watch --demo --output <generated frame>` (no arbitrary arguments or shell). Returns verified real 466×466 PNG, byte count and SHA256; approved session can retrieve bytes. This is a RiOS demo framebuffer, not a user's desktop screenshot. |
| `windows.client_click` | Explicit local Windows HWND, PID and exact title configured | Sends one approved client-area click exclusively to that stable process/window, only visible and foreground. No global cursor injection, typing or hidden control. |
| `android.usb_status` | Explicit ADB executable and authorized USB serial configured | Fixed `adb -s SERIAL get-state`. No arbitrary shell, file access, screen capture or APK installation. |
| `android.app_tap` | Explicit authorized USB serial, a single exact package, upright display dimensions configured by owner, and exact operator approval | One bounded tap on display 0 after verifying device, package UID, awake/unlocked state, upright geometry, and stable foreground activity/window identities. No arbitrary command/text, app launching, swipe, file access or capture. |

All operations, including read-only operations, require a separate deliberate operator approval. The Windows/Android adapters are disabled by default and not hardware-tested. They do not imply full remote PC/phone control, an Android app, or remote pairing over the Internet.

The optional Windows target is intentionally narrow: the operator must select the actual window, verify it and bring it to the foreground. PID, process creation time, HWND, title and visible/foreground state must still match when executing. A dispatched click is not evidence that an application completed a transaction. Input is limited to a single approved client coordinate, no automatic selection of targets.

Android users must themselves enable USB debugging, physically authorize the PC's RSA key, and configure that serial. The companion does not install ADB, pair debug keys, configure debugging, or change Android permissions. Do not point either adapter at a device/application belonging to somebody else.

The Android tap is a deliberately narrow, optional operation. Supply all of `--adb-exe`, `--adb-serial`, `--adb-app-package`, `--adb-display-width`, and `--adb-display-height` when starting the local service; omitting the last three leaves only USB status. The app package and dimensions are local operator configuration, never model parameters. Proposal parameters are exactly `{"x":20,"y":100}` (bounds are the configured width and height). The immutable proposal digest covers the exact USB serial, package, upright display and tap coordinates. A local operator must review and approve every tap; choose a non-sensitive test app and keep it visibly open and unlocked during delivery. Android SDK/ROM variations that do not yield the expected identity fields are rejected, not guessed.

Android's `adb shell input -d 0 tap` is a fixed global input primitive, not an atomic app-targeted transaction. The adapter verifies the same package UID, resumed activity instance/task and focused window twice before dispatch, and again afterward. A foreground change can still race the final command, or an overlay may intercept the touch. Never enable this for sensitive apps, transactions, permission prompts or another person's device; do not change the foreground during operation. On uncertainty the proposal fails and is not automatically retried. A successful dispatch does not prove the app operation completed. This capability has injected-runner test coverage only; it has not been tested on a physical phone. Android screenshot access is not implemented.

## Run on the PC

Create separate dedicated directories for approved inputs, generated frames and an operator token path in your own protected directory. Place only explicitly authorized sample files in the input directory. Never use a home directory, drive root, personal documents folder, or directories writable by untrusted local processes.

```bash
# Run from the repository root, with an already built host simulator.
WORK="$HOME/rios-companion-private"
mkdir -p -m 700 "$WORK/input" "$WORK/artifacts"
python3 companion/service.py serve \
  --admin-file "$WORK/operator.token" \
  --allow-dir "$WORK/input" \
  --frame-exe "$(realpath ./build-host/rios_watch)" \
  --artifact-dir "$WORK/artifacts"
```

No frame executable? Omit both frame options. No optional capability is silently enabled. On Windows use Python (`py -3`) and a previously verified absolute executable path for the supported frame renderer; Linux/WSL binary paths cannot be executed directly by Windows Python. Configure only what is really available. Windows operator-token files must be placed in an owner-only ACL-protected location; POSIX token creation and loading additionally enforce mode 0600.

Local operator commands (second terminal; set the same WORK path):

```bash
WORK="$HOME/rios-companion-private"
python3 companion/service.py pair-code --admin-file "$WORK/operator.token"
python3 companion/service.py pending --admin-file "$WORK/operator.token"
python3 companion/service.py approve --admin-file "$WORK/operator.token" PROPOSAL_ID PROPOSAL_DIGEST
# Alternatives:
python3 companion/service.py reject --admin-file "$WORK/operator.token" PROPOSAL_ID PROPOSAL_DIGEST
python3 companion/service.py stop --admin-file "$WORK/operator.token" PROPOSAL_ID
python3 companion/service.py revoke --admin-file "$WORK/operator.token" SESSION_ID
```

The pair-code command displays a one-use 12-character random challenge, expires in 90 seconds and permits five attempts. Share it deliberately with the frontend you intend to pair. The frontend sends it to the local service, then stores its 5-minute bearer token in memory. Re-pair by another local code exchange when expired; no refresh tokens. Never put the operator token file or session tokens into model prompts, screenshots, logs or version control. Restart clears all sessions and approvals; a stale token file left by abnormal termination is not reused (verify the stopped process and then remove that stale file yourself).

## HTTP v1 contract

JSON bodies are strict, limited to 32 KiB; duplicate keys, non-JSON body, browser Origin, query strings and unknown actions are rejected. Requests use a bearer token in the header, not a URL. No CORS or browser credentials. All responses are uncached.

| Method/path | Credential | Body / result |
| --- | --- | --- |
| GET `/health` | none | service liveness only |
| POST `/v1/operator/pair-code` | operator | empty object; pairing code |
| POST `/v1/pair` | one-use code | {code,label}; {session,token,expires_in} |
| GET `/v1/capabilities` | paired session | enabled capability schema |
| POST `/v1/proposals` | paired session | {kind,params}; exact immutable proposal |
| GET `/v1/proposals` | paired session | only owner's proposals |
| GET `/v1/proposals/{id}` | paired session | exact owner's proposal state |
| GET `/v1/operator/proposals` | operator | all pending/completed proposals to review |
| POST `/v1/operator/proposals/{id}/approve` | operator | {digest} |
| POST `/v1/operator/proposals/{id}/reject` | operator | {digest} |
| POST `/v1/proposals/{id}/execute` | paired session | {digest}; consumes approval once |
| POST `/v1/proposals/{id}/stop` | owning session | empty object; cancels one proposal or requests running stop |
| POST `/v1/operator/proposals/{id}/stop` | operator | empty object; targets one proposal |
| GET `/v1/proposals/{id}/artifact` | owning session | actual verified PNG bytes, only for succeeded framebuffer proposal |
| POST `/v1/operator/revoke` | operator | {session}; revokes one session |

The digest is SHA256 over canonical UTF-8 JSON of `{id,session,action,target}` (sorted keys, compact separators). The operator reviews the supplied immutable proposal in the **local** pending command, sees the exact target and parameters, then approves/rejects the exact ID and digest. The paired client cannot access operator endpoints. Approval expires with the proposal (maximum 60 seconds from proposal creation); no generic approval grants a class of operations. A mismatch or another session's ID never executes. A single approved proposal is atomically consumed before execution; duplicate calls return its existing state/result rather than repeating any side effect. New proposal submissions receive new IDs and must be independently approved.

Stop never means stop all. Before execution it cancels exactly the proposal; while running it requests stop. The frame renderer's own child process is terminated if cancellation is observed. A click or already-completed operation cannot be undone; if a stop races after delivery, the final result must not be described as rolled back. Failed/uncertain operations are not automatically retried.

## Gateway integration contract

Gateway and companion have distinct local secrets. The gateway should proxy only paired-session requests after explicit user pairing, or use a trusted, user-enabled transport which terminates securely on a paired PC. Store the paired token outside model context. A watch UI can show `proposed` as awaiting approval and poll the proposal state; only `succeeded` indicates an actual successful adapter result. File and screenshot outputs must be fetched with the same session and exact proposal ID. Do not translate ordinary AI "continue" into operator approval. Do not forward gateway API credentials to a companion or reuse those as its operator credential.

This implementation deliberately retains the loopback boundary: an ESP32 on a local Wi-Fi network cannot connect directly to it. Remote transport, authenticated TLS pairing, physical phone compatibility, and an authorized bridge require additional integration. The current HTTP/action engine is real and directly usable on the owner's local computer; it is not yet reachable from a physical watch. Never expose the raw service through a public tunnel.

## Test evidence

```bash
python3 -B companion/test_companion.py
# If the actual host binary is elsewhere:
RIO_TEST_FRAME_EXE=/absolute/path/rios_watch python3 -B companion/test_companion.py
```

The cloud suite runs the actual HTTP entrypoint in an isolated temporary workspace. It covers missing/invalid credentials, single-use pairing, attempt limits, operator separation, ownership, expiry, unavailable capabilities, exact-digest mismatch, approval gate, replay, stop and reject, symlinks/path escape rejection, text size bounds, and real LVGL host framebuffer capture and integrity. Mock Android status verifies the fixed argv and no shell. Run `python3 -B companion/test_android_tap.py` for the isolated injected-runner tests covering exact package/coordinates, operator approval, wrong serial, unavailable/rotated/locked device, identity races, cancellation and replay. No real Windows or Android device is accessed by tests. Results are process-local and bounded; no persistence, background surveillance, secret extraction, shell execution or system setting changes.

Security scope: this is an owner-controlled local service, not a hardened multi-user OS sandbox. POSIX directory handling uses a held directory descriptor and O_NOFOLLOW for files. Windows file handling rejects reparse points and verifies identities, but the directory must be protected against concurrent malicious local changes (not a guarantee against another privileged process). Use OS account/file permissions and a dedicated workspace, not arbitrary existing private folders. No unauthenticated discovery outside the loopback listener.

### Optional importable gateway client

`companion/client.py` implements `CompanionClient` with standard-library HTTP, forced loopback, no environment proxy/redirect, bounded response bytes, and no operator credential or approval method. It is **OFF by default**. An authorized local application can instantiate it from explicit paired credentials, or call `CompanionClient.from_env()` only when `RIO_COMPANION_ENABLED=1` and `RIO_COMPANION_PORT`, `RIO_COMPANION_SESSION`, `RIO_COMPANION_TOKEN` are configured by the owner. It can also pair using an explicitly supplied one-time operator code:

```python
from companion.client import CompanionClient, CompanionClientError

# User deliberately provides the operator's current pairing code.
client = CompanionClient.pair(8766, code, "RiOS gateway")
ref, pending = client.propose("pc.read_text", {"name": "notes.txt"})

# The gateway stores ref.id, ref.digest and ref.session *together* with its own
# new uint32 task ID + epoch. A watch approval button cannot call operator approve.
current = client.status(ref)       # proposed => awaiting_approval
# The owner uses the separate local operator CLI to approve this exact ID/digest.
# Only then does the client's execute call actually dispatch.
try:
    result = client.execute(ref)
except CompanionClientError:
    # Remain pending/error; do not mark complete.
    pass
```

Gateway mapping: assign each immutable companion proposal a unique gateway task ID (never truncate/hash the ID into uint32 without a collision check). Keep full reference, epoch and its mapping under gateway synchronization. `watch_state` maps proposed → awaiting_approval, approved → queued, running → running, succeeded → completed, failed → failed, rejected/cancelled/expired → cancelled. Set indeterminate progress while active unless adapter supplies a genuine metric. A watch-side rejection or stop may call `client.stop(ref)` only for that task. A watch-side approval only requests/awaits local operator review; it never carries an operator secret, triggers external authorization or changes state to completed. Only explicit local operator approval plus exact execute can succeed. Artifact retrieval checks size and SHA256, then the gateway may associate its own attachment ID with the correct task and digest; do not expose a direct local file path. Service/token expiry is a disconnection or cancelled/error state, never completion.


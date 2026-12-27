# RiOS Connect HTTP v1
All endpoints relative to the locally launched bridge. Default loopback HTTP; LAN must use explicit private IPv4 and trusted TLS. No cross-origin or public listener. JSON POST body max 192 KiB; use Content-Type application/json. Pair code never in URL. All privileged requests require Authorization: Bearer <session token>. Each strictly validated job has one ID, digest, scope/target, expiry, and state. Tokens expire in 15 minutes. The native watch must not store an operator credential; the local operator alone enables developer lease or approves device operations.

| Endpoint | Contract |
|---|---|
| GET /v1/health | liveness only |
| POST /v1/pair | {"code":"one-use","label":"RiOS Watch"} → session/token/expires_in/workspace/host/capabilities |
| GET /v1/status | current device capability list, workspace, expiry and developer_seconds |
| POST /v1/jobs | {"kind":"terminal.run","params":{"argv":["git","status"],"cwd":".","timeout":60}} → job ID/state/digest |
| GET /v1/jobs | session-owned jobs; output bounded per job |
| GET /v1/jobs/{id} | owned job and actual result/stdout/stderr |
| POST /v1/jobs/{id}/confirm | {"digest":"..."}; only after locally authorized development lease, only terminal/workspace, explicit paired user confirmation |
| POST /v1/jobs/{id}/execute | {"digest":"..."}; consumes approved operation once, never executes pending/rejected/expired |
| POST /v1/jobs/{id}/stop | {}; cancels exact job or requests stop |
| GET /v1/jobs/{id}/image | PNG bytes for owning session after approved capture succeeds |
| POST /v1/disconnect | {}; revoke session and request cancellation of ongoing operations |

Job parameter forms:
- workspace.list / workspace.read: {"path":"src/example.txt"}
- workspace.write: {"path":"src/example.txt","text":"...","expected_sha256":null} for a new file; existing file requires previously observed SHA-256.
- terminal.run: exact argv array, cwd relative to operator-approved workspace, timeout integer 1–120.
- windows.screenshot / android.status / android.screenshot: {}
- windows.click / android.tap: {"screenshot_id":"exact previous job id","x":100,"y":40}
- android.swipe: same plus x2,y2,duration_ms 100–2000.

State mapping for native gateway: pending => approval, approved => queued, running => working, succeeded => done, failed => failed, rejected/cancelled/expired => cancelled. Never invent percentage for arbitrary terminal work; use indeterminate status. Terminal exit code and I/O originate from the real process. Only mark files/screenshots after successful exact job. Native firmware integration is a follow-up; this contract is provided and the local service has actual HTTP tests.

### Explicit file export / native gateway integration

- Capability `workspace.export`: exact parameters `{"path":"relative/selected.pdf"}`, allowed document/code/image/CAD suffix and 8 MiB. The selected file's dimensions are not guessed; size, modification time and file identity are frozen as metadata at proposal. The file is read only after explicit local approval and source identity is rechecked.
- Successful export response `job.result` contains `name, bytes, sha256`; `job.has_file` indicates retention.
- `GET /v1/jobs/{id}/file` returns the actual approved bytes (octet-stream), only the same valid session; success and retention required.
- Job responses include `approval_origin`: `local`, `remote_dev`, or null. Native gateway-v2 accepts execution/results only after `local`. Export is excluded from remote development confirmations.
- Binary capture and export retention share a bounded 24 MiB RAM budget; revoke invalidates session and removes its cached binary artifacts. Expired/evicted artifacts fail rather than substituting demo data.
- See [Connect V2](../../docs/CONNECT-V2.md) for the native gateway's two independent exact approvals and actual task result routes.

### Opt-in Android camera operations

The operator explicitly selects a package via `--camera-package` when launching the companion
alongside its authorized serial. Only then does it advertise `android.camera_screenshot` and
`android.camera_shutter`. No automatic package discovery or app launch.
`android.camera_screenshot` has exact empty parameters; `android.camera_shutter` accepts only
`screenshot_id,x,y` from the same session's fresh selected camera screenshot. Both require
local approval (and the native watch approval when reached through Connect V2). The selected
package / resumed concrete activity, source dimensions, and stable 40×40 shutter control patch
are checked around the authorized action. A successful result reports dispatched input only,
not an independently verified saved photo. Real phone validation remains outstanding.

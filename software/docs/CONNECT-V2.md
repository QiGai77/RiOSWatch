# RiOS Connect · Native Watch Gateway integration

**Actual owner-authorized local device workspace.** This is a software integration, not flashed hardware. Uses the existing native watch task, approval and attachment contracts. It does not implement a publicly exposed remote terminal, monitoring daemon, unrestricted autonomous computer use, live video stream, or privilege elevation.

## 1. Bring up your own PC's visible companion

From the RiOS repository on your own non-admin Windows user:

```powershell
py -3 -m pip install Pillow
py -3 companion/connect/bridge.py --workspace "D:\RiOSWorkspace" --desktop
```

The working directory must be a deliberate project directory, not the drive or your entire home. Desktop capture is disabled without `--desktop`. For an owner-authorized USB Android device, install the official platform tools yourself, accept the computer's USB debugging authorization on the phone, and start with `--adb <absolute-adb-path> --serial <selected-serial>`. This feature uses only fixed status/screencap/tap/swipe commands to that serial. No arbitrary Android shell, background monitoring or screenshot loop.

In the local companion console issue `pair`. The one-use code expires after 90 seconds. The other device cannot approve for this console; it has to be operated by the owner. A local development lease from the older browser-only companion interface is **not** accepted as local approval on this new gateway path.

## 2. Start the native gateway on the same PC / private host

In a separate visible owner terminal, with your gateway bearer token and optionally your own configured DeepSeek API credentials (no keys required for direct Connect tools), run:

```powershell
py -3 -m gateway.connect_v2 --workspace "D:\RiOSGateway" --connect-url http://127.0.0.1:8767
```

Enter the one-use companion pairing code at the hidden interactive prompt. The gateway credential is read from its existing `RIO_GATEWAY_TOKEN` environment variable, or a hidden prompt. The companion token stays in the gateway process memory and never goes to the watch, hosted simulator, agent model, URL or JavaScript. Pair session 15 minutes, no auto-reconnect or auto-renew; revoke or restart when needed.

The default is loopback-only. For the actual watch to use the gateway across a trusted owner-private network, explicitly provision a certificate trusted by the watch with an IP SAN for the selected private network IP, and use existing native gateway TLS options:

```text
--tls-bind 192.168.1.20 --tls-cert path/to/gateway-cert.pem --tls-key path/to/gateway-key.pem
```

Use your actual private IPv4 address and certs; do not publish port 8765 or 8767 on the Internet. If the companion and gateway are on different owner-controlled hosts, only use `--connect-url https://<private-ip>:8767 --connect-ca <owner-ca.pem>` with a verified TLS host and an existing authorized LAN/private routed VPN. Existing trusted VPN subnet routes may make an RFC1918 address reachable; direct arbitrary public or CGNAT endpoints, uncertified peers and automatic VPN setup are intentionally unsupported. No redirects or proxy environment inheritance by the Connect client.

The current ESP32 RTOS overlay and native host client use the existing `/v1/plan`, `/v1/snapshot`, approval decision, task action, and attachment routes. Configure their gateway URI, ordinary gateway bearer and CA as before. The watch never receives the companion bearer. The newer firmware overlay is still to be target-compiled/flashed against actual board BSP.

For other modules integrating an already-created pristine gateway, before `serve_forever` and before any request:

```python
from companion.connect.gateway_client import ConnectClient
from gateway.connect_v2 import install

# Read the pair code in the visible owner's setup via a hidden interactive prompt.
client = ConnectClient.pair(owner_selected_url, user_entered_code, "RiOS gateway", ca=owner_ca_path)
install(server, client)
# Other optional modules can wrap server.RequestHandlerClass after this.
```

Do not replace an already-running or legacy-paired gateway. `install` fails closed if any existing requests/proposals/tasks or an old Companion client exists.

## 3. Submit and review an actual action

Exact short recognized user phrases work directly, without a model API key:

- 电脑截图 / 截取电脑屏幕 (only with opted-in Windows desktop)
- 手机截图 / 截取手机屏幕 (only selected authorized USB serial)
- 检查手机连接 / 手机连接状态
- 查看工作区 / 列出工作区文件
- 手机相机截图 / 查看手机相机 (separately opted-in fixed camera package; see below)

Other operations require **explicit structured user input** (not model-invented paths/commands/coordinates). Submit to normal `/v1/plan` as a user message:

```text
connect {"kind":"terminal.run","params":{"argv":["git","status","--short"],"cwd":".","timeout":10}}
connect {"kind":"workspace.export","params":{"path":"report.pdf"}}
connect {"kind":"workspace.read","params":{"path":"src/main.py"}}
connect {"kind":"workspace.list","params":{"path":"src"}}
```

The bounded on-watch approval scope must fit 95 UTF-8 bytes including owner workspace name. For terminal commands this includes the exact argv array, relative cwd, timeout: no hidden changes or truncated parameters, no model-generated shell input. Very long commands and large/multiline edits require the visible local companion browser/editor, where the full parameters can be inspected. Native firmware is not a general-purpose text editor or terminal yet.

Approved tasks appear on the **existing** Tasks page, with real backend state and no fabricated percentage:

1. The gateway constructs an immutable owner proposal and exact SHA-256 digest. No device job exists at this stage.
2. Approve the exact proposal/digest on the watch. The paired companion receives *a pending job*, not execution permission.
3. In the local PC console type `pending` and inspect the exact request, executable, path or selected frame. Only if it is your intended operation enter `approve ID DIGEST`. `reject`, `stop` and `revoke` are available.
4. The gateway checks the authenticated peer result and exact proposal digest and invokes execute once only after independent **local** approval. On failure/unknown network result it does not repeat a side effect.
5. Review the real task result in Tasks. Terminal output is a verified JSON attachment with actual stdout, stderr, exit status/error and truncation flag; nonzero exits retain their output rather than claiming success. Explicit workspace export returns exact selected bytes, SHA-256 and name. The native screenshot preview is a 160×160 RGB565 tile derived from the actual approved screenshot, with original frame SHA-256/dimensions in metadata. Oversized screenshots are genuinely resized (not synthesized); the stored image is identified as scaled. Use original coordinates/frame ID for another separately approved action. The full-screen remote view and native coordinate input UI are still to be integrated; existing bounded JSON requests/companion browser allow explicit coordinates. Android swipe supported; no streaming remote video.

Binary export supports bounded explicit PDF/Office/code/image/text/CAD project document suffixes, maximum 8 MiB. Metadata only is examined before independent approval; a changed size/mtime/inode/device before/during the approved read fails closed. Workspace files are subject to the original safe-relative-path restrictions. No automatic scanning, no archive unpacking or execution, no arbitrary hidden file export; process working directory is **not** an OS sandbox. A malicious local process under the same OS account remains outside this protection model; use a trusted exclusive workspace and normal non-admin user.

### Optional owner-selected Android camera shutter

This is a camera-app action, not an undocumented Android camera launch or background recorder.
Enable it only by supplying the actual camera package you selected on your own device:

```text
--adb <owner-installed-adb> --serial <authorized-serial> --camera-package <your-actual-camera-package>
```

Pillow is required for the control-anchor check. The example contains placeholders, not a guessed
OPPO/Android package. Open the selected app yourself on the device. Request `手机相机截图`;
approve the exact request on the watch and the local operator console. The preview comes from a
real fresh screencap while the selected package and concrete resumed activity are verified before
and after capture. Inspect the shutter control in that frame.

Then submit an explicitly user-selected original frame coordinate (the values below are merely
field examples, **not** a valid real frame ID or recommended coordinates):

```text
connect {"kind":"android.camera_shutter","params":{"screenshot_id":"<actual-frame-id>","x":<original-x>,"y":<original-y>}}
```

Both approvals are required again. The companion rechecks the same configured package, exact
foreground activity, frame ID, source screen dimensions and the exact stable 40×40 pixel patch
around the selected control. The live camera viewfinder outside that patch may change. If the
control changed, was animated/translucent, its coordinates are too close to a screen edge, or
foreground identity is ambiguous, the action fails closed. It sends one fixed authorized ADB tap,
not an unrestricted key event or shell command, and never repeats it automatically. The returned
result proves only that the input was dispatched, **not** that Android stored a photo. Verify with
another approved screenshot. This is not yet the native Camera-app touchscreen UI integration or
a camera preview stream. The local companion browser also offers the explicitly enabled camera
target and its approved preview/tap.

Android package/foreground formats differ by OS version; the current resumed-activity parser
intentionally rejects ambiguous/unrecognized responses. Real OPPO/Android capture and storage
still need physical validation. Phone OS notification synchronization requires a genuine installed
Android notification-listener app and the owner's OS permission; this feature is not implemented.

## 4. New authenticated control routes

All new routes use the normal gateway bearer + matching `X-RIO-Session: <current epoch>`, no cross-origin access:

| Method | Route | Meaning |
|---|---|---|
| GET | `/v1/connect/status` | Short-lived paired capabilities, workspace label, expiry; no credentials |
| POST | `/v1/connect/proposals` | Exact explicit action as described below |
| POST | `/v1/connect/disconnect` | Revoke the paired session; body `{}` |
| POST | `/v1/proposals/{id}/decision` | Existing exact watch decision with `request_id,session_epoch,digest,decision` |
| GET | `/v1/snapshot` | Existing real task result states and verified attachment metadata |
| POST | `/v1/actions` | Existing targeted cancel, not global stop |
| GET | `/v1/tasks/{task_id}/attachments/{attachment_id}` | Exact task attachment, existing epoch check, SHA in response |
| GET | same with `/preview` | Native RGB565 screenshot preview (PNG only) |

Proposal body `{"request_id":"unique-id","session_epoch":123,"kind":"workspace.export","params":{"path":"report.pdf"}}`. Response is the existing proposal shape. The watch owner's decision is **not sufficient** to execute any new local device action.

For direct clicks/swipes the exact source screenshot frame ID, original coordinates and optional swipe duration must be supplied; frame identity, foreground and screen freshness are checked by the companion. Screenshot filenames are `screen-<frame_id>.png` and metadata includes original source dimensions. Window changes or expired screenshots reject rather than blind-click. A local approval does not guarantee the app operation succeeded; take a new explicit screenshot to confirm.

Owner-side revoke invalidates paired credentials, clears cached peer screenshots/exports and requests cancellation of nonterminal peer jobs. Gateway disconnect cancels pending Connect proposals and requests session revocation; if network fails, revocation is reported unconfirmed so the owner must revoke in the local console. Already verified and deliberately delivered results remain in the gateway's protected run directory. No other session can use the revoked peer token.

## 5. Validation evidence and limits

From repository root:

```sh
python -m unittest gateway.test_connect_v2 -v
python -m unittest discover -s companion/connect -p test_bridge.py -v
node --check companion/connect/web/connect.js
```

The new suite uses two actual HTTP services, each with its own auth and approval state. It covers actual subprocess stdout/stderr/nonzero exit, dual approval/no execution before approvals, exact replay, real binary PDF export bytes, text read/write, file-change rejection, fresh ADB screenshot fixture and native 51,200-byte RGB565 preview, stale input refusal, cancellation, session isolation, revoke, rejection of remote-only developer confirmations, cross-origin/epoch/size/identity checks, real loopback TLS certificate verification and modular install. A separate selected-camera fixture verifies both refusal on foreground change and the exact stable control patch during dynamic preview; changed patch rejects. The existing v1 bridge suite remains compatible.

**Unverified:** your actual Windows desktop/screen capture, your physical OPPO/ADB, real model provider, ESP32-S3 networking, flashing, I2S voice and physical touch/keys. No actual owner device or personal file was accessed in testing. No remote-controlled hardware was assumed or advertised as already tested.

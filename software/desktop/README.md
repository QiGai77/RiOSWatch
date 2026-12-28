# RiOS Desktop 路 Watch Lab

Native Windows x64 desktop shell based on the owner's 1440 脳 960 Watch Lab concept: dark glass navigation, interactive metal watch chassis, local gateway status, live task progress, independent approvals and experiment/live selector. The circular screen is the **same real 466 脳 466 LVGL framebuffer** and native pointer/crown events as the firmware; it is not HTML, a screenshot or a replica web simulator. Google Sans static Latin subsets are loaded privately, without system font changes (SIL OFL, see fonts/OFL.txt).

## Build
Fetch the pinned LVGL and JSON dependencies with `bash software/scripts/bootstrap_lvgl.sh` and `bash software/scripts/bootstrap_gateway_json.sh`. Configure with a Windows C++17 toolchain:
```powershell
cmake -S software/desktop -B build-desktop
cmake --build build-desktop --config Release
```
The CMake target copies the exact native asset pack and fonts alongside the executable. A portable deployment also needs the following folder layout beside RiOSDesktop.exe:
- `python/python.exe` (Python 3.12 Windows x64 embeddable distribution; include its stdlib and DLLs). Enable `import site`, add `site-packages` and `../software` in python312._pth. Install requirements-v3.txt for matching Windows x64 Python ABI into python/site-packages.
- `node/node.exe` (Node 24 x64), pinned Pi SDK dependencies from `software/gateway/pi_agent/package-lock.json` with npm ci.
- source `software/` runtime folders (gateway, services, companion, document preview, desktop, etc.), including `desktop/bridge_backend.py`.
- `rio_svg_assets.bin`, `GoogleSans-Regular.ttf`, `GoogleSans-Bold.ttf` and font license.

Do not commit the bundled Python/Node binaries, dependencies, credentials, or user data. The portable package is separate from source.

## Interactions
Click the real watch; scroll wheel = crown rotation; press crown on chassis or in the sensor bar = click; plus/minus = physical buttons; hold Space = talk gesture (microphone capture not implemented). Sidebar contextual pages expose the same native application/Agent/task state. The workspace can be selected while stopped. Mode change asks before stopping a session. Experiment uses deterministic Pi SDK fixture and simulated sensor values; Live uses owner-authorized workspace and configured model. No fabricated public latency, hardware telemetry or model availability is shown. Remote pairing and independent PC action approvals remain constrained to the native gateway/companion protocol.

## Secure remote access
Configure the generated local remote.json with an owner-controlled SSH relay, verified known_hosts file, dedicated key and TLS hostname. Only one authenticated HTTPS gateway port is reverse forwarded; the public endpoint is verified before it is presented as connected. The remote tunnel shares the local gateway session. The local PC companion still requires distinct exact-operation review. No unauthenticated local command service or public plaintext endpoint. Actual WAN requires the owner's relay, not provisioned automatically.

## Validation
`RiOSDesktop.exe --self-test <empty-output-directory>` exercises native watch, actual local gateway, the pinned Pi fixture, watch approval via real pointer event and verified hash output. It creates separate state, not the owner's live workspace. `python -m unittest desktop.test_bridge_backend -v` from software performs localhost gateway and bridge tests (install the test dependency asyncssh). Physical watch, external model accounts, microphone and real Internet relay remain unverified.

## Customizable workbench and ALLTEST

The dashboard is a native Win32/GDI+ shell with individual cards, not a static
watch mockup. **Customize cards** (or Ctrl+K) toggles the pairing, gateway,
devices, Agent, queue, approval, experimental controls, task progress, file
and operation-log cards. The bottom and right groups reflow, and selections
persist in an independent local layout file. A pending exact approval cannot
be hidden by a preference. Files are opened through the native attachment
controller, and operation log entries reflect observed session/task changes.

Mouse down/move/up are delivered to the original LVGL pointer; wheel and
chassis controls call the original crown and physical button handlers.
Battery, heart rate and GPS toggles are **experiment inputs** only. A connected
local gateway does not imply a connected physical watch or phone.

**ALLTEST** launches an isolated copy of the desktop, with an isolated SQLite
gateway and deterministic real Pi SDK fixture, no configured paid credentials.
It exercises launch/render of every native application using crown detents,
actual pointer controls, real synthetic sensor bindings, persistent dashboard
layout, actual planner 鈫?approval 鈫?task 鈫?attachment/preview, plus discovered
backend concurrency, exact approval, cancellation and local TLS bridge tests.
Individual test results and omissions are recorded in `alltest.txt` and
`alltest.json` with real native screenshots. The UI reports pass/fail/skip;
opening a route does not certify its external hardware/service.

For a portable deployment include `desktop/alltest_backend.py`,
`desktop/test_bridge_backend.py`, `gateway/test_pi_bridge.py`,
`gateway/test_agent_parallel_models.py` and `gateway/test_async_limits.py`.
The optional actual reverse SSH fixture requires asyncssh. The isolated native
test can be invoked directly with `RiOSDesktop.exe --all-test <empty-directory>`.
A WAN relay, external model account, physical microphone/sensors/calls and
Windows mini-app installation are explicitly reported unverified.

For the optional reverse-SSH test install the pinned `requirements-alltest.txt` into the portable Python runtime. Include `gateway/connectors/tests/test_registry.py` since the real Pi connector gate uses a local fake transport fixture rather than an external account. On Windows the SSH test restricts only its generated temporary key ACL, never the owner's SSH key.

## 中文模式 / Language

The native Windows shell defaults to Simplified Chinese; the 中/EN toggle switches the shell language and the shared LVGL presentation locale, retains Google Sans for Latin text with Microsoft YaHei UI for Chinese, and persists the choice alongside card visibility. It updates the watch reply-language preference without creating a new user profile or touching the current gateway session. Common native watch captions/home/chat/launcher and application controls have Chinese labels; untranslated specialized labels remain English. Commands, exact permission scope, model output, file and workspace names stay unmodified. The desktop locale is enabled only for the Windows target and does not change the current firmware default. The ALLTEST suite also verifies the bilingual toggle and native locale state.

The workstation starts maximized on the actual monitor work area, uses a uniform physical-pixel scale, expands the central workspace horizontally on wider displays, and recalculates native touch mapping on resize and DPI changes. For a separate interactive experiment without accessing an existing workspace, start `RiOSDesktop.exe --lab-dir <isolated-folder>`.

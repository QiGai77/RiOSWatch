# RiOS Desktop · Watch Lab

Native Windows x64 desktop shell based on the owner's 1440 × 960 Watch Lab concept: dark glass navigation, interactive metal watch chassis, local gateway status, live task progress, independent approvals and experiment/live selector. The circular screen is the **same real 466 × 466 LVGL framebuffer** and native pointer/crown events as the firmware; it is not HTML, a screenshot or a replica web simulator. Google Sans static Latin subsets are loaded privately, without system font changes (SIL OFL, see fonts/OFL.txt).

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

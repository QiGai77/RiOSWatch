# RiOS Watch — SVG-native functional integration

This update builds on the source SVG design kit and the existing RiOS native LVGL model/controller. It is not an HTML mockup. Design examples are not used as live measurements. The asset binary contains compressed reusable visual elements, not whole-screen interaction screenshots.

## Build and run (host)
The versioned `software/assets/svg_design/rio_svg_assets.bin` is the reusable native asset pack. Fetch the project's pinned LVGL and JSON dependencies as documented in its README.
```sh
cmake -S software -B build -DRIO_ENABLE_GATEWAY=ON -DRIO_ENABLE_MINI_APPS=OFF # verified host configuration; production default unchanged
cmake --build build --target rios_watch rios_svg_native_smoke
ctest --test-dir build -R 'svg_native_smoke|svg_live_flow|svg_functional_gateway' --output-on-failure
build/rios_watch --svg-assets software/assets/svg_design/rio_svg_assets.bin --gateway http://127.0.0.1:8765 --interactive
```
For document previews, use the existing gateway launcher that installs the document routes (`services/document_preview/launch_gateway.py` or Agent V2 with document support); enable only authorized file roots. Gateway token is configured locally, never included in this package.
Use `--settings path` to persist the desktop profile; the RTOS path uses CRC-protected daily settings through the existing NVS callback.

## Real behavior
- Home and task island: real task queue, scoped approvals, progress, pause/resume/cancel, authenticated result metadata, notifications, media, timers, workout, calls and device activities. Manual approval is still exact-scope/replay-protected.
- Native calculator, countdown/hourglass, multi-lap stopwatch, alarm, calendar agenda, weather/hourly/sun events, music, battery history, health, world clock, noise, level, workout route, phone status/control. Data unavailable rather than invented when inputs are missing.
- Agent settings: reported model/connectivity/latency, gateway memory metadata, usage counters, skills/connectors, schedules, quiet hours. Actual daily reminder and quiet-hour Save buttons write gateway-owned storage. Onboarding choices persist locally and synchronize to gateway. Account authorization, model credentials, advanced scope changes and unverified integrations remain on the gateway.
- Existing file explorer and preview engine stays native, including full-screen/zoom and local gateway rendered documents. Pairing/permissions must be completed through existing companion and gateway mechanisms. Actual external accounts and physical sensors are not simulated as real.

## MCU integration
The source compiles native LVGL code for the RTOS integration. The Waveshare BSP provides a read-only callback in `RioRtosConfig.svg_asset_read`, its context and exact `svg_asset_bytes` before `rio_rtos_start`. A missing or mismatched asset pack uses legacy native UI instead of a broken screen. The source expects a seekable file, SD or authorized flash partition. The ten fallback ring assets use lossless LZ4 blocks, decoded in PSRAM with bounded span checks; repeated glass images have single C++ inline definitions. Do not format or overwrite an existing storage partition; provision the pack through the board's verified storage path. The current Waveshare partition table has a nominal 8,192,000-byte storage partition, before filesystem overhead. No physical flash or hardware validation is performed by these tests. CI does not flash; physical board qualification remains pending.

## Evidence
`svg_functional_gateway.py` runs an isolated real localhost gateway and the actual 466×466 LVGL host with the SVG skin. A deterministic local planning fixture proposes a harmless SHA-256 report task; the existing real execution and document-preview paths perform the work. The test exercises actual touch approval, verified attachment digest and preview, reconnect, cancellation, local clock controls, restart persistence, profile sync and watch-created real SQLite reminders/quiet settings. A second gateway instance verifies that the personal data survives process restart. This is not a real external model call.

# Changelog

All notable changes to RiOS Watch are documented in this file.

## [0.3.0] - Unreleased

- Finish v2 requests through existing reserved receipts even if SQLite is transiently busy. Bind retries to the archived plan and exact prior outputs.
- Add offline doctor, demo, and 50-scenario acceptance commands, route and import checks, and virtual ADC/IMU regression on the native panel.
- Collect checksummed review evidence. This is an unreleased software candidate.

- Use the resolved Google Sans faces directly in document and mini-app labels and avoid linking five redundant Montserrat font tables.
- Fix OTA manifest NUL padding and validate the Python-generated wire format with the C++ policy fixture.
- Track linked program, OTA image, static RAM and UI pack sizes against the 0.2.0 build. Fail the target build on resource regressions beyond the reviewed limits.
- Include optional heap, stack and UI counters in the existing Waveshare self-test. Physical validation remains pending.
- Run target CI on LVGL configuration and product version changes.

## [0.2.0] - 2026-12-30

### Added
- **Waveshare Wi-Fi-only NTP/RTC clock sync (PR #8)**: `rio_waveshare_start()` now connects Wi-Fi and syncs SNTP to the onboard PCF85063A RTC when only Wi-Fi credentials are provisioned (`provision_waveshare.py --wifi-only`), without requiring full gateway credentials.
- **Architecture boundary gate (PR #10, #13)**: Added `software/gateway/test_module_boundaries.py` to enforce dual-import identity across all gateway modules, shared `/v1/*` route constants (`include/rio_gateway_routes.h`), and strict separation between native transport parsers and LVGL UI state.
- **Unified build manifest (PR #11)**: Shared `software/src/app-sources.txt` across CMake host builds and `target_manifest.py` ESP32-S3 builds.

### Changed
- **Full-stack modularization (PR #10–#13)**:
  - Split `gateway/rio_gateway.py`, `gateway/agent_planner.py`, `gateway/connect_v2.py`, and `gateway/phone_link.py` into focused modules (`http_utils.py`, `providers.py`, `http_server.py`, `approval_fsm.py`, `tool_executor.py`, `planner_async.py`, `pi_orchestrator.py`).
  - Organized watch C++ core into domain subdirectories (`src/app/events/`, `src/app/remote/`, `src/app/views/`, and `src/apps/`), and separated native gateway HTTP/snapshot/watch transport from UI ownership.
  - Archived legacy `device/esp32_gateway/` under `device/legacy/esp32_gateway/`.
- **Product documentation**: Aligned version `0.2.0` across firmware, gateway, companion, and web simulator, and added `CHANGELOG.md`, `SECURITY.md`, and `CONTRIBUTING.md`.

### Fixed
- **SPD2010 4-pixel X-axis alignment (PR #8)**: Added `align_logical_x()` and LVGL `INVALIDATE_AREA` rounding in the Waveshare 1.46 BSP with fail-closed alignment checks in `flush()`.
- **Sensor task stack headroom (PR #8)**: Increased `SENSOR_STACK` from `3072` to `6144` bytes in `rio_rtos_runtime.cpp` to accommodate NVS commits and I2C sensor/RTC reads.
- **Panel & Wi-Fi power management (PR #8)**: Added `esp_lcd_panel_disp_on_off()` on blank/wake transitions and enabled `WiFi.setSleep(true)` on ESP32 targets.
- **Gateway control priority (PR #13)**: Added `control_inflight` atomic guard in `rio_esp_gateway.cpp` so high-priority approval/stop requests are not preempted by auxiliary refreshes.

## [0.1.0] - 2026-12-27

### Added
- Initial Agent-first smartwatch prototype targeting Waveshare ESP32-S3-Touch-LCD-1.46 (412 × 412 IPS) with FreeRTOS and LVGL 9.4.
- Pi Durable 1.12.0 SDK integration, step-by-step SHA-256 proposal approvals, tiered-trust read-only allowlist, and deterministic local fast-path commands.
- Local resident speech pipeline (faster-whisper ASR + Piper TTS), 22 native LVGL watch apps, document preview service, read-only connectors (GitHub/Gmail/Calendar/Drive), and host + ESP32-S3 compile-only CI.

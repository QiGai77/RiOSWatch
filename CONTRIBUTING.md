# Contributing to RiOS Watch

Thank you for your interest in contributing to RiOS Watch!

## Prerequisites

- **Python 3.12** (`pip install -r software/requirements-v3.txt -r software/requirements-mcp.txt`)
- **Node.js ≥ 22.19** (`npm --prefix software/gateway/pi_agent ci --ignore-scripts`)
- **CMake, GCC/G++, Make, libcurl, OpenSSL dev headers** (for native LVGL and FreeRTOS host tests)
- **Arduino CLI 1.6.1 + ESP32 core 3.3.11** (optional, for ESP32-S3 compile-only verification)

## Verification Before Opening a PR

Run from `software/`:

```bash
# 1. Product version consistency
python tests/product_version.py

# 2. Architecture & module boundary checks
python -m unittest gateway/test_module_boundaries.py

# 3. Full host CI suite (Linux / WSL)
bash scripts/verify-ci.sh

# 4. FreeRTOS & Waveshare host suite (Linux / WSL)
bash device/rtos/test-host.sh
```

## Architecture & Engineering Rules

1. **Respect module boundaries** (enforced by `gateway/test_module_boundaries.py`):
   - Do not hardcode `"/v1/"` routes in C++ transport files (`native/rio_gateway_host.cpp`, `device/rtos/firmware/rio_esp_gateway.cpp`); use `include/rio_gateway_routes.h`.
   - Transport/parser modules (`native/rio_gateway_http.cpp`, `snapshot.cpp`, `watch.cpp`) must never call `rio_app_*()` or `lv_*()` directly.
   - Keep `gateway.<module>` and `<module>` dual-import identity intact.
2. **Preserve fail-closed invariants**: Never relax SHA-256 approval checks, JSON/HTTP framing validation, or touch/RTC sanity gates.
3. **Honest hardware claims**: Clearly distinguish host regression, compile-only target builds, and physical board measurements. Never fabricate sensor readings or battery percentages.
4. **Update `CHANGELOG.md`** under an `[Unreleased]` or versioned section when landing user-visible changes.

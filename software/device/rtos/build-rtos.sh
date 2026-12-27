#!/usr/bin/env bash
set -euo pipefail
self="$(cd "$(dirname "$0")" && pwd)"
root="$(cd "${1:-$self/../..}" && pwd)"
build="${2:-$root/build-rtos}"
lv="${RIO_LVGL_DIR:-$root/third_party/lvgl}"
args=()
if [[ -n "${ARDUINO_CLI_CONFIG:-}" ]]; then args+=(--arduino-config "$ARDUINO_CLI_CONFIG"); fi
exec "${PYTHON:-python3}" "$self/scripts/target_manifest.py" build "$root" "$build" \
  --lvgl "$lv" --arduino-cli "${ARDUINO_CLI:-arduino-cli}" --jobs "${RIO_JOBS:-6}" "${args[@]}"

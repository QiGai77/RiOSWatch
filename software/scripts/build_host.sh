#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
lvgl="$(bash "$root/scripts/bootstrap_lvgl.sh")"
build="${RIO_BUILD_DIR:-$root/build-host}"
if [[ -z "${RIO_BUILD_DIR:-}" && "$root" == /mnt/* ]] && grep -qi microsoft /proc/version 2>/dev/null; then
  root_hash="$(printf '%s' "$root" | sha256sum | cut -c1-12)"
  build="${XDG_CACHE_HOME:-$HOME/.cache}/rios-watch/build-$root_hash"
fi
cmake -S "$root" -B "$build" -DCMAKE_BUILD_TYPE=Release -DRIO_PLATFORM_ONLY="${RIO_PLATFORM_ONLY:-OFF}" -DRIO_LVGL_DIR="$lvgl" "$@"
cmake --build "$build" --parallel "${RIO_JOBS:-8}"
ctest --test-dir "$build" --output-on-failure
echo "Build: $build/rios_watch"

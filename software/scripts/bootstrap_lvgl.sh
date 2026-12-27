#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
pin=c016f72d4c125098287be5e83c0f1abed4706ee5
vendor="$root/third_party/lvgl"
path="${RIO_LVGL_DIR:-$vendor}"
# WSL mounted NTFS folder scans can take minutes; compile from an exact commit
# in the Linux-native cache instead. A local clone copies Git objects, not uncommitted files.
if [[ -z "${RIO_LVGL_DIR:-}" && "$root" == /mnt/* ]] && grep -qi microsoft /proc/version 2>/dev/null; then
  path="${XDG_CACHE_HOME:-$HOME/.cache}/rios-watch/lvgl-$pin"
fi
if [[ ! -d "$path/.git" ]]; then
  mkdir -p "$(dirname "$path")"
  if [[ "$path" != "$vendor" && -d "$vendor/.git" ]]; then
    test "$(git -C "$vendor" rev-parse HEAD)" = "$pin" || { echo "Vendor LVGL pin mismatch." >&2; exit 1; }
    git clone --no-hardlinks "$vendor" "$path"
  else
    git clone --depth 1 --branch v9.4.0 https://github.com/lvgl/lvgl.git "$path"
  fi
fi
test "$(git -C "$path" rev-parse HEAD)" = "$pin" || { echo "Wrong LVGL revision; do not silently overwrite checkout." >&2; exit 1; }
git -c core.autocrlf=true -c core.filemode=false -C "$path" diff --quiet && git -c core.autocrlf=true -c core.filemode=false -C "$path" diff --cached --quiet || { echo "LVGL source modified." >&2; exit 1; }
echo "LVGL v9.4.0 $pin verified ($path)" >&2
printf '%s\n' "$path"

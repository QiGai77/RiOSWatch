#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
path="${RIO_JSON_DIR:-$root/third_party/json}"
pin=9cca280a4d0ccf0c08f47a99aa71d1b0e52f8d03
if [[ ! -d "$path/.git" ]]; then
  mkdir -p "$(dirname "$path")"
  git clone --depth 1 --branch v3.11.3 https://github.com/nlohmann/json.git "$path"
fi
test "$(git -C "$path" rev-parse HEAD)" = "$pin" || { echo "JSON pinned checkout mismatch" >&2; exit 1; }
git -C "$path" diff --quiet && git -C "$path" diff --cached --quiet || { echo "JSON checkout modified" >&2; exit 1; }
printf '%s\n' "$path"

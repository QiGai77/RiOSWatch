#!/usr/bin/env bash
set -euo pipefail
app="$1"
dir="$(mktemp -d)"
trap 'rm -f -- "$dir/settings" "$dir/invalid" "$dir/expected"; rmdir -- "$dir"' EXIT
file="$dir/settings"
# No persistence by default; explicit test path only.
printf '%s\n' 'assert-clock-valid 1' 'dispatch DETAIL 7' 'dispatch VOLUME_UP' 'dispatch APP_ACTION 458753' 'assert-volume 60' 'assert-muted 1' 'dispatch DETAIL 3' 'dispatch APP_ACTION 196611' 'dispatch APP_ACTION 196609' 'assert-alarm-minutes 425' 'assert-alarm-enabled 1' 'quit' | "$app" --interactive --settings "$file"
test -f "$file"
# A second fresh process must restore settings (not just reuse RAM).
printf '%s\n' 'assert-clock-valid 1' 'assert-volume 60' 'assert-muted 1' 'assert-alarm-minutes 425' 'assert-alarm-enabled 1' 'quit' | "$app" --interactive --settings "$file"
# All twelve combinations must persist through a fresh process.
for light in 0 1; do
  for accent in 0 1 2 3 4 5; do
    printf '%s\n' 'dispatch DETAIL 7' "tap $((147+166*light)) 145" "tap $((83+60*accent)) 249" quit | "$app" --interactive --settings "$file"
    grep -qx "appearance $((light+2*accent))" "$file"
    printf '%s\n' 'assert-volume 60'  'assert-muted 1' "assert-appearance $((light+2*accent))" quit | "$app" --interactive --settings "$file"
    grep -qx "appearance $((light+2*accent))" "$file"
  done
done
# Reject corrupt file without overwriting it.
printf 'invalid data\n' > "$dir/invalid"; cp "$dir/invalid" "$dir/expected"
if printf '%s\n' 'quit' | "$app" --interactive --settings "$dir/invalid"; then exit 1; fi
cmp "$dir/invalid" "$dir/expected"
echo 'PASS atomic settings restart and corrupt-file preservation'

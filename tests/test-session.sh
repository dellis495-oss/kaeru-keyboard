#!/bin/sh
# SPDX-FileCopyrightText: 2026 ReapinOnline <reaper@reapingonline.org>
# SPDX-License-Identifier: GPL-3.0-only
# The wrapper must hand over to another keyboard after 3 quick crashes, and only then.
set -eu
session=$1
dir=$(mktemp -d)
trap 'rm -rf "$dir"' EXIT
fail() { echo "FAIL: $1" >&2; exit 1; }

printf '#!/bin/sh\necho run >> %s/runs\nexit "$(cat %s/status)"\n' "$dir" "$dir" > "$dir/keyboard"
printf '#!/bin/sh\necho fallback >> %s/runs\n' "$dir" > "$dir/other"
chmod +x "$dir/keyboard" "$dir/other"
export KAERU_KEYBOARD="$dir/keyboard" KAERU_KEYBOARD_FALLBACKS="/nonexistent $dir/other"
runs() { tr '\n' ' ' < "$dir/runs"; }

echo 139 > "$dir/status"; : > "$dir/runs"
"$session" 2>/dev/null
[ "$(runs)" = "run run run fallback " ] || fail "3 crashes gave: $(runs)"

echo 0 > "$dir/status"; : > "$dir/runs"
"$session" 2>/dev/null
[ "$(runs)" = "run " ] || fail "a normal stop gave: $(runs)"

echo 1 > "$dir/status"; : > "$dir/runs"
"$session" 2>/dev/null
[ "$(runs)" = "run fallback " ] || fail "a failed start gave: $(runs)"

printf '#!/bin/sh\necho run >> %s/runs\nexec sleep 30\n' "$dir" > "$dir/keyboard"; : > "$dir/runs"
"$session" & pid=$!
sleep 0.5
kill "$pid"
wait "$pid" || fail "stopping gave status $?"
[ "$(runs)" = "run " ] || fail "stopping gave: $(runs)"
echo "session wrapper OK"

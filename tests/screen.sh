#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 ReapinOnline <reaper@reapingonline.org>
# SPDX-License-Identifier: GPL-3.0-only
# Runs a command inside phoc, Phosh's compositor, on an invisible phone-sized screen.
# Usage (inside the development root): tests/screen.sh COMMAND...
set -euo pipefail
export XDG_RUNTIME_DIR=${XDG_RUNTIME_DIR:-/tmp/run} HOME=${HOME_FOR_TEST:-/tmp/home}
mkdir -p "$XDG_RUNTIME_DIR" "$HOME"; chmod 700 "$XDG_RUNTIME_DIR"
export WLR_BACKENDS=headless WLR_RENDERER=pixman WLR_LIBINPUT_NO_DEVICES=1 GDK_BACKEND=wayland GSETTINGS_BACKEND=memory
export GTK_A11Y=none NO_AT_BRIDGE=1 LIBGL_ALWAYS_SOFTWARE=1
cat > "$XDG_RUNTIME_DIR/phoc.ini" <<'INI'
[core]
xwayland=false
[output:HEADLESS-1]
mode = 480x1040
scale = 1
INI
status=$XDG_RUNTIME_DIR/status
rm -f "$status"
# phoc starts one program without a shell, so give it a script that also keeps the exit status.
{ printf '#!/bin/bash\n'; printf '%q ' "$@"; printf '\necho $? > %q\n' "$status"; } > "$XDG_RUNTIME_DIR/session"
chmod +x "$XDG_RUNTIME_DIR/session"
dbus-run-session -- phoc -C "$XDG_RUNTIME_DIR/phoc.ini" -E "$XDG_RUNTIME_DIR/session" 2>&1 | tee "$XDG_RUNTIME_DIR/phoc.log" || true
[[ -s $status ]] || { echo "The test session did not finish" >&2; exit 1; }
exit "$(cat "$status")"

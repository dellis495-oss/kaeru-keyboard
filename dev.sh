#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 ReapinOnline <reaper@reapingonline.org>
# SPDX-License-Identifier: GPL-3.0-only
# Run a command inside the separate Kali development root, with this folder mounted at /src.
# Rootless: nothing on the host or in the main Kali install changes.
set -euo pipefail
SRC=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
ROOT=${KK_DEV_ROOT:-$HOME/ryu/kaeru-keyboard-dev/root}
[[ -d $ROOT/usr ]] || { echo "No development root at $ROOT" >&2; exit 1; }
export SRC ROOT
exec unshare --map-root-user --map-auto --mount --pid --fork --kill-child bash -euc '
    mkdir -p "$ROOT/src"
    mount --bind "$SRC" "$ROOT/src"
    mount -t proc proc "$ROOT/proc"
    mount -t tmpfs tmpfs "$ROOT/tmp"
    mount -t tmpfs -o mode=755 tmpfs "$ROOT/dev"
    for n in null zero random urandom full tty; do : > "$ROOT/dev/$n"; mount --bind "/dev/$n" "$ROOT/dev/$n"; done
    mkdir -p "$ROOT/dev/shm" "$ROOT/dev/pts"; ln -s /proc/self/fd "$ROOT/dev/fd"
    mount -t devpts -o newinstance,ptmxmode=0666 devpts "$ROOT/dev/pts"
    ln -s pts/ptmx "$ROOT/dev/ptmx"
    cp -L /etc/resolv.conf "$ROOT/etc/resolv.conf"
    exec chroot "$ROOT" /usr/bin/env -i HOME=/root TERM=dumb LANG=C.UTF-8 PATH=/usr/sbin:/usr/bin:/sbin:/bin \
        bash -c "cd /src && exec \"\$@\"" -- "$@"
' -- "$@"

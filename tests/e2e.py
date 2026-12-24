#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 ReapinOnline <reaper@reapingonline.org>
# SPDX-License-Identifier: GPL-3.0-only
"""Taps the real keyboard inside phoc and checks what real apps receive.
Run through tests/screen.sh. Pictures of each step land in build/shots."""
import json
import os
import subprocess
import sys
import tempfile
import time
from pathlib import Path

SRC = Path(__file__).resolve().parent.parent
BUILD = SRC / "build"
SHOTS = BUILD / "shots"
SHOTS.mkdir(parents=True, exist_ok=True)
TMP = Path(tempfile.mkdtemp())
os.environ["KAERU_KEYBOARD_WORDS"] = str(SRC / "data/words.tsv")
os.environ["XDG_CONFIG_HOME"] = str(TMP / "config")
os.environ["GSETTINGS_BACKEND"] = "keyfile"
(TMP / "config/glib-2.0/settings").mkdir(parents=True, exist_ok=True)
(TMP / "config/glib-2.0/settings/keyfile").write_text(
    "[org/gnome/desktop/a11y/applications]\nscreen-keyboard-enabled=true\n"
)

# Key centres on FroggerPro's real 420x933 logical screen (PAD_X=8, PAD_BOTTOM=10, inner=404).
U = 404 / 10
ROWS = [("1234567890", 8 + 0.5 * U, 693), ("qwertyuiop", 8 + 0.5 * U, 741),
        ("asdfghjkl", 8 + 1.0 * U, 793), ("zxcvbnm", 8 + 2.0 * U, 845)]
KEYS = {c: (round(x + U * i), y) for chars, x, y in ROWS for i, c in enumerate(chars)}
KEYS |= {"shift": (38, 845), "back": (382, 845), "sym": (38, 897), ",": (89, 897), " ": (210, 897),
         ".": (331, 897), "enter": (382, 897)}
TERM = {name: (round(8 + (i + 0.5) * 404 / 12), 651) for i, name in enumerate(
    ["ctrl", "alt", "esc", "tab", "left", "down", "up", "right", "|", "~", "/", "-"])}
failures = []


def spawn(*cmd, log=None, **kw):
    out = open(TMP / log, "w") if log else subprocess.DEVNULL
    return subprocess.Popen([str(c) for c in cmd], stdout=out, stderr=subprocess.STDOUT, **kw)


finger = subprocess.Popen([BUILD / "finger"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)


def do(line):
    finger.stdin.write(line + "\n")
    finger.stdin.flush()
    assert finger.stdout.readline() == "ok\n", "the pretend finger stopped"


def tap(*names):
    for name in names:
        do("tap %d %d" % {**TERM, **KEYS}[name] if isinstance(name, str) else "tap %d %d" % name)


def hold(name, ms=520):
    do("hold %d %d %d" % (*{**TERM, **KEYS}[name], ms))


def shot(name):
    subprocess.run(["grim", SHOTS / f"{name}.png"], check=True)


def visible():
    r = subprocess.run(["gdbus", "call", "--session", "--dest", "sm.puri.OSK0", "--object-path", "/sm/puri/OSK0", "--method",
                        "org.freedesktop.DBus.Properties.Get", "sm.puri.OSK0", "Visible"], capture_output=True, text=True)
    return "true" in r.stdout


def set_visible(on):
    subprocess.run(["gdbus", "call", "--session", "--dest", "sm.puri.OSK0", "--object-path", "/sm/puri/OSK0", "--method",
                    "sm.puri.OSK0.SetVisible", "true" if on else "false"], check=True, stdout=subprocess.DEVNULL)


def wait(what, seconds=4):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        if what():
            return True
        time.sleep(0.05)
    return False


def check(name, got, expected, seconds=2):
    ok = wait(lambda: got() == expected, seconds)
    print(("ok   " if ok else "FAIL ") + name + ("" if ok else f": got {got()!r}, expected {expected!r}"), flush=True)
    if not ok:
        failures.append(name)
        shot("fail-" + name.replace(" ", "-"))


state = TMP / "field.json"


def field(key):
    try:
        return json.loads(state.read_text())[key]
    except (OSError, ValueError):
        return None


def clear():
    tap((243, 612))
    time.sleep(0.15)
    tap((45, 654), (75, 825), (243, 612))
    wait(lambda: field("text") == "")
    time.sleep(0.15)


def test_field():
    app = spawn(sys.executable, SRC / "tests/field.py", state, log="field.log")
    check("opens for a text box", visible, True, 6)
    time.sleep(0.3)
    shot("letters")
    tap("h", "i")
    check("types, with a capital first", lambda: field("text"), "Hi")
    tap(" ", "t", "e", "h")
    time.sleep(0.2)
    shot("suggestions")
    tap((75, 651))
    check("takes a suggestion", lambda: field("text"), "Hi the ")
    tap(".")
    check("no space before a full stop", lambda: field("text"), "Hi the.")
    tap("back", "back")
    check("backspace", lambda: field("text"), "Hi th")
    hold("back", 900)
    check("backspace repeats", lambda: field("text"), "")
    tap("shift", "shift", "a", "b", "shift", "c")
    check("caps lock", lambda: field("text"), "ABc")
    clear()
    tap("p", "0", "sym", "1", "sym")
    check("symbols page and far-right keys", lambda: field("text"), "P01")
    clear()
    do("hold %d %d 450" % KEYS["e"])
    check("long press gives an accent", lambda: field("text"), "É")
    tap("a", "b")
    do("drag 210 897 170 897")
    tap("x")
    check("sliding on space moves the cursor", lambda: field("text")[-1:] == "b" and "x" in field("text"), True)
    clear()
    # Clip panel: copy, then paste from the history
    tap("o", "k", "enter", "y")
    tap((243, 612))
    time.sleep(0.15)
    tap((45, 654), (178, 654))
    time.sleep(0.2)
    tap((210, 100))
    time.sleep(0.3)
    tap((106, 612))
    time.sleep(0.4)
    shot("clip")
    tap((150, 739))
    check("pastes from Clip", lambda: field("text"), "Ok\nyOk\ny")
    for x, name in ((149, "cmd"), (196, "tools"), (243, "edit"), (396, "settings")):
        tap((x, 612))
        time.sleep(0.4)
        shot(name)
    tap((396, 612))
    clear()
    hold(",")
    time.sleep(0.6)
    shot("emoji")
    tap((36, 740))
    check("emoji", lambda: len(field("text")) > 0 and ord(field("text")[0]) > 0x1f000, True)
    hold_shot("popup")
    # Password box
    tap((210, 150))
    time.sleep(0.4)
    tap("s", "e", "c")
    check("password box, no capital", lambda: field("password"), "sec")
    shot("password")
    # Nothing to type into
    tap((210, 210))
    check("closes without a text box", visible, False)
    app.terminate()
    app.wait()


def hold_shot(name):
    finger.stdin.write("hold %d %d 700\n" % KEYS["o"])
    finger.stdin.flush()
    time.sleep(0.55)
    shot(name)
    finger.stdout.readline()


def test_terminal():
    log = TMP / "typed"
    app = spawn("foot", "-e", "sh", "-c", f"stty raw -echo; exec cat > {log}", log="foot.log")
    check("opens for a terminal", visible, True, 6)
    time.sleep(0.4)
    shot("terminal")

    def typed():
        return log.read_bytes() if log.exists() else b""

    tap("l", "s", " ", "-", "a", "|", "enter")
    check("types in a terminal", typed, b"ls -a|\r")
    tap("esc", "tab", "up")
    check("Esc, Tab and arrows", typed, b"ls -a|\r\x1b\t\x1b[A")
    tap("ctrl", "c")
    check("Ctrl then C", typed, b"ls -a|\r\x1b\t\x1b[A\x03")
    tap("alt", "b", "b")
    check("Alt lasts one key", typed, b"ls -a|\r\x1b\t\x1b[A\x03\x1bbb")
    tap("ctrl", "ctrl", "a", "d", "ctrl", "x")
    check("double tap locks Ctrl", typed, b"ls -a|\r\x1b\t\x1b[A\x03\x1bbb\x01\x04x")
    hold("|")
    check("long press on the terminal row", typed, b"ls -a|\r\x1b\t\x1b[A\x03\x1bbb\x01\x04x&")
    app.terminate()
    app.wait()


keyboard = spawn(BUILD / "kaeru-keyboard", log="keyboard.log")
try:
    assert wait(lambda: subprocess.run(["gdbus", "wait", "--session", "--timeout", "3", "sm.puri.OSK0"]).returncode == 0)
    time.sleep(0.5)
    check("starts hidden", visible, False)
    test_field()
    test_terminal()
    set_visible(True)
    check("Phosh can open it", visible, True)
    set_visible(False)
    check("Phosh can close it", visible, False)
    keyboard.terminate()
    check("stops cleanly", keyboard.poll, 0)
finally:
    finger.kill()
    keyboard.kill()
    print((TMP / "keyboard.log").read_text())
sys.exit(1 if failures else 0)

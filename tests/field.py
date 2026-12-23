#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 ReapinOnline <reaper@reapingonline.org>
# SPDX-License-Identifier: GPL-3.0-only
"""Test app: a text box, a password box and a button, one below the other.
Writes what they hold to the file given as the first argument after every change."""
import json
import os
import sys

import gi
gi.require_version("Gtk", "3.0")
from gi.repository import Gtk, GLib  # noqa: E402

GLib.set_prgname("kaeru.test.Field")
out = sys.argv[1]
window = Gtk.Window(title="Field")
window.set_decorated(False)
box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL)
view, password, button = Gtk.TextView(), Gtk.Entry(), Gtk.Button(label="No text here")
view.set_size_request(-1, 120)
password.set_visibility(False)
password.set_input_purpose(Gtk.InputPurpose.PASSWORD)
password.set_size_request(-1, 60)
button.set_size_request(-1, 60)


def save(*_):
    b = view.get_buffer()
    with open(out + ".new", "w") as f:
        json.dump({"text": b.get_text(*b.get_bounds(), True), "password": password.get_text()}, f)
    os.replace(out + ".new", out)


view.get_buffer().connect("changed", save)
password.connect("changed", save)
for w in (view, password, button):
    box.add(w)
window.add(box)
window.connect("destroy", Gtk.main_quit)
window.maximize()
window.show_all()
view.grab_focus()
save()
Gtk.main()

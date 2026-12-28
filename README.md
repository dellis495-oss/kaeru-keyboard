# KaeruKeyboard

An on-screen keyboard for Linux phones, made for people who use a terminal. It runs on Phosh and
other Wayland desktops with layer-shell, and has basic support for KWin (Plasma Mobile).

* Terminal row with Esc, Tab, Ctrl, Alt and arrow keys
* Word suggestions that work offline (English)
* Clipboard, command snippets, text tools and editing panels
* Falls back to another installed keyboard if it cannot start or keeps crashing

It makes no network connections.

## Build

    meson setup build --prefix=/usr
    meson compile -C build
    meson test -C build
    sudo meson install -C build

Needs GLib 2.80, GTK 3.24, gtk-layer-shell, xkbcommon and wayland. libfeedback (vibration) is optional.
The `phosh` test also needs phoc, python3-gi and dbus.

## Use it on Phosh

Phosh starts the keyboard behind the `Phosh-OSK` alternative. The Debian package registers it:

    sudo update-alternatives --config Phosh-OSK

Log out and in again after changing it.

## Licence

GPL-3.0-only; parts are GPL-3.0-or-later and follow Stevia by Guido Günther (Purism). The files in
`protocols/` have their own licences (permissive, except KDE's window protocol: LGPL-2.1-or-later). `data/words.tsv` is made with `data/make-words.py`
from the English dictionary of AOSP LatinIME (Apache-2.0).

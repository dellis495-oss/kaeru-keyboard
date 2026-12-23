#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 ReapinOnline <reaper@reapingonline.org>
# SPDX-License-Identifier: GPL-3.0-only
"""Turn KaeruKeyboard's main_en.dict (AOSP binary dictionary v2.02) into words.tsv.

Each line is word <TAB> frequency (1-255), sorted by lower-cased word, then word, as bytes,
so the keyboard can binary-search it. Entries flagged offensive or not-a-word are dropped.
"""
import struct
import sys
from pathlib import Path

MAGIC = 0x9BC13AFE


def read(data):
    magic, version, _flags, header = struct.unpack_from(">IHHI", data)
    if magic != MAGIC or version not in (2, 201, 202):
        raise SystemExit(f"Unsupported dictionary: magic {magic:#x} version {version}")
    body = data[header:]

    def char(pos):
        b = body[pos]
        if b == 0x1F:
            return None, pos + 1
        if b < 0x20:
            return chr(b << 16 | body[pos + 1] << 8 | body[pos + 2]), pos + 3
        return chr(b), pos + 1

    words = {}
    stack = [(0, "")]
    while stack:
        pos, prefix = stack.pop()
        count = body[pos]
        pos += 1
        if count & 0x80:
            count = (count & 0x7F) << 8 | body[pos]
            pos += 1
        for _ in range(count):
            flags = body[pos]
            pos += 1
            if flags & 0x20:
                text = ""
                while True:
                    c, pos = char(pos)
                    if c is None:
                        break
                    text += c
            else:
                text, pos = char(pos)
            word = prefix + text
            terminal = flags & 0x10
            if terminal:
                freq = body[pos]
                pos += 1
                if freq and not flags & 0x03 and not any(c.isspace() for c in word):
                    words[word] = freq
            size = flags >> 6
            if size:
                stack.append((pos + int.from_bytes(body[pos:pos + size], "big"), word))
                pos += size
            if terminal and flags & 0x08:  # shortcuts
                pos += int.from_bytes(body[pos:pos + 2], "big")
            if terminal and flags & 0x04:  # next words, unused
                while True:
                    attr = body[pos]
                    pos += 1 + (attr >> 4 & 3)
                    if not attr & 0x80:
                        break
    return words


def main():
    source, dest = map(Path, sys.argv[1:3])
    words = read(source.read_bytes())
    order = sorted(words, key=lambda w: (w.lower().encode(), w.encode()))
    dest.write_text("".join(f"{w}\t{words[w]}\n" for w in order), encoding="utf-8")
    print(f"{len(order)} words")


if __name__ == "__main__":
    main()

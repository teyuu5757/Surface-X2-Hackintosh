#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""27.3-0.7.4. The file for the kernel's last words on the start partition (drivers/storage/LastWords.h):

  last_words.py make FILE     the file as it is installed, LASTWORD.LOG. It has to be the first one on the volume, which then has it in one piece
  last_words.py read IMAGE    what the kernel said last, from the partition (/dev/rdiskNsM, as root) or its image. --all: also what was there before
                              the crash. Ends with 1 if there is nothing"""
from pathlib import Path
import struct
import sys

PAGE, PAGES, LOOK = 4096, 128, 2048
MARK = b"SURFACE LASTWORD"
NAME = "LASTWORD.LOG"
HEAD = struct.Struct("<16sIIIIIIQ24s")


def content():
    return b"".join((MARK + struct.pack("<I", n)).ljust(PAGE, b"\0") for n in range(PAGES + 1))


def find(data):
    """Where the first page is in the beginning of a partition, or None."""
    return next((at for at in range(0, min(len(data), LOOK * PAGE), PAGE) if data[at:at + 20] == MARK + bytes(4)), None)


def words(stream):
    """(facts, text) of a partition. The text begins with a whole line."""
    data = stream.read((LOOK + PAGES + 1) * PAGE)
    at = find(data)
    if at is None:
        raise ValueError("there is no file for the last words at the beginning of this partition")
    _, _, state, times, position, cap, kind, ms, version = HEAD.unpack_from(data, at)
    if state != 2:
        return None, ""
    ring = data[at + PAGE:at + (PAGES + 1) * PAGE]
    if cap != len(ring) or len(ring) != PAGES * PAGE:
        raise ValueError("the record is not whole")
    text = ring[:position] if position <= cap else ring[position % cap:] + ring[:position % cap]
    text = text.replace(b"\0", b"").decode("utf-8", "replace").replace("\r", "")
    if position > cap:
        text = text[text.find("\n") + 1:]
    return dict(version=version.rstrip(b"\0").decode("ascii", "replace"), times=times, kind=kind, seconds=ms / 1000), text


if __name__ == "__main__":
    if sys.argv[1:2] == ["make"]:
        Path(sys.argv[2]).write_bytes(content())
    else:
        with open(sys.argv[2], "rb") as f:
            facts, text = words(f)
        if not facts:
            sys.exit("nothing: the kernel has not crashed since this start partition was written")
        print(facts)
        lines = text.split("\n")
        first = next((i for i, line in enumerate(lines) if "panic(" in line), max(0, len(lines) - 80))
        print("\n".join(lines if "--all" in sys.argv else lines[max(0, first - 25):]))

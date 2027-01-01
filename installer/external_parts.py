#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""27.3-0.1.6. Puts what the internal disk gets behind the last partition of the external one, for installer/internal/install.c to copy.

  external_parts.py sums FOLDER               first: what the three parts are
  external_parts.py DISK FOLDER [--write]     DISK: a file that is a whole disk, or /dev/diskN with nothing of it mounted (needs root)

FOLDER has boot.img (scripts/release/own.sh), internal.img (internal_image.py), tools.img (a small FAT32 volume for Windows) and gets sums.
The partitions that are there keep their places and their entries in the table to the byte; ours of an earlier time are replaced. What is
new is written first, read back and compared; then the second table, then the first. Pieces of zeros are not written (sums says which).
Which disk it is, and that there is a backup of its tables, is for the caller to see to."""
import hashlib
import io
import os
from pathlib import Path
import stat
import struct
import sys
import time
import zlib
from concurrent.futures import ThreadPoolExecutor

sys.path.insert(0, str(Path(__file__).resolve().parent))
import disk_layout as layout
import internal_image as image

WINDOWS = image.layout.UUID("EBD0A0A2-B9E5-4433-87C0-68B6B72699C7")
TOOLS = "Surface X2 tools"
PIECE = 4 << 20
ALIGN = 2048


def open_whole(path):
    """A disk is taken for a moment after somebody else had it."""
    if stat.S_ISREG(os.stat(path).st_mode):
        return open(path, "r+b", buffering=0)
    raw = str(path).replace("/dev/disk", "/dev/rdisk")
    for i in range(40):
        try:
            return open(raw, "r+b", buffering=0)
        except OSError:
            if i == 39:
                raise
            time.sleep(0.5)


def get(stream, at, size):
    stream.seek(at)
    data = b""
    while len(data) < size:
        more = stream.read(size - len(data))
        if not more:
            raise OSError("the disk ends too early")
        data += more
    return data


def put(stream, at, data):
    stream.seek(at)
    done = 0
    while done < len(data):
        done += stream.write(data[done:])


def sectors_of(path):
    if stat.S_ISREG(os.stat(path).st_mode):
        return os.stat(path).st_size // 512
    return image.plist("diskutil", "info", "-plist", str(path))["TotalSize"] // 512


def table(stream, sectors):
    """The rows of the primary table, and the disk's own number. Both copies have to say the same."""
    first, last = get(stream, 0, 34 * 512), get(stream, (sectors - 33) * 512, 33 * 512)
    layout.read(io.BytesIO(first), sectors)
    other = bytearray(last[-512:][:92])
    crc = struct.unpack_from("<I", other, 16)[0]
    other[16:20] = bytes(4)
    if (first[1024:] != last[:-512] or other[:8] != b"EFI PART" or zlib.crc32(other) != crc or
            struct.unpack_from("<QQ", other, 24) != (sectors - 1, 1) or first[512 + 40:512 + 72] != bytes(other[40:72])):
        raise ValueError("the two tables of partitions differ")
    return first, last, [first[1024 + 128 * i:1152 + 128 * i] for i in range(128)]


def place(rows, sectors, sizes):
    """Our rows behind all others: (rows, name -> first sector). SIZES: name -> (type, sectors)."""
    kept = [r for r in rows if any(r) and kind_of(r) != layout.PAYLOAD and not (kind_of(r) == WINDOWS and label(r) == TOOLS)]
    if not kept or [i for i, r in enumerate(rows) if r in kept] != list(range(len(kept))):
        raise ValueError("the partitions that stay are not the first ones")
    at = (max(struct.unpack_from("<Q", r, 40)[0] for r in kept) + ALIGN) // ALIGN * ALIGN
    where = {}
    for name, (kind, size) in sizes.items():
        kept.append(layout.entry(kind, at, at + size - 1, name))
        where[name] = at
        at = (at + size + ALIGN - 1) // ALIGN * ALIGN
    if at > sectors - 34:
        raise ValueError("not enough room on the external disk")
    return kept, where


def kind_of(row):
    return layout.UUID(bytes_le=bytes(row[:16]))


def label(row):
    return bytes(row[56:128]).decode("utf-16-le").split("\0")[0]


def parts_of(folder):
    """name in the table -> (file, where in it, bytes, kind)"""
    boot, whole, tools = (folder / n for n in ("boot.img", "internal.img", "tools.img"))
    with open(whole, "rb") as f:
        inner = {p[5]: p for p in layout.read(f)}
    parts = {}
    for name, _, mib in layout.OWN:
        title = layout.payload_name(name)
        size = mib * layout.MIB
        if name == "boot" and os.stat(boot).st_size != size:
            raise ValueError("boot.img has another size")
        parts[title] = (boot, 0, size, layout.PAYLOAD) if name == "boot" else (whole, inner[title][3] * 512, size, layout.PAYLOAD)
    parts[TOOLS] = tools, 0, os.stat(tools).st_size, WINDOWS
    return parts


def sums(folder):
    def line(item):
        title, (file, at, size, _) = item
        with open(file, "rb") as f:
            return image.describe(title.split()[-1], f, at, size)

    ours = [item for item in parts_of(folder).items() if item[0] != TOOLS]
    with ThreadPoolExecutor(3) as pool:
        (folder / "sums").write_text("".join(pool.map(line, ours)))
    print("PASS", folder / "sums", flush=True)


def make(disk, folder, write):
    parts = parts_of(folder)
    maps = {layout.payload_name(line.split()[0]): line.split()[3] for line in (folder / "sums").read_text().splitlines()}
    if any(os.stat(file).st_mtime > os.stat(folder / "sums").st_mtime for title, (file, *_) in parts.items() if title != TOOLS):
        raise ValueError("sums is older than what it is about")

    def pieces(title):
        """(where in the part, bytes) of the pieces that are brought."""
        size = parts[title][2]
        for i in range((size + PIECE - 1) // PIECE):
            if title == TOOLS or int(maps[title][i // 4], 16) >> (3 - i % 4) & 1:
                yield i * PIECE, min(PIECE, size - i * PIECE)

    sectors = sectors_of(disk)
    with open_whole(disk) as f:
        first, last, rows = table(f, sectors)
        kept, where = place(rows, sectors, {t: (kind, size // 512) for t, (_, _, size, kind) in parts.items()})
        before = len(kept) - len(parts)
        for title, at in where.items():
            print(f"{title}: from sector {at}, {parts[title][2] >> 20} MiB", flush=True)
        if not write:
            return print("Nothing was written.", flush=True)
        begin, moved = time.monotonic(), 0
        for title, (file, at, _, _) in parts.items():
            with open(file, "rb", buffering=0) as g:
                for off, n in pieces(title):
                    put(f, where[title] * 512 + off, get(g, at + off, n))
                    moved += n
                    if not moved // PIECE % 1024:
                        print(f"  {moved >> 30} GiB written, {moved / 1e6 / (time.monotonic() - begin):.0f} MB/s", flush=True)
        print(f"written: {moved >> 20} MiB in {time.monotonic() - begin:.0f} s; now it is read back", flush=True)
        for title, (file, at, _, _) in parts.items():
            with open(file, "rb", buffering=0) as g:
                for off, n in pieces(title):
                    if get(f, where[title] * 512 + off, n) != get(g, at + off, n):
                        raise ValueError(f"what was read back differs: {title}, byte {off}")
        # Nothing has pointed to it so far. The first bytes, up to the table, and the disk's number stay.
        disk_id = layout.UUID(bytes_le=first[512 + 56:512 + 72])
        head, tail = layout.tables(kept, sectors, disk_id)
        head = first[:512] + head[512:]
        if head[1024:1024 + 128 * before] != first[1024:1024 + 128 * before] or head[512 + 24:512 + 72] != first[512 + 24:512 + 72]:
            raise ValueError("the partitions that are there would change")
        put(f, (sectors - 33) * 512, tail)
        put(f, 0, head)
        if get(f, 0, 34 * 512) != head or get(f, (sectors - 33) * 512, 33 * 512) != tail:
            put(f, 0, first)
            put(f, (sectors - 33) * 512, last)
            raise ValueError("the table was not written as it should be; the old one is back")
    print(f"PASS {before} partitions as they were, and {len(parts)} new ones behind them", flush=True)


if __name__ == "__main__":
    if len(sys.argv) == 3 and sys.argv[1] == "sums":
        sums(Path(sys.argv[2]))
        raise SystemExit
    if len(sys.argv) not in (3, 4) or sys.argv[3:] not in ([], ["--write"]):
        raise SystemExit(__doc__)
    make(Path(sys.argv[1]), Path(sys.argv[2]), len(sys.argv) == 4)

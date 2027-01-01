#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""pack.py FOLDER OUT: one piece of the sensors' files for the kernel (SensorFiles.h). FOLDER has config/ (from Microsoft's sensor package of the
machine's owner), soc0/ (what kind of machine this is) and keep/ (what the audio processor has written itself). None of it is in this repository."""
import struct
import sys
from pathlib import Path


def pack(folder):
    names, data = [], b""
    for part in ("config", "soc0", "keep"):
        for path in sorted((folder / part).rglob("*")):
            if not path.is_file() or path.is_symlink() or path.name.startswith("."):
                continue
            name = path.relative_to(folder).as_posix()
            content = path.read_bytes()
            if part == "config" and path.name in ("sns_reg_config", "json.lst"):
                content = content.replace(b"\r", b"")       # or their reader finds none of the names in them
            if len(name) > 119:
                raise SystemExit(f"{name}: too long")
            names.append((name.encode(), content))
    if not 300 < len(names) <= 576:
        raise SystemExit(f"{len(names)} files: not a whole set")
    at = 12 + 128 * len(names)
    table = b""
    for name, content in names:
        table += name.ljust(120, b"\0") + struct.pack("<II", at + len(data), len(content))
        data += content
    return b"SNSPACK1" + struct.pack("<I", len(names)) + table + data


if __name__ == "__main__":
    whole = pack(Path(sys.argv[1]))
    Path(sys.argv[2]).write_bytes(whole)
    print(struct.unpack_from("<I", whole, 8)[0], "files,", len(whole), "bytes")

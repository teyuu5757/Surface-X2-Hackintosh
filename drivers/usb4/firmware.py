#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Take the programs of the two USB4 routers out of Qualcomm's Windows driver QcUsb4Filter8480.sys. The result is for this machine only.

The driver is in the Surface's own Windows, in Windows/System32/DriverStore/FileRepository/qcusb4filter8480.inf_arm64_*/. It holds several
programs; the two that Windows chooses on the Surface Pro 12th Edition are known by their length and SHA-256 (Usb4Ports.h has the same
numbers), and nothing else is taken. After Guoguang's usb4/firmware.py (eaa3489), which does it for the X1E.

    firmware.py QcUsb4Filter8480.sys FOLDER      writes FOLDER/usb4-port0.bin and usb4-port1.bin
    firmware.py --check QcUsb4Filter8480.sys     only looks
"""
import argparse
from hashlib import sha256
import os
from pathlib import Path
import struct
import sys
import tempfile

PROGRAMS = {
    "usb4-port0.bin": (39152, "0f2eb991490ce26b7d3932f2af44987f61e033f5b689e5bf7642f457a13cbb1d"),
    "usb4-port1.bin": (48268, "2fc59d3dba382135defd85dc303052c85aefb22001f675f33ade0b7f6a52963f"),
}
LARGEST = 64 << 20


def whole(data, start, size):
    """Whether these bytes are pieces of (place, number of words, words), one behind the other and to the last byte."""
    at, end, after = start, start + size, 0
    while at < end:
        if end - at < 8:
            return False
        place, words = struct.unpack_from("<II", data, at)
        if not words or place % 4 or place < after or (at == start and place):
            return False
        after = place + 4 * words
        at += 8 + 4 * words
    return at == end


def find(data, programs=None):
    """The programs that are in the driver, by name."""
    found = {}
    start = data.find(b"\0\0\0\0")
    while start >= 0:
        if start % 4:
            start = data.find(b"\0\0\0\0", start + 4 - start % 4)
            continue
        for name, (size, digest) in (programs or PROGRAMS).items():
            if name not in found and start + size <= len(data) and whole(data, start, size):
                if sha256(data[start:start + size]).hexdigest() == digest:
                    found[name] = data[start:start + size]
        start = data.find(b"\0\0\0\0", start + 4)
    return found


def save(folder, found):
    folder.mkdir(mode=0o700, parents=True, exist_ok=True)
    for name, data in found.items():
        if (folder / name).is_symlink():
            raise ValueError(f"{name} is a link")
        with tempfile.NamedTemporaryFile(dir=folder, delete=False) as f:
            try:
                f.write(data)
                f.flush()
                os.fsync(f.fileno())
                os.replace(f.name, folder / name)
            finally:
                Path(f.name).unlink(missing_ok=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--check", action="store_true")
    parser.add_argument("driver", type=Path)
    parser.add_argument("folder", type=Path, nargs="?")
    args = parser.parse_args()
    if args.check == bool(args.folder):
        parser.error("either --check or a folder")
    try:
        if not 0 < args.driver.stat().st_size <= LARGEST:
            raise ValueError("not the driver")
        data = args.driver.read_bytes()
        if data[:2] != b"MZ":
            raise ValueError("not a Windows driver")
        found = find(data)
        for name in PROGRAMS:
            print(name, "found" if name in found else "is not in this driver")
        if len(found) != len(PROGRAMS):
            return 1
        if args.folder:
            save(args.folder, found)
    except (OSError, ValueError) as error:
        parser.exit(1, f"nothing taken: {error}\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())

#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""List the stack frames of the project's drivers in a linked kernel collection.

Kernel threads have a 16 KB stack and no host test runs under that limit, so
this reads the frame sizes from the file that boots.  A frame is the sum of
the stack adjustments in a function's prologue; functions with a variable
adjustment are reported as unknown and fail the check.
"""
import argparse
import json
import struct
import sys

PACIBSP = 0xD503237F
# Bytes of one frame. The thread entry of the display with its variable arguments
# was the largest of the GPU drivers, at 1088. Until rc30 the SAM's worker, with
# every device of the tablet and the journal in it, had 3360.
LIMITS = {
    "org.surfacedarwin.driver.SurfaceDisplay": 1280,
    "com.x1e.driver.CpuMetal": 1280,
    "org.surfacedarwin.driver.SurfaceHost": 1280,
    "org.surfacedarwin.driver.SurfaceSAM": 1280,
    "org.surfacedarwin.driver.SurfacePlatform": 1280,
    "org.surfacedarwin.driver.SurfaceBluetooth": 1280,
    "org.surfacedarwin.driver.SurfaceTouch": 1888,      # as it was inside the SAM's; it may not grow
    "org.surfacedarwin.driver.SurfaceButtons": 1280,
    "org.surfacedarwin.driver.SurfaceRadio": 1280,
    "org.surfacedarwin.driver.SurfaceCPU": 1280,
    "org.surfacedarwin.driver.SurfaceNVMe": 1280,
    "org.surfacedarwin.driver.SurfaceOff": 1280,
    "org.surfacedarwin.driver.SurfaceJournal": 1280,
    "org.surfacedarwin.driver.SurfaceAudio": 1664,         # upstream's answers of the router
    "org.surfacedarwin.driver.SurfaceCamera": 1280,
    "org.surfacedarwin.driver.SurfaceVideo": 1280,
    "org.surfacedarwin.driver.SurfaceNpu": 1280,
    "org.surfacedarwin.driver.SurfaceUSB4": 1280,
}


def commands(data, offset):
    magic, _, _, _, count, _, _, _ = struct.unpack_from("<IiiIIIII", data, offset)
    if magic != 0xFEEDFACF:
        raise ValueError("not a 64-bit Mach-O header")
    at = offset + 32
    for _ in range(count):
        cmd, size = struct.unpack_from("<II", data, at)
        if size < 8 or at + size > len(data):
            raise ValueError("bad load command")
        yield cmd, at, size
        at += size


def entries(data):
    """Bundle identifier -> file offset of its header."""
    found = {}
    for cmd, at, size in commands(data, 0):
        if cmd == 0x80000035:  # LC_FILESET_ENTRY
            _, fileoff, name, _ = struct.unpack_from("<QQII", data, at + 8)
            end = data.index(b"\0", at + name, at + size)
            found[data[at + name:end].decode()] = fileoff
    return found


def text(data, header):
    """(address, file offset, size) of the executable sections of one entry."""
    out = []
    for cmd, at, _ in commands(data, header):
        if cmd != 0x19:
            continue
        nsects = struct.unpack_from("<I", data, at + 64)[0]
        for i in range(nsects):
            s = at + 72 + 80 * i
            addr, size, offset = struct.unpack_from("<QQI", data, s + 32)
            flags = struct.unpack_from("<I", data, s + 64)[0]
            if flags & 0x80000400 and size:  # pure or some instructions
                out.append((addr, offset, size))
    return out


def frames(data, address, offset, size):
    """(function address, frame bytes or None) for each function of a section."""
    words = struct.unpack_from("<%dI" % (size // 4), data, offset)
    starts = [i for i, w in enumerate(words) if w == PACIBSP]
    for n, begin in enumerate(starts):
        end = starts[n + 1] if n + 1 < len(starts) else len(words)
        total, known = 0, True
        for w in words[begin + 1:min(end, begin + 48)]:
            if w & 0xFF8003FF == 0xD10003FF:  # sub sp, sp, #imm [, lsl #12]
                total += ((w >> 10) & 0xFFF) << (12 if (w >> 22) & 1 else 0)
            elif w & 0xFFC003E0 in (0xA98003E0, 0x6D8003E0):  # stp ..., [sp, #-n]!
                imm = (w >> 15) & 0x7F
                total += (128 - imm) * 8 if imm & 64 else 0
            elif w & 0xFFE0FFFF == 0xCB2063FF:  # sub sp, sp, xN
                known = False
            elif w & 0xFC000000 in (0x94000000, 0x14000000) or w in (0xD65F0BFF, 0xD65F0FFF):
                break  # the prologue ends at the first call, branch or return
        yield address + begin * 4, total if known else None


def measure(path, names):
    with open(path, "rb") as f:
        data = f.read()
    found = entries(data)
    result = {}
    for name in names:
        if name not in found:
            raise ValueError("driver not in the collection: " + name)
        rows = []
        for address, offset, size in text(data, found[name]):
            rows.extend(frames(data, address, offset, size))
        if not rows:
            raise ValueError("no functions found in " + name)
        result[name] = rows
    return result


def check(path, limits=None):
    limits = LIMITS if limits is None else limits
    report = {"drivers": {}, "over": [], "unknown": []}
    for name, rows in measure(path, sorted(limits)).items():
        sizes = [size for _, size in rows if size is not None]
        report["drivers"][name] = {"functions": len(rows), "largest": max(sizes, default=0), "limit": limits[name]}
        report["over"] += [[name, hex(a), s] for a, s in rows if s is not None and s > limits[name]]
        report["unknown"] += [[name, hex(a)] for a, s in rows if s is None]
    report["over"].sort(key=lambda r: -r[2])
    report["pass"] = not report["over"] and not report["unknown"]
    return report


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("collection")
    ap.add_argument("--limit", type=int, help="one limit for every checked driver")
    args = ap.parse_args()
    report = check(args.collection, {k: args.limit for k in LIMITS} if args.limit else None)
    json.dump(report, sys.stdout, indent=1)
    print()
    return 0 if report["pass"] else 1


if __name__ == "__main__":
    sys.exit(main())

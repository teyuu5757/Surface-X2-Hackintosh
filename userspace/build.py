#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Build the two freestanding binaries of the Surface M3 test OS on macOS."""
import hashlib
import json
from pathlib import Path
import re
import struct
import subprocess as sp
import sys
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
WORK = ROOT / "build/surface-m3"
sys.path.insert(0, str(HERE))
from build_userspace_and_ramdisk import build_n4kroot_ramdisk


def executable(where, role):
    path = where / ("launchd" if role == "init" else "probe.bin")
    obj = where / (role + ".o")
    ident = "org.surfacedarwin.m3." + role
    sp.run(["xcrun", "clang", "-target", "arm64-apple-macos15", "-ffreestanding", "-fno-builtin",
            "-Wall", "-Wextra", "-Werror", "-Os", "-I", ROOT / "userspace/launchd",
            "-c", HERE / "probe" / (role + ".c"), "-o", obj], check=True)
    sp.run(["xcrun", "ld", "-arch", "arm64", "-static", "-segalign", "0x4000", "-e", "_start",
            "-o", path, obj], check=True)
    sp.run(["codesign", "-s", "-", "-i", ident, "--force", "--pagesize", "4096",
            "--timestamp=none", path], check=True)
    return path, verify_signature(path, role)


def verify_signature(path, role):
    ident = "org.surfacedarwin.m3." + role
    sp.run(["codesign", "--verify", "--strict", "-R", "=identifier " + ident, path], check=True)
    meta = sp.check_output(["codesign", "-dvvvv", path], stderr=sp.STDOUT)
    cdhash = re.search(rb"^CDHash=([0-9a-f]{40})$", meta, re.M)
    if (not cdhash or b"Page size=4096" not in meta or b"Hash type=sha256" not in meta or
            b"Signature=adhoc" not in meta or b"Format=Mach-O thin (arm64)" not in meta):
        raise ValueError("expected a verified 4 KiB SHA-256 CodeDirectory")
    return bytes.fromhex(cdhash[1].decode())


def boot_module(hashes):
    # Local static trust store of our own DEVELOPMENT kernel. Only this build's
    # two CodeDirectories. No external or macOS trust cache is read or changed.
    if len(set(hashes)) != 2 or len(hashes) != 2 or any(len(h) != 20 for h in hashes):
        raise ValueError("need exactly two distinct CDHashes")
    entries = b"".join(h + struct.pack("<BBH", 2, 0, 0) for h in sorted(hashes))
    identity = hashlib.sha256(b"Surface M3\0" + entries).digest()[:16]
    return struct.pack("<III16sI", 1, 8, 2, identity, 2) + entries


def array(name, data):
    lines = [f"STATIC CONST UINT8 {name}[] ="]
    for i in range(0, len(data), 128):
        lines.append('  "' + "".join(f"\\x{c:02x}" for c in data[i:i+128]) + '"')
    return "\n".join(lines) + ";\n"


def header(disk, module):
    return array("SurfacePid1Disk", disk) + array("SurfacePid1Trust", module)


def check_disk(disk, init, probe):
    # Check header, exact file lengths, alignment, all padding and the two
    # page halves independently of the upstream image writer.
    expected = struct.pack("<8sII4Q", b"N4KROOT", 1, 2, 4096, len(init),
                           4096 + ((len(init) + 4095) & ~4095), len(probe))
    for item in (init, probe):
        expected += bytes(-len(expected) % 4096) + item
    if not init or disk != expected + bytes(-len(expected) % 4096):
        raise ValueError("unexpected N4KROOT layout or content")
    sample = probe[4092:4100]
    if sample != b"\x5a" * 4 + b"\xa5" * 4:
        raise ValueError("probe no longer straddles the 4 KiB boundary")
    return int.from_bytes(sample, "little")


def build_record(where):
    files = [HERE / "build.py", ROOT / "userspace/launchd/darwin_syscalls.h",
             ROOT / "userspace/build_userspace_and_ramdisk.py"]
    files += [HERE / "probe" / name for name in ("common.h", "init.c", "probe.c")]
    files += [where / name for name in ("launchd", "probe.bin", "m3.img", "m3.trustcache")]
    return json.dumps({f.name: hashlib.sha256(f.read_bytes()).hexdigest() for f in files},
                      sort_keys=True, indent=2) + "\n"


def verify(where=WORK):
    if (where / "userspace.json").read_text() != build_record(where):
        raise ValueError("stale M3 userspace, rebuild it and the EFI driver")
    init, probe = where / "launchd", where / "probe.bin"
    module = boot_module([verify_signature(init, "init"), verify_signature(probe, "probe")])
    if module != (where / "m3.trustcache").read_bytes():
        raise ValueError("wrong CodeDirectories for the two programs")
    disk = (where / "m3.img").read_bytes()
    if header(disk, module) != (where / "SurfacePid1.h").read_text():
        raise ValueError("stale EFI header")
    return check_disk(disk, init.read_bytes(), probe.read_bytes())


def main():
    WORK.mkdir(mode=0o700, parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=WORK) as tmp:
        where = Path(tmp)
        init, first = executable(where, "init")
        probe, second = executable(where, "probe")
        tc = boot_module([first, second])
        disk = where / "m3.img"
        build_n4kroot_ramdisk(init, probe, disk)
        (where / "m3.trustcache").write_bytes(tc)
        (where / "SurfacePid1.h").write_text(header(disk.read_bytes(), tc))
        (where / "userspace.json").write_text(build_record(where))
        verify(where)
        for name in (init.name, probe.name, disk.name, "m3.trustcache", "SurfacePid1.h", "userspace.json"):
            (where / name).replace(WORK / name)


if __name__ == "__main__":
    main()

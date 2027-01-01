#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Compile M4 PID 1 and reuse the exact M3 child without modifying M3."""
import hashlib
from pathlib import Path
import re
import subprocess as sp
import sys
import tempfile
import zlib

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "platform/smp"))
from profiles import WORK, PROFILES, tree, check_tree, parse_adt
import build as m3
import kc

IDENT = 'org.surfacedarwin.m4.init'


def signature(path):
    sp.run(["codesign", "--verify", "--strict", "-R", "=identifier " + IDENT, path], check=True)
    meta = sp.check_output(["codesign", "-dvvvv", path], stderr=sp.STDOUT)
    digest = re.search(rb"^CDHash=([a-f0-9]{40})$", meta, re.M)
    if not digest or any(item not in meta for item in (
            b"Page size=4096", b"Hash type=sha256", b"Signature=adhoc", b"Format=Mach-O thin (arm64)")):
        raise ValueError("expected a signed static arm64 test init")
    return bytes.fromhex(digest[1].decode())


def bindings(base, record):
    """Pair each tree with its menu slot. virt changes only CPU and GIC geometry."""
    kernel = zlib.crc32(kc.M4_COLLECTION.read_bytes())
    for p in PROFILES:
        data = (base / ("m4.kc" + p.suffix)).read_bytes()
        check_tree(data, p, record)
        seed = parse_adt(data)["children"]["chosen"]["props"]["random-seed"]
        vm = tree(p, record, virt=True, seed=seed)
        yield p, kernel, zlib.crc32(data), zlib.crc32(vm)


def header(base, disk, module, record):
    items = "".join(f'  {{L"{p.args}", L"{p.suffix}", {p.gib}ULL << 30, {k}U, {hw}U, {vm}U}},\n'
                    for p, k, hw, vm in bindings(base, record))
    return (m3.array("SurfaceM4Disk", disk) + m3.array("SurfaceM4Trust", module) +
            "typedef struct { CONST CHAR16 *Args; CONST CHAR16 *Tree; UINT64 Size; "
            "UINT32 KernelCrc; UINT32 TreeCrc; UINT32 VirtCrc; } M4_PROFILE;\n"
            "STATIC CONST M4_PROFILE mProfiles[] = {\n" + items + "};\n")


def build_record(disk, module):
    return (kc.M4_COLLECTION.parent / "record.json").read_bytes() + hashlib.sha256(disk + module).digest()


def inputs(base=WORK):
    init = base / "launchd"
    probe = m3.WORK / "probe.bin"
    module = m3.boot_module([signature(init), m3.verify_signature(probe, "probe")])
    disk = (base / "m4.img").read_bytes()
    sample = m3.check_disk(disk, init.read_bytes(), probe.read_bytes())
    if ((base / "m4.trustcache").read_bytes() != module or
            (base / "SurfaceM4.h").read_text() != header(base, disk, module, build_record(disk, module)) or
            (base / "init.sha256").read_text() != hashlib.sha256((HERE / "smp/init.c").read_bytes()).hexdigest()):
        raise ValueError("stale M4 userspace or header")
    return sample, hashlib.sha256(disk + module).digest()


def main():
    WORK.mkdir(parents=True, mode=0o700, exist_ok=True)
    m3.verify()
    kc.verify(m4=True)
    with tempfile.TemporaryDirectory(dir=WORK) as tmp:
        tmp = Path(tmp)
        init, obj = tmp / "launchd", tmp / "init.o"
        sp.run(["xcrun", "clang", "-target", "arm64-apple-macos15", "-ffreestanding", "-fno-builtin",
                "-Wall", "-Wextra", "-Werror", "-Os", "-I", HERE / "launchd",
                "-c", HERE / "smp/init.c", "-o", obj], check=True)
        sp.run(["xcrun", "ld", "-arch", "arm64", "-static", "-segalign", "0x4000", "-e", "_start",
                "-o", init, obj], check=True)
        sp.run(["codesign", "-s", "-", "-i", IDENT, "--force", "--pagesize", "4096",
                "--timestamp=none", init], check=True)
        probe = m3.WORK / "probe.bin"
        module = m3.boot_module([signature(init), m3.verify_signature(probe, "probe")])
        disk = tmp / "m4.img"
        m3.build_n4kroot_ramdisk(init, probe, disk)
        (tmp / "m4.trustcache").write_bytes(module)
        record = build_record(disk.read_bytes(), module)
        for p in PROFILES:
            (tmp / ("m4.kc" + p.suffix)).write_bytes(tree(p, record))
        (tmp / "SurfaceM4.h").write_text(header(tmp, disk.read_bytes(), module, record))
        (tmp / "init.sha256").write_text(hashlib.sha256((HERE / "smp/init.c").read_bytes()).hexdigest())
        inputs(tmp)
        for name in ("launchd", "m4.img", "m4.trustcache", "SurfaceM4.h", "init.sha256",
                     *("m4.kc" + p.suffix for p in PROFILES)):
            (tmp / name).replace(WORK / name)


if __name__ == "__main__":
    main()

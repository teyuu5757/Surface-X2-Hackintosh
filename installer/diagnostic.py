#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Build or verify the Surface 2076 nine-entry diagnostic in build/. No device I/O."""
import argparse
import json
from pathlib import Path
import shutil
import struct
import sys
import tempfile

sys.path[:0] = [str(Path(__file__).resolve().parents[1] / folder) for folder in ("kernel", "userspace", "platform/smp")]
from profiles import PROFILES, WORK, check_tree
import media as m3
import kc
import ramdisk

MENU = m3.MENU
OUTPUT = WORK / "diagnostic"
CONFIG = m3.CONFIG + "".join(f'''[[entry]]
id = "m4{p.tag}"
title = "M4-{p.tag.upper()}  {p.title}  /  {p.gib} GiB"
type = "xnu"
path = "m4.kc"
initrd = "m4.img"
args = "{p.args}"
enabled = true
''' for p in PROFILES).encode("ascii")

# Keep the previous, verified rollback files byte-for-byte, including ADT seeds.
FILES = {name: m3.OUTPUT / name for name in m3.FILES.keys() | m3.GENERATED}
FILES.update({
    MENU + "/DarwinBoot.efi": WORK / "efi/DarwinBoot.efi",
    MENU + "/m4.kc": kc.M4_COLLECTION,
    MENU + "/m4.img": WORK / "m4.img",
    MENU + "/m4.kc.trustcache": WORK / "m4.trustcache",
})
del FILES[MENU + "/unixnu.toml"]
GENERATED = {MENU + "/m4.kc" + p.suffix for p in PROFILES} | {MENU + "/unixnu.toml"}


def check_loader(driver, disk, module):
    markers = ["SURFACE-M4 before EBS", "SURFACE-M4 read-only md0"]
    for p in PROFILES:
        markers.extend([p.args + "\0", p.suffix + "\0"])
    if (not disk or not module or driver.count(disk) != 1 or driver.count(module) != 1 or
            any(s.encode("utf-16-le") not in driver for s in markers)):
        raise ValueError("M4 loader, profiles and disk do not match")


def check_instructions(reset, signal):
    # Verify the linked instructions. With Darwin assembly a semicolon can
    # silently turn the rest of an inline assembly string into a comment.
    if (0xd51c1109 not in reset or 0x92405de0 not in reset or
            reset.index(0xd51c1109) >= reset.index(0x92405de0)):
        raise ValueError("missing secondary HCR_EL2 setup or Aff2:Aff0 lookup")
    if not any(a == 0xd5033a9f and (b & ~31) == 0xd518cba0 and c == 0xd5033fdf
               for a, b, c in zip(signal, signal[1:], signal[2:])):
        raise ValueError("missing DSB ISHST, ICC_SGI1R_EL1 write or ISB")


def check_kernel(data, symbols):
    ncmds, size = struct.unpack_from("<II", data, 16)
    off = 32
    for _ in range(ncmds):
        cmd, length = struct.unpack_from("<II", data, off)
        if length < 8 or off + length > 32 + size:
            raise ValueError("invalid load command")
        if cmd == 0x19 and data[off+8:off+24].rstrip(b"\0") == b"__TEXT_EXEC":
            va, _, start, length = struct.unpack_from("<4Q", data, off + 24)

            def words(name, count):
                delta = symbols[name] - va
                if not 0 <= delta <= length - count * 4:
                    raise ValueError("unexpected function location")
                return struct.unpack_from(f"<{count}I", data, start + delta)

            check_instructions(words("_reset_vector", 72), words("__ZN6ArmCpu9signalCPUEP5IOCPU", 36))
            return
        off += length
    raise ValueError("no executable segment")


def inputs():
    previous = m3.inputs()
    m3.verify(m3.OUTPUT, previous[-1])
    sample, digest = ramdisk.inputs()
    driver = (WORK / "efi/DarwinBoot.efi").read_bytes()
    m3.check_loader(driver, (m3.WORK / "m3.img").read_bytes(), (m3.WORK / "m3.trustcache").read_bytes())
    check_loader(driver, (WORK / "m4.img").read_bytes(), (WORK / "m4.trustcache").read_bytes())
    symbols, bounds, record = kc.verify(m4=True)
    check_kernel(kc.M4_KERNEL.read_bytes(), symbols)
    for p, *checksums in ramdisk.bindings(WORK, record + digest):
        if struct.pack("<III", *checksums) not in driver:
            raise ValueError(f"stale loader for M4-{p.tag}")
    return previous, symbols, bounds, sample, record + digest


def sums(folder):
    return "".join(f"{kc.digest(folder / name)}  {name}\n" for name in sorted(FILES.keys() | GENERATED))


def verify(folder, record):
    paths = {str(p.relative_to(folder)) for p in folder.rglob("*")}
    if (folder.is_symlink() or any((folder / p).is_symlink() for p in paths) or
            paths != FILES.keys() | GENERATED | {"EFI", "EFI/BOOT", MENU, "SHA256SUMS"}):
        raise ValueError("unexpected diagnostic contents")
    for name, source in FILES.items():
        if kc.digest(folder / name) != kc.digest(source):
            raise ValueError(f"wrong file {name}")
    for p in PROFILES:
        name = "m4.kc" + p.suffix
        data = (folder / MENU / name).read_bytes()
        check_tree(data, p, record)
        if data != (WORK / name).read_bytes():
            raise ValueError(f"changed boot tree {name}")
    if ((folder / MENU / "unixnu.toml").read_bytes() != CONFIG or
            (folder / "SHA256SUMS").read_text() != sums(folder)):
        raise ValueError("wrong menu or checksums")


def stage(record):
    if OUTPUT.exists() or OUTPUT.is_symlink():
        raise FileExistsError("retain the previous diagnostic first, or use --verify")
    with tempfile.TemporaryDirectory(dir=WORK) as tmp:
        folder = Path(tmp) / "diagnostic"
        for name, source in FILES.items():
            dst = folder / name
            dst.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(source, dst)
        for p in PROFILES:
            name = "m4.kc" + p.suffix
            shutil.copyfile(WORK / name, folder / MENU / name)
        (folder / MENU / "unixnu.toml").write_bytes(CONFIG)
        (folder / "SHA256SUMS").write_text(sums(folder))
        verify(folder, record)
        folder.rename(OUTPUT)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("m0", "m1", "gtdt"):
        parser.add_argument("--" + name, required=True, type=Path)
    parser.add_argument("--verify", action="store_true")
    args = parser.parse_args()
    m3.verify_measurements(*(json.loads(path.read_text(encoding="utf-8-sig"))
                             for path in (args.m0, args.m1, args.gtdt)), require_vhe=True)
    record = inputs()[-1]
    if not args.verify:
        stage(record)
    verify(OUTPUT, record)
    print("Verified M1 v1.3 + M2 + M3 + M4 A-F in", OUTPUT)

#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Assemble the local Surface diagnostic menu. Never open a device for writing."""
import argparse
import json
from pathlib import Path
import shutil
import sys
import tempfile

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(HERE.parent / folder) for folder in ("userspace", "kernel")]
import build
import checkpoint
import kc
from surface_adt import verify_measurements, build_surface_adt, check_surface_adt
from surface_tree import make_tree, check_tree
from verify_stage1 import check_surface_kernel, parse_adt

WORK = build.WORK
OUTPUT = WORK / "diagnostic"
MENU = "EFI/UniXNU"
CONFIG = checkpoint.CONFIG + b"""[[entry]]
id = "m3"
title = "M3 EL2 - RAMDisk and PID 1"
type = "xnu"
path = "m3.kc"
initrd = "m3.img"
args = "-v cpus=1 sheng-smp=0 surface-m2=2 rd=md0"
enabled = true
"""
FILES = {
    "EFI/BOOT/BOOTAA64.EFI": checkpoint.BUILD / "efi/UniXNU.efi",
    "License-corecrypto.txt": checkpoint.BUILD / "License-corecrypto.txt",
    MENU + "/SurfaceProbe.efi": checkpoint.M1,
    MENU + "/checkpoint.macho": checkpoint.KERNEL,
    MENU + "/DarwinBoot.efi": WORK / "efi/DarwinBoot.efi",
    MENU + "/m3.kc": kc.M3_COLLECTION,
    MENU + "/m3.kc.trustcache": WORK / "m3.trustcache",
    MENU + "/m3.img": WORK / "m3.img",
}
GENERATED = {MENU + "/" + name for name in ("checkpoint.macho.adt", "m3.kc.adt", "unixnu.toml")}


def check_loader(driver, disk, module):
    markers = ("SURFACE-M3 before EBS", "SURFACE-M2 before EBS", "SURFACE-M3 read-only md0",
               "-v cpus=1 sheng-smp=0 surface-m2=2\0", "-v cpus=1 sheng-smp=0 surface-m2=2 rd=md0\0")
    if (not disk or not module or driver.count(disk) != 1 or driver.count(module) != 1 or
            any(m.encode("utf-16-le") not in driver for m in markers) or b"M2-QEMU" in driver):
        raise ValueError("expected the M2/M3 driver with exactly this disk and module")


def inputs():
    sample = build.verify()
    check_loader((WORK / "efi/DarwinBoot.efi").read_bytes(), (WORK / "m3.img").read_bytes(),
                 (WORK / "m3.trustcache").read_bytes())
    if kc.digest(checkpoint.M1) != checkpoint.PROBE:
        raise ValueError("expected M1 v1.3")
    m2 = check_surface_kernel(checkpoint.KERNEL, require_checkpoint=True)
    symbols, bounds, record = kc.verify(m3=True)
    return m2, symbols, bounds, sample, record + (WORK / "userspace.json").read_bytes()


def sums(media):
    return "".join(f"{kc.digest(media / name)}  {name}\n" for name in sorted(FILES.keys() | GENERATED))


def verify(media, record):
    names = {str(path.relative_to(media)) for path in media.rglob("*")}
    if media.is_symlink() or any((media / n).is_symlink() for n in names) or names != (
            FILES.keys() | GENERATED | {"EFI", "EFI/BOOT", MENU, "SHA256SUMS"}):
        raise ValueError("unexpected diagnostic folder contents")
    for name, source in FILES.items():
        if kc.digest(media / name) != kc.digest(source):
            raise ValueError(f"unexpected file {name}")
    menu = media / MENU
    check_surface_adt((menu / "checkpoint.macho.adt").read_bytes(), parse_adt)
    check_tree((menu / "m3.kc.adt").read_bytes(), record)
    if (menu / "unixnu.toml").read_bytes() != CONFIG or (media / "SHA256SUMS").read_text() != sums(media):
        raise ValueError("wrong menu or checksums")


def stage(record):
    if OUTPUT.exists() or OUTPUT.is_symlink():
        raise FileExistsError("retain the previous diagnostic first, or use --verify")
    with tempfile.TemporaryDirectory(dir=WORK) as tmp:
        media = Path(tmp) / "diagnostic"
        for name, source in FILES.items():
            target = media / name
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(source, target)
        menu = media / MENU
        (menu / "checkpoint.macho.adt").write_bytes(build_surface_adt())
        (menu / "m3.kc.adt").write_bytes(make_tree(record))
        (menu / "unixnu.toml").write_bytes(CONFIG)
        (media / "SHA256SUMS").write_text(sums(media))
        verify(media, record)
        media.rename(OUTPUT)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("m0", "m1", "gtdt"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--verify", action="store_true", help="verify the existing local package")
    args = parser.parse_args()
    verify_measurements(*(json.loads(path.read_text(encoding="utf-8-sig"))
                          for path in (args.m0, args.m1, args.gtdt)), require_vhe=True)
    record = inputs()[-1]
    if not args.verify:
        stage(record)
    verify(OUTPUT, record)
    print("Verified local diagnostic: M1 (default), M2 and M3. Internal use only.")


if __name__ == "__main__":
    main()

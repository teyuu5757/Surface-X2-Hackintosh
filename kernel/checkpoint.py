#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Stage an internal console diagnostic locally. Never write to a device."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "kernel"))
from surface_adt import OUTPUT, build_surface_adt, check_surface_adt, verify_measurements
from verify_stage1 import check_surface_kernel, parse_adt

BUILD = OUTPUT.parent
KERNEL = BUILD / "kernel-surface-checkpoint.macho"
M1 = ROOT / "build/surface-probe/v1.3/usb/EFI/BOOT/BOOTAA64.EFI"
PROBE = "ca2f53ee97caeb00983c935dbac7d54d120188d6ea922511ea3e0af788b3ea1b"
CONFIG = b"""version = 1
[boot]
timeout = 10
fallback_timeout = 10
default = "m1"
[ui]
console = "text"
title = "Surface Pro 2076 - internal test"
[[driver]]
path = "DarwinBoot.efi"
connect = false
enabled = true
[[entry]]
id = "m1"
title = "M1 v1.3 - firmware probe (default)"
type = "efi"
path = "SurfaceProbe.efi"
enabled = true
[[entry]]
id = "m2"
title = "M2 EL2 - STOP before root search"
type = "xnu"
path = "checkpoint.macho"
args = "-v cpus=1 sheng-smp=0 surface-m2=2"
enabled = true
"""


def check_loader(driver):
    """Catch accidentally swapped build directories. This is a profile check only."""
    args = "-v cpus=1 sheng-smp=0 surface-m2=2\0".encode("utf-16-le")
    if (args not in driver or "SURFACE-M2 before EBS".encode("utf-16-le") not in driver
            or "rd=md0".encode("utf-16-le") in driver or b"M2-QEMU" in driver or b"N4KROOT" in driver):
        raise ValueError("expected the default Surface EFI without QEMU fixtures")


def stage(media):
    """Construct an exact, small file list in a new directory under build/ or a VM scratch folder."""
    symbols = check_surface_kernel(KERNEL, require_checkpoint=True)
    data = build_surface_adt()
    check_surface_adt(data, parse_adt)
    driver = (BUILD / "efi/DarwinBoot.efi").read_bytes()
    check_loader(driver)
    if hashlib.sha256(M1.read_bytes()).hexdigest() != PROBE:
        raise ValueError("expected the measured M1 v1.3 probe")
    if media.exists() or media.is_symlink():
        raise FileExistsError(media)
    boot, menu = media / "EFI/BOOT", media / "EFI/UniXNU"
    boot.mkdir(parents=True)
    menu.mkdir()
    shutil.copyfile(BUILD / "efi/UniXNU.efi", boot / "BOOTAA64.EFI")
    (menu / "DarwinBoot.efi").write_bytes(driver)
    shutil.copyfile(M1, menu / "SurfaceProbe.efi")
    shutil.copyfile(KERNEL, menu / "checkpoint.macho")
    shutil.copyfile(BUILD / "License-corecrypto.txt", media / "License-corecrypto.txt")
    (menu / "checkpoint.macho.adt").write_bytes(data)
    (menu / "unixnu.toml").write_bytes(CONFIG)
    return symbols


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("m0", "m1", "gtdt"):
        parser.add_argument("--" + name, type=Path, required=True)
    args = parser.parse_args()
    verify_measurements(*(json.loads(path.read_text(encoding="utf-8-sig"))
                          for path in (args.m0, args.m1, args.gtdt)), require_vhe=True)
    out = BUILD / "checkpoint"
    if out.exists() or out.is_symlink():
        parser.error("preserve the previous checkpoint directory before rebuilding")
    with tempfile.TemporaryDirectory(dir=BUILD) as tmp:
        media = Path(tmp) / "media"
        stage(media)
        sums = [f"{hashlib.sha256(p.read_bytes()).hexdigest()}  {p.relative_to(media)}"
                for p in sorted(media.rglob("*")) if p.is_file()]
        (media / "SHA256SUMS").write_text("\n".join(sums) + "\n")
        media.rename(out)
    print("Staged build/surface-m2/checkpoint locally. Default M1. Internal testing only, no redistribution.")


if __name__ == "__main__":
    main()

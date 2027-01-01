#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""27.3-0.1.8. The folder that takes a new version to a Surface whose macOS is on the internal disk, for installer/internal/start.sh:

  start_update.py WORK                  WORK/own/{esp,boot.img} of scripts/release/own.sh -> WORK/update
  start_update.py WORK --trial BEFORE   the same start files as a version on trial -> WORK/trial. BEFORE is the folder WORK of the version that the
                                        Surface starts now, which stays in its place. The new one is started once; whoever finds that it works
                                        says so with debug.x1e_boot_wdog=0 (platform/SurfaceOff.cpp) and then writes WORK/update

The name of the Metal driver is read from the kernel that is in the image, and has to be the one that driver.sums is about."""
import gzip
import hashlib
from pathlib import Path
import re
import runpy
import secrets
import shutil
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
import disk_layout  # noqa: E402
import internal_image  # noqa: E402
import last_words  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
VERSION = runpy.run_path(str(ROOT / "platform/version.py"))


def driver_of(kernel):
    names = set(re.findall(rb"(?<=\0)SurfaceTurnip_\w+(?=\0)", kernel))
    if names != {VERSION["TURNIP"].encode()}:
        raise ValueError(f"the kernel asks for {sorted(names)}, this version's driver is {VERSION['TURNIP']}")
    return VERSION["TURNIP"]


def stays(esp):
    """Start files that may be the ones of every start from now on. Pages of 16 KB are not ready for that (kernel/patches/surface-desktop/0038-pages-of-16-KB.md)."""
    if "surface-pages=16" in (esp / "EFI/UniXNU/unixnu.toml").read_text():
        raise ValueError("pages of 16 KB are only for a version on trial")


def trial_image(own, before, image):
    """The start partition with two versions. The menu's program is the one that is there already, if it knows trials: it is nowhere on trial itself."""
    stays(before)
    menu = before / "EFI/BOOT/BOOTAA64.EFI"
    if "SurfaceX2Trial".encode("utf-16-le") not in menu.read_bytes():
        menu = own / "EFI/BOOT/BOOTAA64.EFI"
    if "SurfaceX2Trial".encode("utf-16-le") not in menu.read_bytes():
        raise ValueError("the menu's program does not know trials")
    token = image.with_name("token")
    token.write_text(secrets.token_hex(16))
    mib, = (size for name, _, size in disk_layout.OWN if name == "boot")
    first = image.with_name(last_words.NAME)
    first.write_bytes(last_words.content())
    internal_image.fat(image, mib, "SURFACEX2", [(first, last_words.NAME), (menu, "EFI/BOOT/BOOTAA64.EFI"), (before / "EFI/UniXNU", "EFI/UniXNU"), (own / "EFI/UniXNU", "EFI/Trial"),
                                                 (token, "EFI/Trial/token"), (own / "License-corecrypto.txt", "License-corecrypto.txt")])
    return menu.parents[3].name


def prepare(image, kernel, out):
    data, code = image.read_bytes(), kernel.read_bytes()
    size, = (mib * disk_layout.MIB for name, _, mib in disk_layout.OWN if name == "boot")
    if len(data) != size or code not in data:
        raise ValueError("the image is not the start partition with that kernel")
    at = last_words.find(data)
    if at is None or data[at:at + len(last_words.content())] != last_words.content():
        raise ValueError("the file for the kernel's last words is not in one piece at the beginning")
    lines = dict(version=VERSION["VERSION"], image=hashlib.sha256(data).hexdigest(), driver=driver_of(code),
                 type=str(disk_layout.BOOT).upper(), size=size)
    out.mkdir(exist_ok=True)
    (out / "boot.img.gz").write_bytes(gzip.compress(data, 6, mtime=0))
    (out / "update.txt").write_text("".join(f"{key} {value}\n" for key, value in lines.items()))
    shutil.copyfile(ROOT / "drivers/gpu/turnip/driver.sums", out / "driver.sums")
    shutil.copyfile(ROOT / "installer/internal/start.sh", out / "start.sh")
    return lines


if __name__ == "__main__":
    own = Path(sys.argv[1]) / "own"
    out, image = own.parent / "update", own / "boot.img"
    if sys.argv[2:3] == ["--trial"]:
        out = own.parent / "trial"
        out.mkdir()                     # each trial has a folder of its own, with letters that no other one had
        image = out / "boot.img"
        trial_image(own / "esp", Path(sys.argv[3]) / "own/esp", image)
    else:
        stays(own / "esp")
    print(prepare(image, own / "esp/EFI/UniXNU/m5.kc", out))

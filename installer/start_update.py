#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""27.3-0.1.8. The folder that takes a new version to a Surface whose macOS is on the internal disk, for installer/internal/start.sh:

  start_update.py WORK        WORK/own/{esp,boot.img} of scripts/release/own.sh -> WORK/update

The name of the Metal driver is read from the kernel that is in the image, and has to be the one that driver.sums is about."""
import gzip
import hashlib
from pathlib import Path
import re
import runpy
import shutil
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
import disk_layout  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
VERSION = runpy.run_path(str(ROOT / "platform/version.py"))


def driver_of(kernel):
    names = set(re.findall(rb"(?<=\0)SurfaceTurnip_\w+(?=\0)", kernel))
    if names != {VERSION["TURNIP"].encode()}:
        raise ValueError(f"the kernel asks for {sorted(names)}, this version's driver is {VERSION['TURNIP']}")
    return VERSION["TURNIP"]


def prepare(image, kernel, out):
    data, code = image.read_bytes(), kernel.read_bytes()
    size, = (mib * disk_layout.MIB for name, _, mib in disk_layout.OWN if name == "boot")
    if len(data) != size or code not in data:
        raise ValueError("the image is not the start partition with that kernel")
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
    print(prepare(own / "boot.img", own / "esp/EFI/UniXNU/m5.kc", own.parent / "update"))

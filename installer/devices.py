#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""27.3-0.1.10. The folder that installer/internal/devices.sh installs from:

  devices.py WORK        WORK/data (the owner's firmware and settings), WORK/hal, WORK/camera-app, WORK/rotation, WORK/absent -> WORK/devices

What is not in WORK is not in the folder either, and stays on the Surface as it is; only the small files of userspace/quit, userspace/tidy and userspace/color are always there. WORK/rotation is made by userspace/rotation/build.py. WORK/absent has x1e-absentd (third_party/
snapdragon-hackintosh/stage4-absentd/build.sh), which stands in for two services of the system that cannot run here. WORK/data needs adsp_dtbs.elf and qcadsp8480.mbn (Microsoft's audio firmware package for the Surface Pro 2076), sensors.pack (drivers/sensors/
pack.py) and front.txt and rear.txt (drivers/camera/module.py). None of them is in this repository, and none may be put there."""
import hashlib
from pathlib import Path
import shutil
import sys

ROOT = Path(__file__).resolve().parents[1]
ROTATION = ("surface-rotation", "org.surfacedarwin.rotation.plist")
SMALL = {"quit": ("surface-quit", "org.surfacedarwin.quit.plist"), "tidy": ("surface-tidy", "org.surfacedarwin.tidy.plist"), "color": ("SurfacePro13OLED.icc",)}       # from this repository, always
DATA = {"adsp_dtbs.elf": b"\x7fELF", "qcadsp8480.mbn": b"\x7fELF", "sensors.pack": b"SNSPACK1", "front.txt": b"size ", "rear.txt": b"size "}


def prepare(work, out):
    has = {name for name in ("data", "hal", "camera-app", "rotation", "absent") if (work / name).is_dir()}
    if not has:
        raise ValueError(f"there is nothing to bring in {work}")
    for name, begins in DATA.items() if "data" in has else ():
        if (work / "data" / name).read_bytes()[:len(begins)] != begins:
            raise ValueError(f"{name} is not what it should be")
    if out.exists():
        raise ValueError(f"{out} is there already")
    files = out / "files"
    files.mkdir(parents=True)
    if "data" in has:
        (files / "data").mkdir()
        for name in DATA:
            shutil.copyfile(work / "data" / name, files / "data" / name)
    if "hal" in has:
        shutil.copytree(work / "hal/SurfaceAudio.driver", files / "SurfaceAudio.driver", symlinks=True)
    if "camera-app" in has:
        shutil.copytree(work / "camera-app/Surface Camera.app", files / "Surface Camera.app", symlinks=True)
    for name in ROTATION if "rotation" in has else ():
        shutil.copy2(work / "rotation" / name, files / name)
    for folder, names in SMALL.items():
        for name in names:
            shutil.copyfile(ROOT / "userspace" / folder / name, files / name)
    if "absent" in has:
        shutil.copy2(work / "absent/x1e-absentd", files / "x1e-absentd")
    lines = [f"{hashlib.sha256(p.read_bytes()).hexdigest()}  {p.relative_to(files).as_posix()}\n" for p in sorted(files.rglob("*")) if not p.is_dir()]
    (out / "devices.sums").write_text("".join(lines))
    shutil.copyfile(ROOT / "installer/internal/devices.sh", out / "devices.sh")
    return len(lines)


if __name__ == "__main__":
    folder = Path(sys.argv[1])
    print(prepare(folder, folder / "devices"), "files")

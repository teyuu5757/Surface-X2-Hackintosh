#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""27.3-0.3.1. The folder that installer/internal/video.sh installs from:

  video.py WORK FIRMWARE        WORK/video/x1e-vt-encoderd (drivers/video/helper/build.sh) and the firmware -> WORK/video

FIRMWARE is qcvss8480.mbn from Qualcomm's graphics driver for Windows, v2026.10.1 or later: the one of Microsoft's drivers of 2026 (built on January
5) takes this chip, which has one codec, for one without (omacom/omarchy-pkgs, microsoft-surface-pro-12th-edition-firmware). It is not in this
repository and must not be put there."""
import hashlib
from pathlib import Path
import re
import shutil
import sys

ROOT = Path(__file__).resolve().parents[1]


def prepare(folder, firmware):
    data = firmware.read_bytes()
    built = re.search(rb"BUILD_DATE=([ -~]*)", data)
    if data[:5] != b"\x7fELF\1" or b"3.6" not in data or not built:
        raise ValueError("this is not the firmware of the X2's video unit")
    if built[1].strip() == b"Jan  5 2026":
        raise ValueError("this firmware does not work on a chip with one codec; it takes the one of Qualcomm's driver v2026.10.1 or later")
    (folder / "qcvss8480.mbn").write_bytes(data)
    shutil.copyfile(ROOT / "drivers/video/helper/org.surfacedarwin.video.plist", folder / "org.surfacedarwin.video.plist")
    names = ("org.surfacedarwin.video.plist", "qcvss8480.mbn", "x1e-vt-encoderd")
    (folder / "video.sums").write_text("".join(f"{hashlib.sha256((folder / n).read_bytes()).hexdigest()}  {n}\n" for n in names))
    shutil.copyfile(ROOT / "installer/internal/video.sh", folder / "video.sh")
    return dict(firmware=built[1].decode().strip(), files=len(names))


if __name__ == "__main__":
    print(prepare(Path(sys.argv[1]) / "video", Path(sys.argv[2])))

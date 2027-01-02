#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""build.py OUT: the program that turns the picture, and its launch agent, in the new folder OUT. Installs nothing (installer/internal/devices.sh)."""
from pathlib import Path
import shutil
import subprocess
import sys

HERE = Path(__file__).resolve().parent
PROGRAM, JOB = "surface-rotation", "org.surfacedarwin.rotation.plist"


def main(out):
    out.mkdir(parents=True)
    # From its own folder, so that no path of this Mac gets into it.
    subprocess.run(["xcrun", "clang", "-fobjc-arc", "-O2", "-Wall", "-Wextra", "-Werror", "-arch", "arm64", "-mmacosx-version-min=14.0",
                    "-Wl,-sectcreate,__TEXT,__info_plist,Info.plist", "SurfaceRotation.m", "-o", out / PROGRAM,
                    "-framework", "Foundation", "-framework", "ColorSync", "-framework", "CoreGraphics", "-framework", "CoreServices", "-framework", "IOKit"],
                   cwd=HERE, check=True)
    subprocess.run(["codesign", "--sign", "-", "--force", "--timestamp=none", "--identifier", "org.surfacedarwin.rotation", out / PROGRAM], check=True)
    shutil.copyfile(HERE / JOB, out / JOB)
    print(out / PROGRAM)


if __name__ == "__main__":
    main(Path(sys.argv[1]).resolve())

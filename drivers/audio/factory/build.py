#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""build.py OUT: the program that reads the maker's tuning of the speakers on the machine itself (FactoryReader.m), and install.sh beside it, in the new folder OUT. Installs nothing."""
from pathlib import Path
import shutil
import subprocess
import sys

HERE = Path(__file__).resolve().parent
PROGRAM = "surface-factory-sound"


def main(out):
    out.mkdir(parents=True)
    # From its own folder, so that no path of this Mac gets into it.
    subprocess.run(["xcrun", "clang", "-fobjc-arc", "-O2", "-Wall", "-Wextra", "-Werror", "-arch", "arm64", "-mmacosx-version-min=14.0", "FactoryReader.m", "-o", out / PROGRAM, "-framework", "Foundation"],
                   cwd=HERE, check=True)
    subprocess.run(["codesign", "--sign", "-", "--force", "--timestamp=none", "--identifier", "org.surfacedarwin.factorysound", out / PROGRAM], check=True, capture_output=True)
    shutil.copy(HERE / "install.sh", out)
    return out / PROGRAM


if __name__ == "__main__":
    print(main(Path(sys.argv[1]).resolve()))

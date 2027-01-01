#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Build the opt-in drag test. No login item or automatic installer."""
import argparse
from pathlib import Path
import plistlib
import runpy
import subprocess
import tempfile


VERSION = runpy.run_path(str(Path(__file__).resolve().parents[1] / "platform/version.py"))

def build(directory):
    directory.mkdir(parents=True, exist_ok=True)
    name = "SurfaceDrag"
    target = directory / (name + ".app")
    if target.exists() or target.is_symlink():
        raise FileExistsError(target)
    with tempfile.TemporaryDirectory(dir=directory) as work:
        app = Path(work) / target.name
        contents = app / "Contents"
        binary = contents / "MacOS" / name
        binary.parent.mkdir(parents=True)
        subprocess.run(["xcrun", "clang", "-arch", "arm64", "-mmacosx-version-min=27.0",
                        "-Wall", "-Wextra", "-O2", "-fobjc-arc", "-framework", "Cocoa",
                        "-framework", "IOKit", "-framework", "CoreVideo", "-framework", "QuartzCore",
                        str(Path(__file__).with_name("drag.m")), "-o", binary], check=True)
        meta = dict(CFBundleIdentifier="local.surface.m7.drag", CFBundleName=name,
                    CFBundleExecutable=name, CFBundlePackageType="APPL", CFBundleVersion=str(VERSION["REVISION"]),
                    CFBundleShortVersionString=VERSION["VERSION"], NSHighResolutionCapable=True,
                    NSPrincipalClass="NSApplication", LSMinimumSystemVersion="27.0")
        (contents / "Info.plist").write_bytes(plistlib.dumps(meta))
        subprocess.run(["codesign", "--force", "--sign", "-", app], check=True)
        subprocess.run(["codesign", "--verify", "--strict", app], check=True)
        app.rename(target)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    build(parser.parse_args().directory)

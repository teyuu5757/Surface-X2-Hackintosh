#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Build the opt-in test programs: SurfaceDrag (drag.m) and SurfacePower (power.m). No login item or automatic installer."""
import argparse
from pathlib import Path
import plistlib
import runpy
import subprocess
import tempfile


VERSION = runpy.run_path(str(Path(__file__).resolve().parents[1] / "platform/version.py"))
PROGRAMS = {
    "SurfaceDrag": ("drag.m", "local.surface.m7.drag", ("Cocoa", "IOKit", "CoreVideo", "QuartzCore")),
    "SurfacePower": ("power.m", "local.surface.power", ("Cocoa", "IOKit", "Metal")),
}


def build(directory, name):
    source, identifier, frameworks = PROGRAMS[name]
    directory.mkdir(parents=True, exist_ok=True)
    target = directory / (name + ".app")
    if target.exists() or target.is_symlink():
        raise FileExistsError(target)
    with tempfile.TemporaryDirectory(dir=directory) as work:
        app = Path(work) / target.name
        contents = app / "Contents"
        binary = contents / "MacOS" / name
        binary.parent.mkdir(parents=True)
        subprocess.run(["xcrun", "clang", "-arch", "arm64", "-mmacosx-version-min=27.0", "-Wall", "-Wextra", "-O2", "-fobjc-arc",
                        *(word for framework in frameworks for word in ("-framework", framework)),
                        str(Path(__file__).with_name(source)), "-o", binary], check=True)
        meta = dict(CFBundleIdentifier=identifier, CFBundleName=name,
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
    parser.add_argument("name", nargs="*", choices=[*PROGRAMS, []])
    arguments = parser.parse_args()
    for name in arguments.name or PROGRAMS:
        build(arguments.directory, name)

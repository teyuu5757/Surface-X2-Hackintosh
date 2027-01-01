#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""27.3-0.5.0. The folder that installer/internal/ane.sh installs from:

  ane.py WORK USER        what drivers/npu/user/build.sh has made in USER, and the two jobs -> WORK/ane"""
import hashlib
from pathlib import Path
import plistlib
import shutil
import sys

ROOT = Path(__file__).resolve().parents[1]
JOBS = {"org.surfacedarwin.aned.plist": "x1e-aned", "org.surfacedarwin.npud.plist": "x1e-npud"}
TOOLS = ("x1e-ane-stat", "x1e-aned", "x1e-npud")


def prepare(work, user):
    out = work / "ane"
    out.mkdir(parents=True, exist_ok=True)
    for name in TOOLS:
        if (user / name).read_bytes()[:4] != b"\xcf\xfa\xed\xfe":
            raise ValueError(f"{name} is not for macOS")
        shutil.copyfile(user / name, out / name)
        (out / name).chmod(0o755)
    for name, tool in JOBS.items():
        source = ROOT / "drivers/npu/user/services" / name
        job = plistlib.loads(source.read_bytes())
        if job["ProgramArguments"] != ["/usr/local/libexec/" + tool] or job["Label"] + ".plist" != name:
            raise ValueError(f"{name} starts something else")
        shutil.copyfile(source, out / name)
    names = sorted([*JOBS, *TOOLS])
    (out / "ane.sums").write_text("".join(f"{hashlib.sha256((out / n).read_bytes()).hexdigest()}  {n}\n" for n in names))
    shutil.copyfile(ROOT / "installer/internal/ane.sh", out / "ane.sh")
    return len(names)


if __name__ == "__main__":
    print(prepare(*map(Path, sys.argv[1:3])), "files")

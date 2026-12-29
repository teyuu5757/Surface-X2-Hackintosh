# SPDX-License-Identifier: MIT
"""The version of Version.h, for scripts: python3 platform/version.py [version|id|revision|metal|native]"""
from pathlib import Path
import re
import sys

_text = (Path(__file__).resolve().parent / "Version.h").read_text()


def _field(name, value):
    found, = re.findall(rf"^#define {name} {value}$", _text, re.M)
    return found


VERSION = _field("SURFACE_VERSION", r'"(\d+\.\d+-\d+\.\d+\.\d+)"')
ID = _field("SURFACE_VERSION_ID", r'"(\w+)"')
REVISION = int(_field("SURFACE_REVISION", r"(\d+)"))
if ID != re.sub(r"[.-]", "_", VERSION):
    raise ValueError("SURFACE_VERSION_ID does not belong to SURFACE_VERSION")
# The two Metal plug-ins, as bundles, programs and the start of their class.
METAL, NATIVE = "SurfaceMetal_" + ID, "SurfaceNative_" + ID
# 27.3-0.0.20: TurnipMetal's driver bundle where Metal looks for it.
TURNIP = "SurfaceTurnip_" + ID
TITLE = "Surface X2 Hackintosh " + VERSION

if __name__ == "__main__":
    print(dict(version=VERSION, id=ID, revision=REVISION, metal=METAL, native=NATIVE)[(sys.argv[1:] or ["version"])[0]])

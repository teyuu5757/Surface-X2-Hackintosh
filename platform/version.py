# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""The versions of Version.h, for scripts: python3 platform/version.py [version|id|revision|driver|turnip]"""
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
# The Metal driver has a number of its own: the version in which its files last changed.
DRIVER = _field("SURFACE_DRIVER_ID", r'"(\d+(?:_\d+){4})"')
if [int(n) for n in DRIVER.split("_")] > [int(n) for n in ID.split("_")]:
    raise ValueError("SURFACE_DRIVER_ID is of a version that is still to come")
# TurnipMetal's driver bundle where Metal looks for it (/Library/GPUBundles).
TURNIP = "SurfaceTurnip_" + DRIVER
TITLE = "Surface X2 Hackintosh " + VERSION

if __name__ == "__main__":
    print(dict(version=VERSION, id=ID, revision=REVISION, driver=DRIVER, turnip=TURNIP)[(sys.argv[1:] or ["version"])[0]])

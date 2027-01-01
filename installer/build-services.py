#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Build the ARM64 radio services on macOS. Never mount a volume or run a target executable."""
import argparse
from pathlib import Path
import shlex
import subprocess as sp
import tempfile

import services

HERE = Path(__file__).resolve().parent
BT = HERE.parent / "drivers/bluetooth/bluetool"
TARGET = "arm64-apple-macos15.0"
# Ordered object names from the pinned stage5-wifi wpa_supplicant 2.12 build.
# Use the Apple linker when ld64.lld cannot read the SDK's newer TAPI stubs.
WPA_ORDER = "2275d7b65fbcbf54db66ead881a25a64d2735b479774e47bd475efda3906eef3"


def supplicant_objects(root):
    root = root.resolve()
    lines = (root / "build.log").read_text().splitlines()
    cmd, = [shlex.split(line) for line in lines
            if line.startswith("clang -target ") and "-o wpa_supplicant " in line]
    objects = cmd[cmd.index("-o") + 2:]
    names = [p.partition("/wpa-macos/")[2] for p in objects]
    if (cmd[2] != TARGET or services.sha(("\n".join(names) + "\n").encode()) != WPA_ORDER):
        raise ValueError("Expected the pinned arm64 supplicant object list")
    paths = [(root / name).resolve(strict=True) for name in names]
    if any(root not in p.parents or p.suffix != ".o" or not p.is_file() for p in paths):
        raise ValueError("Unexpected object path")
    return paths


def build(bundle, name, identifier, args):
    dest = bundle / name
    sp.run(["xcrun", "clang", "-target", TARGET, "-o", dest, *args], check=True)
    sp.run(["codesign", "-fs", "-", "--timestamp=none", "-i", identifier, dest], check=True)
    sp.run(["codesign", "--verify", "--strict", dest], check=True)
    if sp.check_output(["lipo", "-archs", dest]).strip() != b"arm64":
        raise ValueError("Unexpected service architecture")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--wpa-objects", type=Path, required=True, help="copy of out/wpa-macos with build.log")
    parser.add_argument("--firmware", type=Path, required=True, help="local WCN7850 hw2.0 inputs with Notice.txt")
    parser.add_argument("--output", type=Path, required=True, help="new local bundle directory")
    args = parser.parse_args()
    objects = supplicant_objects(args.wpa_objects)
    out = args.output.resolve()
    if out.exists() or out.is_symlink():
        raise FileExistsError(out)
    out.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=out.parent) as work:
        bundle = Path(work) / "bundle"
        bundle.mkdir()
        flags = ["-Os", "-Wall", "-Wextra", "-Werror"]
        build(bundle, "x1e-bluetool", "org.x1e.bluetool",
              [*flags, "-fblocks", "-DSURFACE_2076=1", BT / "x1e-bluetool.c"])
        build(bundle, "surface-wifi", "org.surface.wifi", [*flags, HERE.parent / "drivers/wifi/WifiService.c"])
        build(bundle, "x1e-wpa_supplicant", "org.x1e.wifi.supplicant", objects)
        data = services.payload(bundle, args.firmware, BT / "org.x1e.bluetool.plist")
        bundle.rename(out)
    for name, raw in sorted(data.items()):
        print(services.sha(raw), name, sep="  ")


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""The folder that installer/internal/npu.sh installs from:

  npu.py WORK FOLDER USER        the owner's files in FOLDER and what drivers/npu/user/build.sh has made in USER -> WORK/npu

FOLDER has, from Microsoft's driver package for the Surface Pro 2076 (qcnspmcdm8480): the firmware cdsp_dtbs.elf and qccdsp8480.mbn, and of its folder
CDSP fastrpc_shell_unsigned_3, libc++.so.1 and libc++abi.so.1. They are not in this repository and must not be put there."""
import hashlib
from pathlib import Path
import shutil
import struct
import sys

ROOT = Path(__file__).resolve().parents[1]
# Where each has to lie: the places that the X2 keeps for the NPU's processor and its device tree (glymur.dtsi), which the driver fills.
FILES = {"cdsp_dtbs.elf": (0x91900000, 0x80000), "qccdsp8480.mbn": (0x8d900000, 0x4000000)}
# Programs of the NPU, by the generation that they are made for. The audio processor's files of the same names are for V79.
SHELL = ("fastrpc_shell_unsigned_3", "libc++.so.1", "libc++abi.so.1")
MADE = {"libx1e_npu_skel.so": 0x73}
TOOLS = ("libcdsprpc.dylib", "npu-check", "x1e-npu-bench")


def lies(data):
    """The lowest and the highest address of what a 32-bit ELF file loads."""
    if data[:6] != b"\x7fELF\1\1":
        raise ValueError("not an image of a processor")
    first, (size, count) = struct.unpack_from("<I", data, 28)[0], struct.unpack_from("<HH", data, 42)
    parts = [struct.unpack_from("<8I", data, first + size * i) for i in range(count)]
    parts = [(p[3], p[3] + p[5]) for p in parts if p[0] == 1 and p[5] and p[6] >> 24 & 7 != 2]
    return min(p[0] for p in parts), max(p[1] for p in parts)


def prepare(work, folder, user):
    out = work / "npu"
    out.mkdir(parents=True, exist_ok=True)
    for name, (at, room) in FILES.items():
        data = (folder / name).read_bytes()
        low, high = lies(data)
        if low != at or high > at + room:
            raise ValueError(f"{name} is not for this machine: {low:#x} to {high:#x}")
        if name.endswith(".mbn") and b"GLYMUR" not in data:
            raise ValueError(f"{name} is another chip's")
        (out / name).write_bytes(data)
    for name, generation in {**dict.fromkeys(SHELL, 0x81), **MADE}.items():
        data = ((user if name in MADE else folder) / name).read_bytes()
        if data[:6] != b"\x7fELF\1\1" or struct.unpack_from("<H", data, 18)[0] != 164 or struct.unpack_from("<I", data, 36)[0] != generation:
            raise ValueError(f"{name} is not for the NPU, generation {generation:x}")
        (out / name).write_bytes(data)
    for name in TOOLS:
        if (user / name).read_bytes()[:4] != b"\xcf\xfa\xed\xfe":
            raise ValueError(f"{name} is not for macOS")
        shutil.copyfile(user / name, out / name)
        (out / name).chmod(0o755)
    names = sorted([*FILES, *SHELL, *MADE, *TOOLS])
    (out / "npu.sums").write_text("".join(f"{hashlib.sha256((out / n).read_bytes()).hexdigest()}  {n}\n" for n in names))
    shutil.copyfile(ROOT / "installer/internal/npu.sh", out / "npu.sh")
    return len(names)


if __name__ == "__main__":
    print(prepare(*map(Path, sys.argv[1:4])), "files")

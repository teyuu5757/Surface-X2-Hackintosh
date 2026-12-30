#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""The folder that installer/internal/npu.sh installs from:

  npu.py WORK FOLDER        cdsp_dtbs.elf and qccdsp8480.mbn in FOLDER -> WORK/npu

Both are in Microsoft's driver package for the Surface Pro 2076 (qcnspmcdm8480). They are not in this repository and must not be put there."""
import hashlib
from pathlib import Path
import shutil
import struct
import sys

ROOT = Path(__file__).resolve().parents[1]
# Where each has to lie: the places that the X2 keeps for the NPU's processor and its device tree (glymur.dtsi), which the driver fills.
FILES = {"cdsp_dtbs.elf": (0x91900000, 0x80000), "qccdsp8480.mbn": (0x8d900000, 0x4000000)}


def lies(data):
    """The lowest and the highest address of what a 32-bit ELF file loads."""
    if data[:6] != b"\x7fELF\1\1":
        raise ValueError("not an image of a processor")
    first, (size, count) = struct.unpack_from("<I", data, 28)[0], struct.unpack_from("<HH", data, 42)
    parts = [struct.unpack_from("<8I", data, first + size * i) for i in range(count)]
    parts = [(p[3], p[3] + p[5]) for p in parts if p[0] == 1 and p[5] and p[6] >> 24 & 7 != 2]
    return min(p[0] for p in parts), max(p[1] for p in parts)


def prepare(work, folder):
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
    (out / "npu.sums").write_text("".join(f"{hashlib.sha256((out / n).read_bytes()).hexdigest()}  {n}\n" for n in sorted(FILES)))
    shutil.copyfile(ROOT / "installer/internal/npu.sh", out / "npu.sh")
    return len(FILES)


if __name__ == "__main__":
    print(prepare(Path(sys.argv[1]), Path(sys.argv[2])), "files")

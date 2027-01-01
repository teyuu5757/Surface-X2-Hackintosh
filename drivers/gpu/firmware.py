# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Local-only Gen8 payloads. linux-firmware 0364daaa28a266252de482995109d7baff1959e8."""
import hashlib
from pathlib import Path
import struct

IMAGES = {
    "gen80100_gmu.bin": (117596, "dae725872a751eccb73aa563dc2d4aeee3ddcc53805a900783787c329cab4d20"),
    "gen80100_sqe.fw": (119828, "bfcc5193269855bab8961a83425d7ef1f1188e76cd6aee70a5a82f0c1aa7b258"),
    "gen80100_aqe.fw": (31940, "ddaac1eecddd02b03e6f6be28836148dbece8535b87123e40d9a082e2f1a2c88"),
}


def prepare(directory, header=None):
    arrays = []
    for name, (size, digest) in IMAGES.items():
        path = Path(directory) / name
        if not path.is_file() or path.is_symlink() or path.stat().st_size != size:
            raise ValueError("Missing or invalid " + name)
        b = path.read_bytes()
        if len(b) != size or hashlib.sha256(b).hexdigest() != digest:
            raise ValueError("Unexpected " + name)
        if header:
            var = name.split("_")[1][:3]
            words = struct.unpack(f"<{size // 4}I", b)
            lines = [",".join(f"0x{v:08x}u" for v in words[j:j+12])
                     for j in range(0, len(words), 12)]
            arrays.append("alignas(64) static const unsigned " + var + "[] = {\n" +
                          ",\n".join(lines) + "\n};\n")
    if header:
        header.write_text("namespace m7 {\n" + "".join(arrays) + "}\n")
    return {name: digest for name, (_, digest) in IMAGES.items()}

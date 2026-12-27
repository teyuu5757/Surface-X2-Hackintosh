# SPDX-License-Identifier: MIT
"""Local-only Gen8 payloads. linux-firmware 0364daaa28a266252de482995109d7baff1959e8."""
import hashlib
from pathlib import Path
import struct

TRIANGLE = "snap-x285-v1.bin"
WINDOW = "snap-window-v1.bin"
LAYER = "snap-layer-v3.bin"
PROGRAM = "snap-program-v1.bin"
SNAP = {TRIANGLE: "snapTriangle", WINDOW: "snapWindow", LAYER: "snapLayer", PROGRAM: "snapProgram"}
IMAGES = {
    LAYER: (25392, "380cc3d98af3a00a01bd175415900b9a6216b07d2f135fec29e73abac26b8c07"),
    PROGRAM: (32048, "ab53a494acb919f38fa661652143ebc2391387e1b5dc70b0f5b0531e16af0ce9"),
    TRIANGLE: (5484, "1e80bb6e6496724c20e5c93225290ee9e089434cd20132c9b7de5ca21e5f84d9"),
    WINDOW: (15908, "b6796a0188f8493d478f22c43cdb474738ac2fb397580576aa5f37751c5b4a32"),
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
            var = SNAP.get(name) or name.split("_")[1][:3]
            words = struct.unpack(f"<{size // 4}I", b)
            lines = [",".join(f"0x{v:08x}u" for v in words[j:j+12])
                     for j in range(0, len(words), 12)]
            arrays.append("alignas(64) static const unsigned " + var + "[] = {\n" +
                          ",\n".join(lines) + "\n};\n")
    if header:
        header.write_text("#define M7_SNAP_PACKAGE 1\nnamespace m7 {\n" + "".join(arrays) + "}\n")
    return {name: digest for name, (_, digest) in IMAGES.items()}

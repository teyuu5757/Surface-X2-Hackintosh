#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Print the register table of GpuNative.h from the X2 reference driver.

The source is Snapintosh's generated hw_init table (compat/adreno-recover-table.h,
MIT), which follows Linux's x285 catalog. Only what the Surface bring-up does not
program already is taken: the non-context registers of the BR and BV pipes, the
texture filter weights, the CP privilege bits and the register protection.
Interrupt masks, performance counters, clock gating and the ring registers are
left as the bring-up set them.
"""
import re
import sys
from pathlib import Path

SKIP = {0x81c, 0x3c45, 0xa, 0xf800, 0xf801, 0xf802, 0xf803, 0x19e, 0x460, 0x500, 0x8d0, 0x814, 0x2f, 0x58f, 0x8, 0x9d,
        0xae0f, 0x8e09, 0x8e50, 0x8b8, 0x8b4, 0x8b6, 0x62}
# Programmed by GpuTrial.h initCaches(), with values measured on the Surface.
DONE = {(0, 0xf08), (0, 0xf09), (0, 0xae10), (0, 0xae11), (0, 0xe08), (0, 0xe09), (0, 0xe06), (0, 0xe07), (0, 0xf06), (0, 0xf07),
        (0, 0xf04), (0, 0xf05), (0, 0xe11), (0, 0x440), (0, 0x5ec), (0, 0x10), (0, 0x11), (0, 0xb600), (0, 0xb602), (0, 0xe01),
        (0, 0xf01), (0, 0xf02), (0, 0xe12), (0, 0xe10), (1, 0x8702), (1, 0x8600), (1, 0x8f01), (1, 0x8f02)}


def rows(text):
    table = text[text.index("adreno_recover_hw_init["):text.index("adreno_recover_sqe_start")]
    pipe, out = 0, []
    for op, reg, value in re.findall(r"\{ADRENO_RT_(\w+), 0x([0-9a-f]+)u, 0x([0-9a-f]+)u\}", table):
        reg, value = int(reg, 16), int(value, 16)
        if reg == 0x81c:
            pipe = value >> 12
            continue
        if op != "WRITE" or reg in SKIP or pipe > 2 or (pipe, reg) in DONE or 0x800 <= reg <= 0x80a or reg in (0x816, 0x817):
            continue
        out.append((pipe, reg, value))
    # Privilege first, the protected ranges next, and their enable last.
    kind = lambda r: 3 if r[1] == 0x84e else 2 if 0x850 <= r[1] <= 0x8af else 1 if r[1] == 0x84d else 0
    return sorted(out, key=lambda r: (kind(r), out.index(r)))


def render(table):
    lines = ["constexpr NativeReg nativeRegs[]={"]
    for i in range(0, len(table), 4):
        lines.append("    " + " ".join("{%u,0x%04x,0x%08x}," % r for r in table[i:i+4]))
    lines.append("};")
    return "\n".join(lines)


if __name__ == "__main__":
    print(render(rows(Path(sys.argv[1]).read_text())))

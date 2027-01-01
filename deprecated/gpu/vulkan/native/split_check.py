#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""rc24. Reads a capture of the kernel's stand-in and tells, for each frame the
kernel put in the ring, whether it begins where a command buffer of Turnip's
begins: with the CP_BV_BR_COUNT_OPS that Turnip gives once there. A submission
of more than 128 command buffers comes in several frames, and another client's
work may run between them (patches/0003). Prints frames, the longest, and how
many begin elsewhere; fails if any does."""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from pm4_check import Capture, Walk, opcodes, registers


def packets(words, ops):
    i = 0
    while i < len(words):
        head = words[i]
        kind = head >> 28
        n = head & 0x7fff if kind == 7 else head & 0x7f
        yield (ops.get(head >> 16 & 0x7f, '?') if kind == 7 else 'REG'), words[i + 1:i + 1 + n]
        i += 1 + n


def check(path, xml):
    capture = Capture(Path(path).read_bytes())
    ops = opcodes(xml / 'adreno_pm4.xml', 'A8XX')
    walk = Walk(registers(xml / 'a6xx.xml', 'A8XX'), ops)
    out = dict(frames=0, longest=0, inside=0)
    for blocks, streams in capture.submits:
        at, size = streams[0]
        frame = list(packets(walk.words(blocks, at, size), ops))
        calls = [n for n, (op, _) in enumerate(frame) if op == 'CP_INDIRECT_BUFFER']
        out['frames'] += 1
        out['longest'] = max(out['longest'], len(calls) - 1)
        low, high, count = frame[calls[0]][1]
        out['inside'] += 'CP_BV_BR_COUNT_OPS' not in [op for op, _ in packets(walk.words(blocks, low | high << 32, count & 0xfffff), ops)]
    return out


if __name__ == '__main__':
    root = Path(__file__).resolve().parents[3]
    result = check(sys.argv[1], root / 'build/surface-m7/native-route/mesa/src/freedreno/registers/adreno')
    print(' '.join(f'{k}={v}' for k, v in result.items()))
    sys.exit(result['inside'] != 0)

#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Count the 2D reads of a capture that follow a colour cache write-back.

A capture of kmd_host.cpp (see pm4_check.py). In direct rendering the driver
writes the colour cache back (CCU_CLEAN_COLOR) before a 2D copy reads the
image. The copy sees the whole picture only if the driver also waits for idle
in between, and it does so when the application declared that the copy depends
on the drawing. Prints "waited N unwaited M": copies after a write-back with
and without a wait since the last draw.
"""
import argparse
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import pm4_check as P

CCU_CLEAN_COLOR = 0x21


def count(capture, mesa):
    ops = P.opcodes(Path(mesa)/"src/freedreno/registers/adreno/adreno_pm4.xml", "A8XX")
    cap = P.Capture(Path(capture).read_bytes())
    waited = unwaited = 0
    for buffers, entries in cap.submits:
        state = {"clean": False, "wait": False}

        def words(address, n):
            for base, body in buffers.items():
                if base <= address and address+4*n <= base+len(body):
                    return struct.unpack_from("<%dI" % n, body, address-base)
            return ()

        def stream(address, n, depth=0):
            nonlocal waited, unwaited
            data = words(address, n)
            i = 0
            while i < len(data) and depth < 8:
                head = data[i]
                kind = head >> 28
                size = head & 0x7fff if kind == 7 else head & 0x7f
                body = data[i+1:i+1+size]
                name = ops.get(head >> 16 & 0x7f, "") if kind == 7 else ""
                if name.startswith("CP_DRAW"):
                    state.update(clean=False, wait=False)
                elif name.startswith("CP_EVENT_WRITE") and body and body[0] & 0xff == CCU_CLEAN_COLOR:
                    state.update(clean=True, wait=False)
                elif name == "CP_WAIT_FOR_IDLE":
                    state["wait"] = True
                elif name == "CP_BLIT" and state["clean"]:
                    waited += state["wait"]
                    unwaited += not state["wait"]
                    state.update(clean=False, wait=False)
                elif name in ("CP_INDIRECT_BUFFER", "CP_INDIRECT_BUFFER_CHAIN") and size >= 3:
                    stream(body[0] | body[1] << 32, body[2] & 0xfffff, depth+1)
                i += 1+size

        for address, n in entries:
            stream(address, n)
    return waited, unwaited


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("capture")
    ap.add_argument("--mesa", required=True)
    args = ap.parse_args()
    print("waited %d unwaited %d" % count(args.capture, args.mesa))

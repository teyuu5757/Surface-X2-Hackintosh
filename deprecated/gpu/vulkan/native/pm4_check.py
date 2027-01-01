#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Check captured Adreno command streams against Mesa's register description.

Input is a capture of mock_kmd.cpp (Mesa's redump sections). Every submitted
command buffer is walked, with the buffers it calls, and each packet must be
well formed, each opcode known, and each register written must exist for the
A8XX generation. This says that the driver produced a stream this generation
of GPU defines. It does not say that a GPU would draw the right pixels.
"""
import argparse
import collections
import struct
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

NS = "{http://nouveau.freedesktop.org/}"
CHIPS = ["A2XX", "A3XX", "A4XX", "A5XX", "A6XX", "A7XX", "A8XX"]
RD_GPUADDR, RD_CMDSTREAM_ADDR, RD_BUFFER_CONTENTS, RD_CHIP_ID = 3, 6, 12, 14


def applies(variants, chip):
    """Whether an element with this variants attribute exists on CHIP."""
    if not variants:
        return True
    at = CHIPS.index(chip)
    for part in variants.split(","):
        part = part.strip()
        if "-" in part:
            lo, hi = part.split("-", 1)
            if CHIPS.index(lo) <= at <= (CHIPS.index(hi) if hi else len(CHIPS)-1):
                return True
        elif part == chip:
            return True
    return False


def registers(xml, chip):
    """Word offset -> name, for every register of the domain on CHIP."""
    found = {}

    def add(offset, name, words=1):
        for i in range(words):
            found.setdefault(offset+i, name if not i else name+"+%d" % i)

    def walk(node, base, prefix):
        for child in node:
            tag = child.tag.replace(NS, "")
            if tag not in ("reg32", "reg64", "array", "stripe") or not applies(child.get("variants"), chip):
                continue
            offset = base + int(child.get("offset", "0"), 0)
            name = prefix + child.get("name", "")
            if tag == "reg32":
                add(offset, name)
            elif tag == "reg64":
                add(offset, name, 2)
            elif tag == "stripe":
                walk(child, offset, prefix)
            else:
                stride, length = int(child.get("stride", "1"), 0), int(child.get("length", "1"), 0)
                inner = [c for c in child if c.tag.replace(NS, "") in ("reg32", "reg64", "array", "stripe")]
                for i in range(length):
                    if inner:
                        walk(child, offset+i*stride, "%s[%d]." % (name, i))
                    else:
                        add(offset+i*stride, "%s[%d]" % (name, i), stride)

    for domain in ET.parse(xml).getroot().iter(NS+"domain"):
        if domain.get("name") == "A6XX":
            walk(domain, 0, "")
    return found


def opcodes(xml, chip):
    found = {}
    for enum in ET.parse(xml).getroot().iter(NS+"enum"):
        if enum.get("name") == "adreno_pm4_type3_packets":
            for value in enum.iter(NS+"value"):
                if applies(value.get("variants"), chip):
                    found.setdefault(int(value.get("value"), 0), value.get("name"))
    return found


def parity(value):
    return bin(value).count("1") & 1 ^ 1


class Capture:
    def __init__(self, data):
        self.chip = 0
        self.submits = []          # [(buffers, [(address, words)])]
        buffers, entries, pending = {}, [], None
        at = 0
        while at+8 <= len(data):
            kind, size = struct.unpack_from("<II", data, at)
            body = data[at+8:at+8+size]
            if len(body) != size:
                raise ValueError("truncated capture")
            at += 8+size
            if kind == RD_CHIP_ID:
                self.chip = struct.unpack_from("<Q", body)[0]
            elif kind == RD_GPUADDR:
                if entries:
                    # A new submission starts from nothing, as in Mesa's decoder:
                    # the ring is written again and addresses are reused.
                    self.submits.append((buffers, entries))
                    buffers, entries = {}, []
                lo, length, hi = struct.unpack_from("<III", body)
                pending = (lo | hi << 32, length)
            elif kind == RD_BUFFER_CONTENTS:
                if not pending or pending[1] != size:
                    raise ValueError("buffer without an address")
                buffers[pending[0]] = body
                pending = None
            elif kind == RD_CMDSTREAM_ADDR:
                lo, words, hi = struct.unpack_from("<III", body)
                entries.append((lo | hi << 32, words))
        if entries:
            self.submits.append((buffers, entries))


class Walk:
    def __init__(self, regs, ops):
        self.regs, self.ops = regs, ops
        self.packets = self.writes = self.buffers = 0
        self.names = collections.Counter()
        self.opcodes = collections.Counter()
        self.unknown_regs = collections.Counter()
        self.unknown_ops = collections.Counter()
        self.errors = []

    def words(self, buffers, address, count):
        for base, body in buffers.items():
            if base <= address and address+4*count <= base+len(body):
                return struct.unpack_from("<%dI" % count, body, address-base)
        return None

    def stream(self, buffers, address, count, depth=0):
        data = self.words(buffers, address, count)
        if data is None:
            self.errors.append("no buffer for %#x (%d words)" % (address, count))
            return
        if depth > 8:
            self.errors.append("nesting too deep at %#x" % address)
            return
        self.buffers += 1
        i = 0
        while i < count:
            head = data[i]
            kind = head >> 28
            if kind == 7:
                opcode, n = head >> 16 & 0x7f, head & 0x7fff
                good = (head >> 15 & 1) == parity(n) and (head >> 23 & 1) == parity(opcode)
            elif kind == 4:
                offset, n = head >> 8 & 0x7ffff, head & 0x7f
                good = (head >> 7 & 1) == parity(n) and (head >> 27 & 1) == parity(offset)
            else:
                self.errors.append("no packet at %#x: %08x" % (address+4*i, head))
                return
            if not good or i+1+n > count:
                self.errors.append("malformed packet at %#x: %08x" % (address+4*i, head))
                return
            body = data[i+1:i+1+n]
            self.packets += 1
            if kind == 4:
                for k in range(n):
                    name = self.regs.get(offset+k)
                    self.writes += 1
                    if name:
                        self.names[name] += 1
                    else:
                        self.unknown_regs[offset+k] += 1
            else:
                name = self.ops.get(opcode)
                if name:
                    self.opcodes[name] += 1
                else:
                    self.unknown_ops[opcode] += 1
                if name == "CP_CONTEXT_REG_BUNCH":
                    # Pairs of a register and its value.
                    if n & 1:
                        self.errors.append("odd register bunch at %#x" % (address+4*i))
                    for k in range(0, n-1, 2):
                        reg = self.regs.get(body[k])
                        self.writes += 1
                        if reg:
                            self.names[reg] += 1
                        else:
                            self.unknown_regs[body[k]] += 1
                if name in ("CP_INDIRECT_BUFFER", "CP_INDIRECT_BUFFER_CHAIN") and n >= 3:
                    self.stream(buffers, body[0] | body[1] << 32, body[2] & 0xfffff, depth+1)
                elif name == "CP_SET_DRAW_STATE":
                    for g in range(0, n-2, 3):
                        words, where = body[g] & 0xffff, body[g+1] | body[g+2] << 32
                        if words and where and not body[g] & 0x60000:      # neither group disabled
                            self.stream(buffers, where, words, depth+1)
                elif name == "CP_START_BIN" and n >= 4 and body[3]:
                    self.stream(buffers, body[1] | body[2] << 32, body[3], depth+1)
            i += 1+n


def check(capture, registers_xml, pm4_xml, chip="A8XX"):
    cap = Capture(Path(capture).read_bytes())
    walk = Walk(registers(registers_xml, chip), opcodes(pm4_xml, chip))
    for buffers, entries in cap.submits:
        for address, words in entries:
            walk.stream(buffers, address, words)
    return cap, walk


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("capture")
    ap.add_argument("--mesa", required=True, help="Mesa source tree of the driver that made the capture")
    ap.add_argument("--top", type=int, default=12)
    ap.add_argument("--chip", default="A8XX", choices=CHIPS, help="generation to check against")
    args = ap.parse_args()
    reg_dir = Path(args.mesa)/"src/freedreno/registers/adreno"
    cap, walk = check(args.capture, reg_dir/"a6xx.xml", reg_dir/"adreno_pm4.xml", args.chip)
    print("chip %#x, %d submissions, %d command buffers walked" % (cap.chip, len(cap.submits), walk.buffers))
    print("%d packets, %d register writes to %d distinct registers" % (walk.packets, walk.writes, len(walk.names)))
    print("opcodes:", ", ".join("%s=%d" % kv for kv in walk.opcodes.most_common(args.top)))
    print("registers:", ", ".join("%s=%d" % kv for kv in walk.names.most_common(args.top)))
    for offset, n in sorted(walk.unknown_regs.items()):
        print("UNKNOWN register %#06x written %d times" % (offset, n))
    for opcode, n in sorted(walk.unknown_ops.items()):
        print("UNKNOWN opcode %#04x used %d times" % (opcode, n))
    for line in walk.errors[:20]:
        print("ERROR", line)
    bad = bool(walk.unknown_regs or walk.unknown_ops or walk.errors or not walk.packets)
    print("FAIL" if bad else "PASS every packet is well formed and names a register of %s or a known opcode" % args.chip)
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())

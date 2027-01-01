# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
import struct
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "drivers/gpu/native"))
import pm4_check

XML = '''<?xml version="1.0" encoding="UTF-8"?>
<database xmlns="http://nouveau.freedesktop.org/">
<enum name="adreno_pm4_type3_packets" varset="chip">
 <value name="CP_NOP" value="0x10"/>
 <value name="CP_INDIRECT_BUFFER" value="0x3f"/>
 <value name="CP_SET_DRAW_STATE" value="0x43" variants="A4XX-"/>
 <value name="CP_CONTEXT_REG_BUNCH" value="0x5c" variants="A5XX-"/>
 <value name="CP_OLD" value="0x22" variants="A5XX"/>
</enum>
<domain name="A6XX" width="32">
 <reg32 offset="0x0100" name="PLAIN"/>
 <reg64 offset="0x0200" name="WIDE" variants="A8XX-"/>
 <reg32 offset="0x0300" name="OLD" variants="A6XX-A7XX"/>
 <array offset="0x0400" name="SLOT" stride="2" length="3" variants="A8XX">
  <reg32 offset="0" name="A"/><reg32 offset="1" name="B" variants="A7XX"/>
 </array>
 <array offset="0x0500" name="FLAT" stride="1" length="4"/>
</domain>
</database>'''


def parity(v):
    return bin(v).count("1") & 1 ^ 1


def t7(opcode, *body):
    n = len(body)
    return [0x70000000 | n | parity(n) << 15 | opcode << 16 | parity(opcode) << 23, *body]


def t4(offset, *body):
    n = len(body)
    return [0x40000000 | n | parity(n) << 7 | offset << 8 | parity(offset) << 27, *body]


def capture(buffers, entries, chip=0x44070031):
    out = struct.pack("<IIQ", 14, 8, chip)
    for address, words in buffers.items():
        body = struct.pack("<%dI" % len(words), *words)
        out += struct.pack("<IIIII", 3, 12, address & 0xffffffff, len(body), address >> 32)
        out += struct.pack("<II", 12, len(body)) + body
    for address, words in entries:
        out += struct.pack("<IIIII", 6, 12, address & 0xffffffff, words, address >> 32)
    return out


class Pm4(unittest.TestCase):
    def run_check(self, buffers, entries, chip="A8XX"):
        with tempfile.TemporaryDirectory() as d:
            (Path(d) / "db.xml").write_text(XML)
            (Path(d) / "cap.rd").write_bytes(capture(buffers, entries))
            return pm4_check.check(Path(d) / "cap.rd", Path(d) / "db.xml", Path(d) / "db.xml", chip)[1]

    def test_registers_by_generation(self):
        with tempfile.TemporaryDirectory() as d:
            (Path(d) / "db.xml").write_text(XML)
            a8 = pm4_check.registers(Path(d) / "db.xml", "A8XX")
            a7 = pm4_check.registers(Path(d) / "db.xml", "A7XX")
        self.assertEqual(a8[0x100], "PLAIN")
        self.assertEqual((a8[0x200], a8[0x201]), ("WIDE", "WIDE+1"))
        self.assertNotIn(0x300, a8)
        self.assertEqual(a7[0x300], "OLD")
        self.assertNotIn(0x200, a7)
        self.assertEqual([a8.get(0x400+i) for i in range(6)], ["SLOT[0].A", None, "SLOT[1].A", None, "SLOT[2].A", None])
        self.assertNotIn(0x400, a7)
        self.assertEqual(a8[0x503], "FLAT[3]")
        self.assertTrue(pm4_check.applies("A6XX-A7XX,A8XX", "A8XX") and not pm4_check.applies("A6XX", "A8XX"))

    def test_walk(self):
        inner = t4(0x200, 1, 2) + t7(0x10)
        state = t4(0x500, 7)
        main = (t4(0x100, 5) + t7(0x3f, 0x2000, 1, len(inner)) + t7(0x5c, 0x400, 9, 0x402, 9) +
                t7(0x43, len(state), 0x3000, 1, len(state) | 0x20000, 0x9000, 9))
        base = 0x100000000
        buffers = {base+0x1000: main, base+0x2000: inner, base+0x3000: state}
        walk = self.run_check(buffers, [(base+0x1000, len(main))])
        self.assertFalse(walk.errors or walk.unknown_regs or walk.unknown_ops)
        self.assertEqual((walk.buffers, walk.packets, walk.writes), (3, 7, 6))
        self.assertEqual(walk.names["SLOT[1].A"], 1)
        # The same stream is not valid for the generation before.
        old = self.run_check(buffers, [(base+0x1000, len(main))], "A7XX")
        self.assertEqual(set(old.unknown_regs), {0x200, 0x201, 0x400, 0x402})

    def test_refused(self):
        base = 0x100000000
        for words, what in ((t4(0x300, 1), "register"), (t4(0x401, 1), "register"), (t7(0x22), "opcode"),
                            (t7(0x5c, 0x777, 0), "register"), ([0x12345678], "error"),
                            (t4(0x100, 1)[:1], "error"), ([t4(0x100, 1)[0] ^ 0x80, 1], "error"),
                            (t7(0x3f, 0x9000, 1, 4), "error"), (t7(0x5c, 0x100), "error")):
            walk = self.run_check({base: list(words)}, [(base, len(words))])
            got = "register" if walk.unknown_regs else "opcode" if walk.unknown_ops else "error" if walk.errors else "none"
            self.assertEqual(got, what, words)
        walk = self.run_check({base: t4(0x100, 1)}, [(base+0x8000, 2)])
        self.assertTrue(walk.errors)


class Interface(unittest.TestCase):
    def test_copy_of_upstream_header(self):
        here = Path(__file__).resolve().parents[2] / "drivers/gpu"
        upstream = here.parents[1] / "third_party/snapdragon-hackintosh/stage1-kc/native-gpu/NativeAdrenoABI.h"
        self.assertEqual((here / "NativeAdrenoABI.h").read_bytes(), upstream.read_bytes())

    def test_register_table_is_generated(self):
        here = Path(__file__).resolve().parents[2] / "drivers/gpu"
        source = here.parents[1] / "refs/Snapintosh_Snapintosh/compat/adreno-recover-table.h"
        if not source.exists():
            self.skipTest("reference checkout absent")
        sys.path.insert(0, str(here / "native"))
        import gen_init
        table = gen_init.rows(source.read_text())
        self.assertEqual(len(table), 111)
        self.assertIn(gen_init.render(table), (here / "GpuNative.h").read_text())
        # Privilege, then the protected ranges, then their enable.
        kinds = [3 if r[1] == 0x84e else 2 if 0x850 <= r[1] <= 0x8af else 1 if r[1] == 0x84d else 0 for r in table]
        self.assertEqual(kinds, sorted(kinds))
        self.assertEqual(kinds.count(1), 2)
        self.assertEqual(kinds.count(2), 54)
        self.assertEqual(kinds.count(3), 2)


if __name__ == "__main__":
    unittest.main()

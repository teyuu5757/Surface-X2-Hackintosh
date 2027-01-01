# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""What power_report.py makes of the power chip's record."""
from pathlib import Path
import runpy
import unittest

ROOT = Path(__file__).resolve().parents[2]
REPORT = runpy.run_path(str(ROOT / "diagnostics/power_report.py"))


def pages(entries, wrapped=0):
    """A record of two pages with ENTRIES the newest at the end; WRAPPED bytes further on, as after many starts."""
    size = REPORT["SIZE"]
    ring = bytearray(2 * size)
    at = wrapped % len(ring)
    for e in entries:
        for b in e:
            ring[at] = b
            at = (at + 1) % len(ring)
    made = {}
    for i in range(2):
        page = bytearray(256)
        page[0x45], page[0x46], page[0x47] = 1, 0x4b + at % size, at // size
        page[0x4b:0xc0] = ring[i * size:(i + 1) * size]
        made[0x74 + i] = page
    return made


def lines(made):
    out = []
    for page, data in made.items():
        for at in range(0, 256, 32):
            words = " ".join(f"w{i}={int.from_bytes(data[at + 4 * i:at + 4 * i + 4], 'little')}" for i in range(8))
            out.append(f"Surface M61 powerdata page={page} at={at} {words}")
    return "\n".join(out + ["Surface M61 powerbus why=0 arbiter=2147811328 count=300 pages=2 us=900"]) + "\n"


START = [(1, 0x01, 0, 0x87), (1, 0x05, 0, 0x7f), (1, 0x0d, 0, 0), (1, 0x20, 0, 0), (1, 0x0e, 0, 0)]


class Power(unittest.TestCase):
    def test_record(self):
        low = [(0, 0x09, 0, 1 << 6), (4, 0x07, 0, 7), *START]                 # the system's voltage broke down
        rail = [(3, 0x06, 0x41, 0xd0), (4, 0x07, 0, 7), *START]               # one regulator gave too much
        far = [(0, 0x09, 0, 0), (0, 0x13, 1 << 4, 0), (4, 0x0c, 0, 1 << 5), *START]
        wanted = [(3, 0x06, 0, 0x84), (4, 0x07, 0, 7), *START]                # the processor asked for it
        for shift in (0, 90, 200, 233):
            got = REPORT["journal"](lines(pages(START + low + rail + far + wanted, shift)))
            self.assertTrue(got["record"])
            serious = [s["serious"] for s in got["starts"]]
            self.assertEqual(serious, [[], ["main chip: voltage too low"], ["reset by: chip 4: too much current"],
                                       ["chip 4: watchdog", "deepest reset: watchdog"], []], shift)
            self.assertIn("on: reset by: the processor let go (PS_HOLD)", got["starts"][-1]["entries"])
            self.assertEqual(got["bus"]["reason"], "read")
        # More than the ring holds: the newest stay, and the first of them may be the end of an entry's start.
        got = REPORT["journal"](lines(pages(START * 9 + low, 0)))
        self.assertEqual(got["starts"][-1]["serious"], ["main chip: voltage too low"])
        # Pages that are something else are shown as they are.
        odd = REPORT["journal"](lines({0x74: bytearray(range(256))}))
        self.assertFalse(odd["record"])
        self.assertIn("0x74", odd["raw"])
        self.assertEqual(REPORT["journal"]("Surface M61 powerbus why=16 arbiter=0 count=0 pages=0 us=0\n")["bus"]["reason"], "last-start-ended-here")


if __name__ == "__main__":
    unittest.main()

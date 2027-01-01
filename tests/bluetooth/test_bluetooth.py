# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""The serial line to the Bluetooth controller: its speed, and reading while something is sent."""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[1] / "diagnostics"))
import report


class Bluetooth(unittest.TestCase):
    def build(self, name):
        with tempfile.TemporaryDirectory() as scratch:
            test = Path(scratch) / name
            subprocess.run(["clang++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                            "-fno-sanitize-recover=all", HERE / (name + ".cpp"), "-o", test], check=True)
            subprocess.run([test], check=True, timeout=60)

    def test_speed(self):
        self.build("speed")

    def test_line(self):
        self.build("line")

    def test_the_service(self):
        """27.3-1.1.3: Bluetooth came up 5.7 s after bluetoothd had asked for the service in vain; three of them were a fixed wait."""
        with tempfile.TemporaryDirectory() as scratch:
            test = Path(scratch) / "bluetool"
            subprocess.run(["clang", "-std=gnu11", "-O1", "-Wall", "-Wextra", "-Werror", "-fblocks", "-fsanitize=address,undefined", "-fno-sanitize-recover=all", HERE / "bluetool.c", "-o", test], check=True)
            self.assertIn("PASS", subprocess.run([test], check=True, capture_output=True, text=True, timeout=60).stdout)

    def test_journal(self):
        wake = "btwake phase=2 rang=120 missed=0 empty=3 rounds=118 code=0 config=a002"
        self.assertEqual(report.decode("Surface M61 " + wake)[1]["rang"], 120)
        speed = "btspeed now=3200000 found=115200 answer=1 reset=2 changed=1 refused=0 resets=4 lost=0 garbage=0 tx=16 rx=16"
        self.assertEqual(report.decode("Surface M61 " + speed)[1]["after_reset"], "falls-after-the-answer")
        flow = "btflow wakes=2 deaf=0 stuck=0 longest=5000 air=2 quiet=1"
        self.assertEqual(report.decode("Surface M61 " + flow)[1]["air"], 2)
        for bad in (speed.replace("now=3200000", "now=9600"), speed.replace("reset=2", "reset=4"), flow.replace("air=2", "air=4")):
            self.assertIsNone(report.decode("Surface M61 " + bad))


if __name__ == "__main__":
    unittest.main()

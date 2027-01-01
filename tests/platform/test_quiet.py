# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""How often the loops look that cannot be told (platform/QuietPace.h), and the sleep of those that can (platform/LineWake.h)."""
from pathlib import Path
import subprocess
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]


class Quiet(unittest.TestCase):
    def run_host(self, name):
        with tempfile.TemporaryDirectory() as scratch:
            test = Path(scratch) / name
            subprocess.run(["clang++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                            "-fno-sanitize-recover=all", HERE / (name + ".cpp"), "-o", test], check=True)
            subprocess.run([test], check=True, timeout=60)

    def test_pace(self):
        self.run_host("quiet")

    def test_wake(self):
        self.run_host("wake")

    def test_used(self):
        """Every loop that has been slowed down still takes its rest from the rule."""
        for name, words in {"drivers/usb/SurfaceHost.cpp": "IOSleep(surface6::usbRest(regs, state.ports,",
                            "drivers/bluetooth/BluetoothDriver.h": "quiet.rest(uptimeMs(), moved)",
                            "drivers/npu/SurfaceNpu.cpp": "quiet.rest(unsigned(now), h.open && made != asked)",
                            "drivers/gpu/GpuTrial.h": "quiet.rest(now/1000,worked)"}.items():
            self.assertIn(words, (ROOT / name).read_text(), name)


if __name__ == "__main__":
    unittest.main()

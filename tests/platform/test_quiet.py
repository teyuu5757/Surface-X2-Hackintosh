# SPDX-License-Identifier: BSD-2-Clause-Patent
"""How often the loops look that cannot be told (platform/QuietPace.h)."""
from pathlib import Path
import subprocess
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]


class Quiet(unittest.TestCase):
    def test_pace(self):
        with tempfile.TemporaryDirectory() as scratch:
            test = Path(scratch) / "quiet"
            subprocess.run(["clang++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                            "-fno-sanitize-recover=all", HERE / "quiet.cpp", "-o", test], check=True)
            subprocess.run([test], check=True, timeout=60)

    def test_used(self):
        """Every loop that has been slowed down still takes its rest from the rule."""
        for name, words in {"drivers/usb/SurfaceHost.cpp": "IOSleep(surface6::usbRest(regs, state.ports,",
                            "drivers/bluetooth/BluetoothDriver.h": "quiet.rest(uptimeMs(), moved)",
                            "drivers/npu/SurfaceNpu.cpp": "quiet.rest(unsigned(now), h.open && made != asked)",
                            "drivers/gpu/GpuTrial.h": "quiet.rest(now/1000,worked)"}.items():
            self.assertIn(words, (ROOT / name).read_text(), name)


if __name__ == "__main__":
    unittest.main()

# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""An external display's way through the display engine leaves the panel's alone."""
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class Screen(unittest.TestCase):
    def test_pipe(self):
        """Four modes on both sockets: every register is one of ours and exists, and at the end all is free again."""
        with tempfile.TemporaryDirectory() as work:
            subprocess.run(["clang++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter", "-Wno-unused-function", "-fsanitize=address,undefined",
                            "-fno-sanitize-recover=all", str(ROOT / "tests/display/screen.cpp"), "-o", f"{work}/screen"], check=True)
            done = subprocess.run([f"{work}/screen"], capture_output=True, text=True, timeout=60)
            self.assertEqual((done.returncode, done.stdout), (0, "screen: 8 modes, 56 places of the pointer, 8 refusals\n"), done.stderr)

    def test_loader(self):
        """The loader's piece is as large as the pictures' driver takes it for, comes after the check of the pages, and is nobody else's."""
        ram = (ROOT / "platform/handoff/WifiRam.h").read_text()
        reserve = (ROOT / "platform/handoff/WifiReserve.h").read_text()
        self.assertIn("#define M7_SCREEN_STORE (128u<<20)", ram)
        self.assertLess(reserve.index("M6WifiRamMap(Ram,Address"), reserve.index("Ram->screenBase=A"))
        self.assertIn("AllocateAddress,EfiReservedMemoryType,M7_SCREEN_STORE>>12", reserve)
        self.assertIn("p+length>ram->screenBase", ram)

    def test_two_drivers(self):
        """What one driver calls the other one gives, and only the panel's display makes a second one."""
        text = re.sub(r"//[^\n]*", "", (ROOT / "drivers/display/SurfaceDisplay.cpp").read_text())
        for name in ("begin", "online", "end"):
            self.assertIn(f"s->screen.{name} = ", text)
        self.assertEqual(text.count("makeFar(provider);"), 1)
        self.assertLess(text.index("if (far) return startFar(provider);"), text.index("makeFar(provider);"))
        # The lock is there before WindowServer can come with a pointer for a display that is not there yet.
        begin = text[text.index("bool SurfaceDisplay::startFar("):]
        self.assertLess(begin.index("far->ready()"), begin.index("IOMobileFramebufferLegacy::start(provider)"))


if __name__ == "__main__":
    unittest.main()

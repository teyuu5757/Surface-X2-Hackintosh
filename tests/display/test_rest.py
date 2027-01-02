# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""The panel sleeps while the display is dark, and has its picture again whenever it is lit."""
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class Rest(unittest.TestCase):
    def test_panel(self):
        """Dark and lit again at once, a trial of ten seconds, a panel that does not learn, clocks that stand, the end of the system in the dark."""
        with tempfile.TemporaryDirectory() as work:
            subprocess.run(["clang++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            str(ROOT / "tests/display/rest.cpp"), "-o", f"{work}/rest"], check=True)
            done = subprocess.run([f"{work}/rest"], capture_output=True, text=True, timeout=60)
            self.assertEqual((done.returncode, done.stdout), (0, "rest: 427 cases\n"), done.stderr)

    def test_order(self):
        """Off after every start; the panel has its picture before the GPU's driver hears that the display is lit, and sleeps only when all else is done."""
        rest = (ROOT / "drivers/display/PanelRest.h").read_text()
        self.assertIn("unsigned wanted = 0,", rest)
        text = re.sub(r"//[^\n]*", "", (ROOT / "drivers/display/SurfaceDisplay.cpp").read_text())
        power = text[text.index("IOReturn SurfaceDisplay::do_power_state_change_gated()"):]
        power = power[:power.index("\n}\n")]
        self.assertLess(power.index("panelRest->turn(false)"), power.index("transfers.powered("))
        self.assertLess(power.index("scan.goOut()"), power.index("panelRest->turn(true)"))
        self.assertLess(power.index("SurfacePanel::power(enabled)"), power.index("panelRest->turn(true)"))
        self.assertIn("if (panelRest) panelRest->end();", text)
        # Nobody changes the timing in the dark while the panel is on its way to sleep.
        for name in ("switchRate(unsigned to, bool force)", "proveStill()"):
            body = text[text.index(f"unsigned SurfaceDisplay::{name}"):]
            self.assertIn("PanelRestDriver::Awake awake(panelRest);", body[:body.index("\n}\n")], name)


if __name__ == "__main__":
    unittest.main()

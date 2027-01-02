# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""The charge limit, from macOS's setting to the SAM."""
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
from diagnostics import report


class ChargeLimit(unittest.TestCase):
    def test_rules(self):
        with tempfile.TemporaryDirectory() as folder:
            tool = Path(folder) / "t"
            subprocess.run(["clang++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            str(Path(__file__).with_name("charge_limit.cpp")), "-o", str(tool)], check=True)
            self.assertIn("PASS", subprocess.run([str(tool)], check=True, stdout=subprocess.PIPE, text=True, timeout=60).stdout)

    def test_switch(self):
        """Nothing is sent before the first answer is on the disk, root can forbid it, and the SAM's link has no other form of these two commands."""
        smc, sam, driver = ((ROOT / p).read_text() for p in ("drivers/battery/SurfaceSMC.h", "platform/sam/Sam.h", "platform/sam/SurfaceSAM.cpp"))
        self.assertIn("inline unsigned may = 1;", smc)
        self.assertEqual((sam.count("0x0a, 0}"), sam.count("0x09, 0}"), sam.count("setChargeWay"), driver.count("setChargeWay")), (1, 1, 1, 1))
        self.assertIn("if (percent && (percent < 50 || percent > 80)) return Rejected;", sam)
        self.assertIn("c.step(io, w, may, kept, surface6::uptimeMs())", driver)
        self.assertIn("charge::desk.answer(q, c, may, kept);", driver)
        self.assertIn("IOSleep(ms < 60000 ? 250 : 5000)", driver)
        # Every function that Apple's two classes have is answered by ours.
        self.assertIn("if (r.apply && !charge::desk.want(r.percent, r.flags, [](unsigned ms) { IOSleep(ms); })) return kIOReturnNotReady;", smc)
        declared = re.findall(r"virtual \S+ \*?(\w+)\(", (ROOT / "drivers/battery/AppleSmcABI.h").read_text())
        self.assertEqual(len(declared), 311 - 272)
        for name in declared:
            self.assertRegex(smc, rf"\b{name}\([^;{{]*\) override")

    def test_journal(self):
        line = "Surface M61 chargelimit state=1 ways=3 way=1 former=0 percent=80 asked=1 wish=80 wishflags=0 may=1 kept=1 sent=1 off=0 error=0 status=0 at=9000"
        self.assertEqual(report.decode(line)[1]["percent"], 80)


if __name__ == "__main__":
    unittest.main()

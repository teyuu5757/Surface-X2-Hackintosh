# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""A machine that is not restarted for weeks: uptimeMs() begins again after 49.7 days, so it is good for differences and for nothing else (platform/Timeline.h)."""
from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parents[2]
MS = r"(?:surface6::)?uptimeMs\(\)"
# What must not be: kept in 64 bits, added to, or compared with a moment. A fixed number is another matter: after 49.7 days such a start is there again for as long, and each of these was looked at.
WRONG = (rf"uint64_t\s+\w+\s*=\s*{MS}", rf"{MS}\s*\+(?!\+)", rf"\+\s*{MS}", rf"{MS}\s*[<>]=?\s*[a-zA-Z_]", rf"[a-zA-Z_\])]\s*[<>]=?\s*{MS}(?!\s*-)")
EARLY = {("drivers/usb4/SurfaceUSB4.cpp", "early"): "the driver's own start, once"}


def code(file):
    return re.sub(r"//.*|/\*.*?\*/", "", file.read_text(errors="replace"))


class Clocks(unittest.TestCase):
    def test_only_differences(self):
        found = []
        for folder in ("drivers", "platform", "diagnostics"):
            for file in (ROOT / folder).rglob("*"):
                if file.suffix not in (".h", ".cpp", ".inc") or file.name == "Timeline.h":
                    continue
                for line in code(file).splitlines():
                    for pattern in WRONG:
                        if re.search(pattern, line) and not any(str(file.relative_to(ROOT)) == f and word in line for f, word in EARLY):
                            found.append(f"{file.relative_to(ROOT)}: {line.strip()[:110]}")
        self.assertEqual(found, [])

    def test_sixty_days(self):
        """What was wrong in the NPU's driver: a report every ten minutes, looked for with the two clocks."""
        def reports(bits):
            said, due = 0, 60000
            for now in range(0, 60 * 86400 * 1000, 1000):
                if now % (1 << bits) >= due:
                    said, due = said + 1, now % (1 << bits) + 600000
            return said
        self.assertEqual((reports(32), reports(64)), (7159, 8640))
        self.assertIn("const auto ms = [] { return surface6::uptimeUs() / 1000; };", (ROOT / "drivers/npu/SurfaceNpu.cpp").read_text())


if __name__ == "__main__":
    unittest.main()

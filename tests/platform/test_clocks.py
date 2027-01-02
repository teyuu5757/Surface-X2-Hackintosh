# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""A machine that is not restarted for weeks: uptimeMs() begins again after 49.7 days, so it is good for differences and for nothing else (platform/Timeline.h)."""
from pathlib import Path
import re
import subprocess
import tempfile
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

    def test_one_instruction_to_a_line(self):
        """A semicolon begins a comment for Apple's assembler, and the kernel's drivers are made with it: of "isb; mrs %0, cntpct_el0" only the isb was left, and the battery was never looked at in a sleep
        (27.3-1.1.22, found on the machine). So none stands in an instruction's text, and both clocks are compiled here and have to read the counter."""
        found = []
        for folder in ("drivers", "platform", "diagnostics"):
            for file in (ROOT / folder).rglob("*"):
                if file.suffix not in (".h", ".cpp", ".inc", ".c", ".m", ".mm"):
                    continue
                text = file.read_text(errors="replace")
                for at in re.finditer(r"\b(?:__asm__|asm)\b(?:\s+(?:volatile|__volatile__))?\s*\(", text):
                    words = re.match(r"\s*(?:R\"\((.*?)\)\"|((?:\s*\"(?:[^\"\\]|\\.)*\")+))", text[at.end():], re.S)
                    if words and ";" in re.sub(r"//.*", "", words[1] or words[2]):
                        found.append(f"{file.relative_to(ROOT)}: {words[0].strip()[:90]}")
        self.assertEqual(found, [])
        for name in ("drivers/buttons/SurfaceButtons.cpp", "platform/sam/SurfaceSAM.cpp"):
            line, = [one for one in (ROOT / name).read_text().splitlines() if "uint64_t counter()" in one]
            with tempfile.TemporaryDirectory() as folder:
                made = Path(folder) / "clock.o"
                subprocess.run(["clang++", "-O2", "-target", "arm64-apple-macos14", "-xc++", "-c", "-", "-o", made], check=True, text=True,
                               input="#include <stdint.h>\n" + line.replace("static ", "") + "\n")
                words = {int.from_bytes(made.read_bytes()[i:i + 4], "little") & 0xffffffe0 for i in range(0, made.stat().st_size - 3, 4)}
            self.assertIn(0xd53be020, words, name)          # mrs x, cntpct_el0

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

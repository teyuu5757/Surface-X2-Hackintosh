# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""A machine that is not restarted for weeks: uptimeMs() begins again after 49.7 days, so it is good for differences and for nothing else (platform/Timeline.h)."""
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "kernel"))
import collection
MS = r"(?:surface6::)?uptimeMs\(\)"
# What must not be: kept in 64 bits, added to, or compared with a moment. A fixed number is another matter: after 49.7 days such a start is there again for as long, and each of these was looked at.
WRONG = (rf"uint64_t\s+\w+\s*=\s*{MS}", rf"{MS}\s*\+(?!\+)", rf"\+\s*{MS}", rf"{MS}\s*[<>]=?\s*[a-zA-Z_]", rf"[a-zA-Z_\])]\s*[<>]=?\s*{MS}(?!\s*-)")
EARLY = {("drivers/usb4/SurfaceUSB4.cpp", "early"): "the driver's own start, once"}


def code(file):
    return re.sub(r"//.*|/\*.*?\*/", "", file.read_text(errors="replace"))


SOURCES = (".h", ".hpp", ".cpp", ".c", ".inc", ".m", ".mm")
STATEMENT = re.compile(r"\b(?:__asm__|__asm|asm)\b(?:\s+(?:volatile|__volatile__|__volatile|inline|goto))*\s*\(")
PIECE = re.compile(r'\s*(?:(?://[^\n]*|/\*.*?\*/|\\\n)\s*)*(?:R"(\w*)\((.*?)\)\1"|"((?:[^"\\\n]|\\.)*)"|[A-Za-z_]\w*(?:\([^()]*\))?)', re.S)
# A string elsewhere, for a macro that ends in a statement: two instructions that are no words of a sentence.
OPS = r"(?:isb|dsb|dmb|mrs|msr|ldr|str|ldp|stp|wfi|wfe|hvc|smc|tlbi)"
LOOSE = re.compile(rf'"((?:[^"\\\n]|\\.)*;\s*{OPS}\b(?:[^"\\\n]|\\.)*|(?:[^"\\\n]|\\.)*\b{OPS}\b[^";\n]*;(?:[^"\\\n]|\\.)*)"')


def instructions(text):
    """The text of every asm statement, its pieces put together, and strings that look like one."""
    for start in STATEMENT.finditer(text):
        if re.match(r"\s*(?://|\*)", text[text.rfind("\n", 0, start.start()) + 1:]):
            continue
        at, whole = start.end(), ""
        while piece := PIECE.match(text, at):
            whole += piece[2] or piece[3] or ""
            at = piece.end()
        yield whole
    for line in text.splitlines():
        if not re.match(r"\s*(?://|\*)", line):
            yield from (loose[1] for loose in LOOSE.finditer(line))


def several(text):
    return ";" in re.sub(r"//[^\n]*", "", text.replace("\\n", "\n"))


def added(path):
    return "\n".join(line[1:] for line in path.read_text(errors="replace").splitlines() if line.startswith("+") and not line.startswith("+++"))


def reads_counter(line):
    """Whether the function in LINE has mrs x, cntpct_el0 in it once it is compiled."""
    with tempfile.TemporaryDirectory() as folder:
        made = Path(folder) / "clock.o"
        subprocess.run(["clang++", "-O2", "-Wno-uninitialized", "-target", "arm64-apple-macos14", "-xc++", "-c", "-", "-o", made], check=True, text=True,
                       input="#include <stdint.h>\n" + line.replace("static ", "") + "\n")
        data = made.read_bytes()
    return 0xd53be020 in {int.from_bytes(data[i:i + 4], "little") & 0xffffffe0 for i in range(0, len(data) - 3, 4)}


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
        """A semicolon begins a comment for Apple's assembler, and everything for the kernel is made with it: of "isb; mrs %0, cntpct_el0" only the isb was left, and the battery was never looked at in a
        sleep (27.3-1.1.22, found on the machine). So none stands in the text of an instruction, in all that the collection is made of: the drivers with every file that they include, borrowed ones too, the lines
        that our patches add to the GPU's, the radio's and the video unit's sources, and those that they add to the kernel."""
        parts = [name for names in collection.PARTS.values() for name in names]
        video = [f"{collection.UPSTREAM}native-video/{name}" for name in ("X1EVideoParavirt.h", "X1EVideoParavirtAbi.h", "X1EVpu33Decoder.h", "X1EVpu33DecFixture.h")]
        more = [str(path.relative_to(ROOT)) for path in collection.DESKTOP_DRIVERS.values()] + ["drivers/display/SurfacePanel.cpp", "drivers/gpu/SurfaceGPU.cpp"]
        names = {*collection.TABLET.values(), *collection.UNITS.values(), *parts, *video, *more}
        names |= set(collection.included(names))
        self.assertGreater(len(names), 300)
        # What no driver includes by its name, and what runs on the Surface beside the kernel.
        for folder in ("drivers", "platform", "diagnostics", "userspace", "kernel"):
            names |= {str(path.relative_to(ROOT)) for path in (ROOT / folder).rglob("*") if path.suffix in SOURCES}
        seen, found = 0, []
        for name in sorted(names):
            path = ROOT / name
            if path.is_file():
                statements = list(instructions(path.read_text(errors="replace")))
                seen += len(statements)
                found += [f"{name}: {text}" for text in statements if several(text)]
        self.assertGreater(seen, 150)
        self.assertEqual(found, [])
        script = (ROOT / "kernel/prepare-kernel.sh").read_text()
        found = set()
        for path in (ROOT / "drivers").rglob("*.patch"):
            if any(several(text) for text in instructions(added(path))):
                found.add(path.name)
        for path in (ROOT / "kernel/patches").rglob("*.patch"):
            if path.stem in script and any(several(text) for text in instructions(added(path))):
                found.add(path.name)
        # The wait after a crash (x1e-panic-wait) has it: our kernel restarts at once. To be taken out of here with the repair of the kernel.
        self.assertEqual(found, {"0002-x1e-psci-halt-and-reset-after.patch"})

    def test_scanner(self):
        """It finds the mistake over several lines, behind a macro and in a raw string, and no comment."""
        bad = ['__asm__ volatile("isb; mrs %0, cntpct_el0" : "=r"(v));', 'asm("isb\\n"\n    "dsb sy; isb");', '__asm__ __volatile__ ("mrs %0, " NAME "; isb" : "=r"(v));', 'asm(R"(\n isb; dsb sy\n)");',
               '#define BOTH "dsb sy; isb"']
        good = ['__asm__ volatile("isb\\n mrs %0, cntpct_el0" : "=r"(v)); x = 1;', 'asm(R"(\n isb   // first; then the rest\n dsb sy\n)");', '// __asm__("isb; isb")', 'IOLog("a; b or c");']
        for text in bad:
            self.assertTrue(any(map(several, instructions(text))), text)
        for text in good:
            self.assertFalse(any(map(several, instructions(text))), text)

    def test_the_clocks_read_the_counter(self):
        """Both clocks of a machine that sleeps, compiled for the Mac's assembler: the instruction is there, and the mistake of 27.3-1.1.22 leaves none."""
        for name in ("drivers/buttons/SurfaceButtons.cpp", "platform/sam/SurfaceSAM.cpp"):
            line, = [one for one in (ROOT / name).read_text().splitlines() if "uint64_t counter()" in one]
            self.assertTrue(reads_counter(line), name)
            self.assertFalse(reads_counter(line.replace("isb\\n", "isb;")), name)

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

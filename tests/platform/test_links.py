# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""How much the links to the disk and the Wi-Fi card rest (platform/LinkSleep.h, LinkSwitch.h): read only, each page after its word is on the disk, and nothing before root asks."""
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


def code(name):
    return re.sub(r"//.*", "", (ROOT / name).read_text())


class Links(unittest.TestCase):
    def test_model(self):
        with tempfile.TemporaryDirectory() as tmp:
            tool = Path(tmp) / "links"
            subprocess.run(["clang++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            Path(__file__).with_name("links.cpp"), "-o", tool], check=True)
            self.assertIn("ok", subprocess.run([tool], check=True, capture_output=True, text=True, timeout=60).stdout)

    def test_without_the_library(self):
        """The drivers have no C++ library: the header does without."""
        subprocess.run(["clang++", "-std=c++17", "-fsyntax-only", "-nostdinc++", "-ffreestanding", "-Wall", "-Wextra", "-Werror", "-xc++", "-"], check=True, text=True,
                       input=f"""#include "{ROOT / 'platform/LinkSleep.h'}"
struct IO {{ bool open(unsigned, uint64_t); uint32_t get(unsigned, unsigned); bool note(const char *); bool recall(char (&)[9]); void rest(unsigned); uint64_t us(); bool leave(); }};
unsigned all(surface6::LinkSleep &l, IO &io) {{ return l.run(io, 0); }}""")

    def test_nothing_is_written(self):
        """No write in the code, windows for reading only, and not one of the pages that nobody here has read: those with the counters."""
        sleep, switch = code("platform/LinkSleep.h"), code("platform/LinkSwitch.h")
        for text in (sleep, switch):
            self.assertNotRegex(text, r"\.set\(|\bset\(|volatile\s+uint32_t\s*\*|0x0?1b43|0x0?1bf3|\+\s*0x3000")
        self.assertEqual(re.findall(r"windows\[page\]\.open\(([^;{]*)\)\)", switch), ["address, LinkSleep::bytes"])        # no third argument: not for writing

    def test_the_drivers_reach_the_same_pages(self):
        """Every page is one that the disk's or the radio's driver has open today."""
        sleep, disk, radio = code("platform/LinkSleep.h"), code("drivers/storage/NvmeDisk.h"), code("drivers/wifi/Radio.h")
        rows = re.findall(r'\{"(disk|radio)", \{([^}]*)\}', sleep)
        self.assertEqual([name for name, _ in rows], ["disk", "radio"])
        number = lambda text: int(text.strip().rstrip("UL"), 16)
        at = {name: [number(n) for n in row.split(",")] for name, row in rows}
        ecam = number(re.search(r"ecam = (0x[0-9a-f]+)", disk)[1])
        self.assertEqual(at["disk"], [number(n) for n in re.findall(r"\{(0x[0-9a-f]+), 4096, false\}", disk)][:4] + [ecam, ecam + 0x100000])
        gcc, bus = (number(n) for n in re.search(r"gcc\.open\((0x[0-9a-f]+),4096\) \|\| !cfgClock\.open\((0x[0-9a-f]+),4096\)", radio).groups())
        wrapper, ecam = number(re.search(r"parf->open\((0x[0-9a-f]+),4096\)", radio)[1]), number(re.search(r"ecam = (0x[0-9a-f]+)", radio)[1])
        self.assertEqual(at["radio"], [gcc, bus, at["disk"][2], wrapper, ecam, ecam + 0x100000])

    def test_nothing_before_root_asks(self):
        """The start only makes the lock and the name. Who reads gets what was found the last time; only a word that was written gets to the registers, and only root may write."""
        self.assertEqual(re.findall(r"\blinks\.(\w+)", code("platform/SurfacePlatform.cpp")), ["guard"] * 4)
        switch = code("platform/LinkSwitch.h")
        self.assertEqual(re.findall(r".*link\.run\(.*", switch), ["            (void)board->link.run(*board, which);"])
        self.assertRegex(switch, r"unsigned which = LinkSleep::ports;")
        self.assertRegex(switch, r"if \(which < LinkSleep::ports\) \{\s+board->busy = true;")
        self.assertEqual(switch.count("SYSCTL_IN("), 1)
        self.assertNotIn("CTLFLAG_ANYBODY", switch)


if __name__ == "__main__":
    unittest.main()

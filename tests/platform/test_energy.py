# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""What the chip counts of its energy (platform/EnergyMeter.h, EnergySwitch.h): read only, each place written down before the first look, and nothing at all before root asks."""
from pathlib import Path
import hashlib
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


def code(name):
    return re.sub(r"//.*", "", (ROOT / name).read_text())


class Energy(unittest.TestCase):
    def test_model(self):
        with tempfile.TemporaryDirectory() as tmp:
            tool = Path(tmp) / "energy"
            subprocess.run(["clang++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror", "-include", "cstdio", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            Path(__file__).with_name("energy.cpp"), "-o", tool], check=True)
            self.assertIn("ok", subprocess.run([tool], check=True, capture_output=True, text=True, timeout=60).stdout)

    def test_nothing_is_written(self):
        """No write in the code, windows for reading only, and the block with the limits for the power is not named anywhere in our sources."""
        meter, switch = code("platform/EnergyMeter.h"), code("platform/EnergySwitch.h")
        for text in (meter, switch):
            self.assertNotRegex(text, r"\.set\(|\bset\(|0x0?ef3[cd]|volatile\s+uint32_t\s*\*")
        self.assertEqual(re.findall(r"\.open\(([^;{]*)\)\)", switch), ["EnergyMeter::places[block], EnergyMeter::bytes"])        # no third argument: not for writing
        self.assertEqual(re.findall(r"0x0?ef[0-9a-f]{5}\b", meter), ["0x0ef3b000", "0x0ef3e000"])
        window = code("platform/Window.h")
        self.assertIn("bool write = false", window)
        self.assertIn("write ? 0 : kIOMapReadOnly", window)
        for path in [*(ROOT / "drivers").rglob("*.h"), *(ROOT / "drivers").rglob("*.cpp"), *(ROOT / "platform").rglob("*.h"), *(ROOT / "platform").rglob("*.cpp")]:
            self.assertIsNone(re.search(r"0x0*ef3d[0-9a-f]{3}\b", re.sub(r"//.*", "", path.read_text(errors="replace")), re.I), path)

    def test_nothing_before_root_asks(self):
        """The start only makes the lock and the name; the windows are opened in one place, behind the switch, and reading the name does not get there."""
        start = code("platform/SurfacePlatform.cpp")
        self.assertEqual(re.findall(r"\benergy\.(\w+)", start), ["guard", "guard", "guard", "guard"])
        switch = code("platform/EnergySwitch.h")
        self.assertEqual(re.findall(r".*meter\.turn\(.*", switch), ["        const unsigned answer = word[0] ? board->meter.turn(*board, word[0] == '1', !proc_suser(current_proc())) : EnergyMeter::Done;"])
        self.assertRegex(switch, r"char word\[3\]\{\};\s+int err;\s+if \(req->newptr\) \{[^}]*SYSCTL_IN\(req, word, req->newlen\)")          # a word only comes from who writes
        self.assertEqual(switch.count("SYSCTL_IN("), 1)

    def test_the_mark_is_for_these_places(self):
        """Who changes what is read has to give the mark another number: then root goes first again, one word on the disk for each read."""
        meter = code("platform/EnergyMeter.h")
        places = "".join(re.search(rf"\b{name}\[[^\]]*\] = \{{(.*?)\}};", meter, re.S).group(1) for name in ("places", "domains", "config"))
        print_ = hashlib.sha256(re.sub(r"\s+", "", places).encode()).hexdigest()[:16]
        mark = re.search(r'mark = "(.*?)"', meter).group(1)
        self.assertEqual({"fine 1": "abf433b746fce44f"}.get(mark), print_)


if __name__ == "__main__":
    unittest.main()

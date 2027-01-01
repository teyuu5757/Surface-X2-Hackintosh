# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""The performance mode: what the platform's driver keeps, and that the others ask for it in one way only."""
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class Mode(unittest.TestCase):
    def test_model(self):
        with tempfile.TemporaryDirectory() as tmp:
            subprocess.run(["clang++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            ROOT / "tests/platform/mode.cpp", "-o", f"{tmp}/mode"], check=True)
            self.assertIn("every change", subprocess.run([f"{tmp}/mode"], check=True, capture_output=True, text=True, timeout=60).stdout)

    def test_one_way(self):
        """Only the switch writes what is wanted, and nobody decides by it alone: without external power it does not count."""
        for folder in ("drivers", "platform"):
            for file in (ROOT / folder).rglob("*"):
                if file.suffix in (".h", ".cpp", ".inc") and file.name not in ("Shared.h", "ModeSwitch.h", "ModeWord.h"):
                    self.assertNotIn("wantedMode", re.sub(r"//.*", "", file.read_text(errors="replace")), file)
        switch = (ROOT / "platform/ModeSwitch.h").read_text()
        # Everybody may write it, and it can write nothing else.
        self.assertIn("CTLFLAG_ANYBODY", switch)
        self.assertEqual(re.findall(r"store\((\S+),", switch), ["shared->wantedMode"])


if __name__ == "__main__":
    unittest.main()

# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""The USB controllers' address table, with the memory that macOS really gets.

From 27.3-0.8.1 to 0.9.24 no USB controller started: the window of memory had grown, two places in the driver still asked for the old size, and every test
of theirs brought the old size along."""
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]


class Dma(unittest.TestCase):
    def test_window(self):
        window = int(re.search(r"^WINDOW_MIB = (\d+)$", (ROOT / "installer/desktop.py").read_text(), re.M)[1])
        self.assertEqual(window, int(re.search(r"^#define SURFACE_LARGE +\((\d+)ULL << 20\)", (ROOT / "boot/SurfaceWindow.h").read_text(), re.M)[1]))
        with tempfile.TemporaryDirectory() as scratch:
            for mib in {12288, window}:
                test = Path(scratch) / f"dma{mib}"
                subprocess.run(["clang++", "-std=c++17", "-O1", "-Wall", "-Wextra", f"-DWINDOW_MIB={mib}", "-fsanitize=address,undefined",
                                "-fno-sanitize-recover=all", HERE / "dma.cpp", "-o", test], check=True)
                subprocess.run([test], check=True, timeout=60)

    def test_no_fixed_size(self):
        """Nobody else may ask for a size of the memory to the byte."""
        for path in [*(ROOT / "drivers").rglob("*"), *(ROOT / "platform").rglob("*")]:
            if path.suffix in (".h", ".cpp", ".inc") and "gpu/turnip" not in str(path):
                text = path.read_text(errors="replace")
                self.assertFalse(re.search(r"gPhysSize\s*[!=]=", text), path)
                self.assertFalse(re.search(r"12ull\s*<<\s*30", text, re.I), path)


if __name__ == "__main__":
    unittest.main()

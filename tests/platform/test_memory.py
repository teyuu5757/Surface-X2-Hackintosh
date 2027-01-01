# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""The memory beside the window (platform/MoreMemory.h): what is still in use is never given away, on a model of both SMMUs, and the places where the same
numbers stand agree."""
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "installer"))


class Memory(unittest.TestCase):
    def test_model(self):
        """With the kernel's pages of 4 KB, and with those of 16 KB (surface-pages=16)."""
        for page in (4096, 16384):
            with self.subTest(page=page), tempfile.TemporaryDirectory() as tmp:
                out = str(Path(tmp) / "memory")
                (Path(tmp) / "IOKit").mkdir()
                (Path(tmp) / "IOKit/IOLib.h").write_text("#pragma once\n#include <cstddef>\n#include <cstdint>\nusing vm_offset_t = uintptr_t;\n")
                subprocess.run(["clang++", "-std=c++17", "-O2", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                                f"-DKERNEL_PAGE={page}", "-I", tmp, str(ROOT / "tests/platform/memory.cpp"), "-o", out], check=True)
                self.assertIn(f"pages of {page}: ok", subprocess.run([out], check=True, capture_output=True, text=True, timeout=120).stdout)

    def test_pieces(self):
        import desktop
        window = 0x8C0000000 + (0x7004000 & 0x1FFFFF)
        for port, pieces in desktop.MEMORY_BESIDE.items():
            self.assertLessEqual(len(pieces), 2)
            for at, size in pieces:
                self.assertFalse((at | size) & 0x1FFFFF)
                self.assertTrue(at and size <= 4 << 30)
        self.assertEqual(sum(size for _, size in desktop.MEMORY_BESIDE[3]), 3 << 30)
        self.assertTrue(all(at + size <= window for at, size in desktop.MEMORY_BESIDE[3]))
        self.assertLessEqual(window + (desktop.WINDOW_MIB << 20), 0xC00000000)
        patch = (ROOT / "kernel/patches/surface-desktop/0036-memory-beside-the-window.patch").read_text()
        self.assertIn('"surface-memory-beside"', patch)
        self.assertIn("surface-desktop/0036-memory-beside-the-window.patch", (ROOT / "kernel/prepare-kernel.sh").read_text())
        names = (ROOT / "kernel/keep-symbols.exp").read_text().split()
        for name in ("ml_adopt_outside_pages", "ml_outside_page_adopted"):
            self.assertRegex(patch, rf"(?m)^\+{name}\(")
            self.assertIn("_" + name, names)

    def test_window(self):
        # Until 27.3-0.9.24 one of these places was forgotten, and USB did not start any more.
        mib = re.search(r"^WINDOW_MIB = (\d+)$", (ROOT / "installer/desktop.py").read_text(), re.M)[1]
        for path, text in (("boot/SurfaceWindow.h", f"SURFACE_LARGE  ({mib}ULL << 20)"), ("kernel/surface_m5.inc", f"bytes == ({mib}ULL << 20)"),
                           ("platform/smp/surface_m4.inc", f"mib == {mib}"), ("kernel/patches/surface-smp/0001-secondary.patch", f"({mib}ULL << 20)")):
            self.assertIn(text, (ROOT / path).read_text(), path)


if __name__ == "__main__":
    unittest.main()

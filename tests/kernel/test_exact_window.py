# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Exact windows (kernel/patches/surface-desktop/0040 and platform/handoff/ExactWindow.h): no neighbour of what was asked for ever has a place, and every window is closed."""
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
PATCH = ROOT / "kernel/patches/surface-desktop/0040-a-window-for-exactly-these-pieces.patch"
HERE = Path(__file__).resolve().parent
STRICT = ("-O1", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-fno-sanitize-recover=all")


def part(text, name, first, last):
    """The functions of a file from the comment that begins with FIRST to the end of LAST, as they are after the patch."""
    text = text[text.index(f"+++ b/{name}\n"):]
    text = text[:text.index("\n--- a/")] if "\n--- a/" in text else text
    text = "\n".join(line[1:] for line in text.splitlines()[1:] if line[:1] in (" ", "+")) + "\n"
    return re.search(rf"^/\*\n \* Surface: {first}.*?^{last}\(.*?^}}\n", text, re.S | re.M)[0]


class ExactWindow(unittest.TestCase):
    def test_kernel(self):
        text = PATCH.read_text()
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            (tmp / "pmap.inc").write_text(part(text, "osfmk/arm/pmap/pmap.c", "exact windows", "pmap_exact_window_remove"))
            (tmp / "ml.inc").write_text(part(text, "osfmk/arm64/machine_routines.c", "an exact window", "ml_exact_window_close"))
            for page in (4096, 16384):
                with self.subTest(page=page):
                    subprocess.run(["clang", "-std=gnu17", *STRICT, "-Wno-unused-function", f"-DKERNEL_PAGE={page}", "-I", tmp, HERE / "exact_window.c", "-o", tmp / "model"], check=True)
                    self.assertIn(f"pages of {page}: 256 opened and closed, ok", subprocess.run([tmp / "model"], check=True, capture_output=True, text=True, timeout=60).stdout)

    def test_drivers(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            (tmp / "IOKit").mkdir()
            (tmp / "IOKit/IOLib.h").write_text("#pragma once\n#include <cstddef>\n#include <cstdint>\nusing vm_offset_t = uintptr_t;\n")
            subprocess.run(["clang++", "-std=c++17", *STRICT, "-I", tmp, HERE / "exact_guard.cpp", "-o", tmp / "guard"], check=True)
            self.assertIn("ok", subprocess.run([tmp / "guard"], check=True, capture_output=True, text=True, timeout=60).stdout)

    def test_names(self):
        names = (ROOT / "kernel/keep-symbols.exp").read_text().split()
        for name in ("ml_exact_window_open", "ml_exact_window_close"):
            self.assertRegex(PATCH.read_text(), rf"(?m)^\+{name}\(")
            self.assertIn("_" + name, names)
        self.assertIn(PATCH.name, (ROOT / "kernel/prepare-kernel.sh").read_text())


if __name__ == "__main__":
    unittest.main()

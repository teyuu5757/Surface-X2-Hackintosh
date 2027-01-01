# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""The system cache in one place (platform/SystemCache.h): Linux's values for this chip, a word before every register, and nobody's bit is lost when all ask at once."""
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class SystemCache(unittest.TestCase):
    def test_model(self):
        with tempfile.TemporaryDirectory() as tmp:
            tool = Path(tmp) / "cache"
            subprocess.run(["clang++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-pthread",
                            Path(__file__).with_name("system_cache.cpp"), "-o", tool], check=True)
            self.assertIn("ok", subprocess.run([tool], check=True, capture_output=True, text=True, timeout=120).stdout)

    def test_nobody_else_writes(self):
        """The tables' places are in this one file. The GPU's driver still has them (FarMemory.h) until it asks here as well."""
        for path in [*(ROOT / "drivers").rglob("*.h"), *(ROOT / "drivers").rglob("*.cpp"), *(ROOT / "platform").rglob("*.h")]:
            if path.name not in ("SystemCache.h", "FarMemory.h") and re.search(r"0x4[12]000\b.*(?:share|cache|rule)", path.read_text(errors="replace"), re.I):
                self.fail(f"{path.relative_to(ROOT)} knows the tables of the system cache")


if __name__ == "__main__":
    unittest.main()

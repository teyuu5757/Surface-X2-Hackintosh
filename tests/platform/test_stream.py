# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""27.3-0.1.12. The way of a device to scattered memory, and the audio processor's shares of the system cache."""
from pathlib import Path
import subprocess
import tempfile
import unittest


class Stream(unittest.TestCase):
    def test_parts(self):
        with tempfile.TemporaryDirectory() as tmp:
            tool = Path(tmp) / "test"
            subprocess.run(["clang++", "-std=c++20", "-O1", "-Wall", "-Wextra", "-Werror", "-g", "-fsanitize=address,undefined",
                            Path(__file__).with_name("stream.cpp"), "-o", tool], check=True)
            done = subprocess.run([tool], capture_output=True, text=True)
            self.assertEqual((done.returncode, done.stdout), (0, "PASS\n"), done.stderr[-2000:])


if __name__ == "__main__":
    unittest.main()

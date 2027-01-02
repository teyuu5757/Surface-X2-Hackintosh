# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""The program that turns the picture (userspace/rotation)."""
from pathlib import Path
import plistlib
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class Rotation(unittest.TestCase):
    def test_rules(self):
        with tempfile.TemporaryDirectory() as tmp:
            tool = Path(tmp) / "test"
            for name in ("rotation.c", "rate.c", "color.c"):
                subprocess.run(["clang", "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-g", "-fsanitize=address,undefined",
                                Path(__file__).with_name(name), "-o", tool], check=True)
                done = subprocess.run([tool], capture_output=True, text=True)
                self.assertEqual((done.returncode, done.stdout), (0, "PASS\n"), done.stderr[-2000:])

    def test_program(self):
        """It is built, signed, holds no path of this Mac, and the launch agent starts just this program."""
        with tempfile.TemporaryDirectory() as tmp:
            out = Path(tmp) / "out"
            subprocess.run(["python3", "-B", ROOT / "userspace/rotation/build.py", out], check=True, capture_output=True)
            program = out / "surface-rotation"
            subprocess.run(["codesign", "--verify", "--strict", program], check=True)
            self.assertNotIn(b"/Users/", program.read_bytes())
            job = plistlib.loads((out / "org.surfacedarwin.rotation.plist").read_bytes())
            self.assertEqual(job["ProgramArguments"], ["/usr/local/libexec/surface-rotation"])
            self.assertEqual(sorted(job["LimitLoadToSessionType"]), ["Aqua", "LoginWindow"])
            self.assertEqual(subprocess.run([program, "nonsense"], capture_output=True).returncode, 2)
            self.assertEqual(subprocess.run([program, "turn", "45"], capture_output=True).returncode, 2)      # and nothing is turned
            self.assertEqual(subprocess.run([program, "color", "other"], capture_output=True).returncode, 2)
            self.assertEqual(subprocess.run([program, "color", "ours"], capture_output=True).returncode, 1)     # this Mac's display is not the one that was measured


if __name__ == "__main__":
    unittest.main()

# SPDX-License-Identifier: MIT
"""27.3-0.1.10. The files that the sensor part of the audio processor gets."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
FLAGS = ["-Wall", "-Wextra", "-Werror", "-g", "-fsanitize=address,undefined"]


class Sensors(unittest.TestCase):
    def test_parts(self):
        with tempfile.TemporaryDirectory() as tmp:
            objects = []
            for part in ():
                objects.append(Path(tmp) / (Path(part).name + ".o"))
                subprocess.run(["clang", "-c", "-Wall", "-g", "-fsanitize=address,undefined", ROOT / part, "-o", objects[-1]], check=True)
            tool = Path(tmp) / "test"
            subprocess.run(["clang++", "-std=c++20", *FLAGS, Path(__file__).with_name("test_files.cpp"), *objects, "-o", tool], check=True)
            done = subprocess.run([tool], capture_output=True, text=True)
            self.assertEqual((done.returncode, done.stdout.splitlines()[-1:]), (0, ["PASS"]), done.stderr[-2000:])


if __name__ == "__main__":
    unittest.main()

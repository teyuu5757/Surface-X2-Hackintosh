# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""The note of something that is being tried, and a restart in order before the trial is over (platform/TrialNote.h)."""
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class TrialNote(unittest.TestCase):
    def test_model(self):
        with tempfile.TemporaryDirectory() as tmp:
            tool = Path(tmp) / "note"
            subprocess.run(["clang++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            Path(__file__).with_name("trial_note.cpp"), "-o", tool], check=True)
            self.assertIn("PASS", subprocess.run([tool], check=True, capture_output=True, text=True, timeout=60).stdout)

    def test_expected_only_after_the_checks(self):
        """The processors: after each step's check and before the minute begins. The disk: once it is shown."""
        source = re.sub(r"//.*", "", (ROOT / "drivers/cpu/SurfaceCPU.cpp").read_text())
        run = source[source.index("void SurfaceCPU::run()"):]
        order = [run.index(word) for word in ("trial.begin(", "DataNote::read(note", "prove(0)", "prove(1)", "trial.expect(\"ok\")", "= govern()", "trial.expect(nullptr)")]
        self.assertEqual(order, sorted(order))
        self.assertEqual(source.count("trial.expect("), 2)
        self.assertEqual(source.count("DataNote::write(note"), 0)
        disk = re.sub(r"//.*", "", (ROOT / "drivers/storage/SurfaceNVMe.cpp").read_text())
        self.assertEqual(disk.count("trial.expect("), 1)
        self.assertIn("works = !root && !noted && shown && !reader.why; works != expected) { expected = works; trial.expect(works ? \"ok\" : nullptr); }", disk)
        self.assertRegex(disk, r"if \(!root\) trial\.begin\(diskNote\);\s+loop\(\);")


if __name__ == "__main__":
    unittest.main()

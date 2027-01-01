# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""The small job that deletes old journals (userspace/tidy): in a folder full of things that look alike and have to stay."""
from pathlib import Path
import os
import plistlib
import subprocess
import tempfile
import time
import unittest

ROOT = Path(__file__).resolve().parents[2]
TIDY = ROOT / "userspace/tidy/surface-tidy"
DAY = 86400


class Tidy(unittest.TestCase):
    def setUp(self):
        self.place = tempfile.TemporaryDirectory()
        self.addCleanup(self.place.cleanup)
        self.log = Path(self.place.name) / "log"
        self.log.mkdir()
        self.now = time.time()

    def file(self, name, days, folder=None):
        path = (folder or self.log) / name
        path.write_text("x")
        os.utime(path, (self.now - days * DAY,) * 2)
        return name

    def starts(self, count, youngest, step=1.0):
        """COUNT starts, one each STEP days, the last YOUNGEST days ago. The GPU's journal and the radio's record of a start were last written a little before the drivers'."""
        names = []
        for i in range(count):
            days, end = youngest + i * step, "" if not i % 7 else f"-{i:04}"
            version = f"27.3-1.{i % 2}.{i // 7}"
            names.append([self.file(f"surface-devices-{version}{end}.log", days), self.file(f"surface-gpu-{version}{end}.log", days + 0.01), self.file(f"surface-radio-{version}{end}.bin", days + 0.02)])
        return names

    def tidy(self):
        before = {p.name for p in self.log.iterdir()}
        done = subprocess.run(["/bin/sh", TIDY, self.log], capture_output=True, text=True, timeout=60)
        self.assertEqual((done.returncode, done.stdout, done.stderr), (0, "", ""))
        return before - {p.name for p in self.log.iterdir()}

    def test_sixty_starts_and_thirty_days(self):
        names = self.starts(100, 0.5)
        self.assertEqual(self.tidy(), {n for start in names[60:] for n in start})
        self.assertEqual(self.tidy(), set())

    def test_young_ones_stay(self):
        names = self.starts(200, 0.1, 0.25)         # four a day: 60 of them are 15 days, and those of 30 days stay all the same
        gone = self.tidy()
        self.assertTrue(gone)
        for i, start in enumerate(names):
            days = 0.1 + i * 0.25
            if days < 29.9:
                self.assertFalse(gone & set(start), i)
            if days > 31.1:
                self.assertTrue(set(start) <= gone, i)

    def test_few_ones_stay(self):
        for count in (0, 1, 60):
            self.starts(count, 400)
            self.assertEqual(self.tidy(), set())
        self.starts(61, 400)
        self.assertEqual(len(self.tidy()), 3)

    def test_look_alikes_stay(self):
        names = self.starts(70, 100)
        outside = Path(self.place.name) / "outside"
        outside.mkdir()
        precious = self.file("surface-devices-27.3-1.1.1.log", 900, outside)
        alike = [self.file(n, 900) for n in (
            "system.log", "wifi.log", "install.log", "surface-aned.log", "surface-npud.log", "surface-video.log", "surface-cpu-27.3-1.1.1.txt", "surface-power.txt",
            "surface-devices.log", "surface-devices-.log", "surface-devices-27.3.log", "surface-devices-27.3-1.1.log", "surface-devices-27.3-1.1.1.log.gz", "surface-devices-27.3-1.1.1.log.old",
            "surface-devices-27.3-1.1.1-12.log", "surface-devices-27.3-1.1.1-12345.log", "surface-devices-27.3-1.1.1-0001.bin", "surface-radio-27.3-1.1.1.log", "surface-disk-27.3-1.1.1.log",
            "surface-gpu-27.3-1.1.1 copy.log", "my-surface-gpu-27.3-1.1.1.log", "Surface-gpu-27.3-3.3.3.log", "surface-gpu-27.3-3.3.4.LOG", "surface-gpu-27.3-1.1.x.log", "surface-gpu-27a3-1b1c1.log",
            "surface-m61-0001.log", "surface-devices-*.log", "surface-devices-27.3-1.1.1.log\nsurface-gpu-27.3-1.1.1.log", "-delete", "-rf", "$(touch hit).log", "a b.log")]
        inner = self.log / "surface-gpu-27.3-9.9.9.log"
        inner.mkdir()
        self.file("surface-gpu-27.3-1.1.1.log", 900, inner)
        (self.log / "surface-gpu-27.3-9.9.8.log").symlink_to(outside / precious)
        (self.log / "surface-devices-27.3-9.9.8.log").symlink_to(outside / precious)
        gone = self.tidy()
        self.assertEqual(gone, {n for start in names[60:] for n in start})
        self.assertEqual([n for n in alike if not (self.log / n).exists()], [])
        self.assertTrue((inner / "surface-gpu-27.3-1.1.1.log").exists() and (outside / precious).exists())

    def test_a_start_of_weeks(self):
        """The two later files of a long start go with it, and stay with it."""
        names = self.starts(70, 100)
        kept, gone = names[10][0][len("surface-devices-"):-4], names[65][0][len("surface-devices-"):-4]
        stay = [self.file(f"surface-later-{kept}-{turn}.log", 109.9) for turn in "ab"] + [self.file(n, 900) for n in ("surface-later-27.3-1.1.1.log", "surface-later-27.3-1.1.1-c.log", "surface-later-a.log")]
        go = {self.file(f"surface-later-{gone}-{turn}.log", 165) for turn in "ab"}
        self.assertEqual(self.tidy(), {n for start in names[60:] for n in start} | go)
        self.assertTrue(all((self.log / n).exists() for n in stay))

    def test_dates_that_cannot_be(self):
        """A journal from the future is a new one, and from before the clock was set an old one, but the newest sixty stay whatever they say."""
        names = self.starts(60, 200)
        odd = [self.file("surface-devices-27.3-2.0.0.log", -4000), self.file("surface-gpu-27.3-2.0.0.log", -4000), self.file("surface-gpu-27.3-2.0.1.log", 20000)]
        self.assertEqual(self.tidy(), {*names[59], odd[2]})

    def test_it_stays_in_its_folder(self):
        self.assertNotEqual(subprocess.run(["/bin/sh", TIDY, self.log / "nowhere"], capture_output=True, cwd=self.log).returncode, 0)
        text = "\n".join(line for line in TIDY.read_text().splitlines() if not line.startswith("#"))
        self.assertNotIn("rm ", text)
        self.assertEqual(text.count("-delete"), text.count("find -E . -maxdepth 1 -type f ") - 1)
        job = plistlib.loads((ROOT / "userspace/tidy/org.surfacedarwin.tidy.plist").read_bytes())
        self.assertEqual((job["Label"], job["ProgramArguments"], job["StartInterval"], job["RunAtLoad"]), ("org.surfacedarwin.tidy", ["/bin/sh", "/usr/local/libexec/surface-tidy"], DAY, True))


if __name__ == "__main__":
    unittest.main()

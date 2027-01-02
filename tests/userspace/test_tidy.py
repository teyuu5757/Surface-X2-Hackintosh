# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""The small job that deletes old journals (userspace/tidy): in a folder full of things that look alike and have to stay."""
from pathlib import Path
import os
import plistlib
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
TIDY = ROOT / "userspace/tidy/surface-tidy"
DAY = 86400
NOW = 1830000000               # some day at the end of 2027: every start here was after the first possible date
BEGIN = 1796200000             # the kernel's date until somebody tells it the time


class Tidy(unittest.TestCase):
    def setUp(self):
        self.place = tempfile.TemporaryDirectory()
        self.addCleanup(self.place.cleanup)
        self.log = Path(self.place.name) / "log"
        self.log.mkdir()
        self.now = NOW

    def file(self, name, days, folder=None):
        path = (folder or self.log) / name
        path.write_text("x")
        os.utime(path, (self.now - days * DAY,) * 2)
        return name

    def starts(self, count, youngest, step=1.0, late=False, weeks=()):
        """COUNT starts, one each STEP days, the last YOUNGEST days ago, each a list: the drivers' journal, the GPU's, the radio's record. They are made in the order of the Surface: the
        GPU's first, and the radio's before the drivers' (83 of 263 starts of 27.3-1.1.3), or LATE, after it (170)."""
        names = []
        for i in reversed(range(count)):        # the oldest start is made first: its files have the smallest numbers
            days, end = youngest + i * step, "" if not i % 7 else f"-{i:04}"
            version = f"27.3-1.{i % 2}.{i // 7}"
            drivers, gpu, radio = f"surface-devices-{version}{end}.log", f"surface-gpu-{version}{end}.log", f"surface-radio-{version}{end}.bin"
            self.file(gpu, days + 0.01)
            for name in (drivers, radio) if late else (radio, drivers):
                self.file(name, days + 0.02 * (name == radio))
            names.append([drivers, gpu, radio])
            if i in weeks:                      # a start of weeks has two more of each, written after its journal was full
                names[-1] += [self.file(f"surface-{kind}-{version}{end}-{turn}.log", days - 0.3) for kind in ("later", "gpuon") for turn in "ab"]
        return names[::-1]

    def tidy(self):
        before = {p.name for p in self.log.iterdir()}
        done = subprocess.run(["/bin/sh", TIDY, self.log, str(int(self.now))], capture_output=True, text=True, timeout=60)
        self.assertEqual((done.returncode, done.stdout, done.stderr), (0, "", ""))
        return before - {p.name for p in self.log.iterdir()}

    def test_sixty_starts_and_thirty_days(self):
        names = self.starts(100, 0.5)
        self.assertEqual(self.tidy(), {n for start in names[60:] for n in start})
        self.assertEqual(self.tidy(), set())

    def test_the_last_one_to_go(self):
        """What was made after its journal could be of the next start, which stays: it waits until that one goes."""
        names = self.starts(100, 0.5, late=True)
        self.assertEqual(self.tidy(), {n for start in names[60:] for n in start} - {names[60][2]})
        self.assertEqual(self.tidy(), set())
        self.file("surface-devices-27.3-3.0.0.log", 0)
        self.assertEqual(self.tidy(), {names[60][2], *names[59][:2]})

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
        for count, gone in ((0, 0), (1, 0), (60, 0), (61, 3)):
            self.starts(count, 200)
            self.assertEqual(len(self.tidy()), gone)
            for path in self.log.iterdir():
                path.unlink()

    def test_look_alikes_stay(self):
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
        names = self.starts(70, 100)            # after them, so that all of it is older than what goes
        gone = self.tidy()
        self.assertEqual(gone, {n for start in names[60:] for n in start})
        self.assertEqual([n for n in alike if not (self.log / n).exists()], [])
        self.assertTrue((inner / "surface-gpu-27.3-1.1.1.log").exists() and (outside / precious).exists())

    def test_a_start_of_weeks(self):
        """The two later files of a long start go with it, and stay with it."""
        alike = [self.file(n, 900) for n in ("surface-later-27.3-1.1.1.log", "surface-later-27.3-1.1.1-c.log", "surface-later-a.log", "surface-gpu-27.3-1.1.1-a.log", "surface-later-27.3-1.1.1-ab.log", "surface-gpuon-27.3-1.1.1.log", "surface-gpuon-27.3-1.1.1-c.log")]
        names = self.starts(70, 100, weeks=(0, 10, 59, 61, 65))
        self.assertEqual([len(names[i]) for i in (10, 60, 65)], [7, 3, 7])
        self.file("surface-devices-27.3-3.0.0.log", 0)
        self.assertEqual(self.tidy(), {n for start in names[59:] for n in start} - set(names[59][3:]))
        self.assertTrue(all((self.log / n).exists() for n in alike))

    def test_dates_that_cannot_be(self):
        """A journal from the future is one of the newest sixty like any other; what was made with it stays, whatever its date."""
        names = self.starts(60, 200)
        for n in (("surface-devices-27.3-2.0.0.log", -4000), ("surface-gpu-27.3-2.0.0.log", -4000), ("surface-gpu-27.3-2.0.1.log", 20000)):
            self.file(*n)
        self.assertEqual(self.tidy(), set(names[59]))

    def unset(self, start):
        """A start that nobody told the time: all of it was written soon after the kernel's fixed date."""
        for n in start:
            os.utime(self.log / n, (BEGIN + 50,) * 2)

    def test_a_start_without_the_time(self):
        """It is one of the newest sixty by its place, not by its date; and when it is not, it goes with the others."""
        names = self.starts(100, 0.5)
        for i in (0, 3, 30, 59, 61, 75, 99):
            self.unset(names[i])
        self.assertEqual(self.tidy(), {n for start in names[60:] for n in start})

    def test_only_the_radio_was_early(self):
        """As before 27.3-0.2: the record of the radio was written before the clock was set, the journals after it."""
        names = self.starts(100, 0.5)
        for start in names:
            self.unset(start[2:])
        self.assertEqual(self.tidy(), {n for start in names[60:] for n in start})

    def test_an_impossible_date_decides_nothing(self):
        """Older than the newest sixty, but younger than thirty days: one of them without a date does not take the others with it, nor does it go itself."""
        names = self.starts(100, 0.1, 0.25)
        for i in (60, 61, 80, 99):
            self.unset(names[i])
        self.assertEqual(self.tidy(), set())
        for path in self.log.iterdir():
            path.unlink()
        names = self.starts(100, 0.5)           # the first beyond the sixty: nobody knows how old it is, and it waits for the next one
        self.unset(names[60])
        self.assertEqual(self.tidy(), {n for start in names[61:] for n in start})
        self.file("surface-devices-27.3-3.0.0.log", 0)
        self.assertEqual(self.tidy(), {*names[59], *names[60]})
        for path in self.log.iterdir():
            path.unlink()
        everything = self.starts(70, 100)
        for start in everything:
            self.unset(start)
        self.assertEqual(self.tidy(), set())
        self.now = BEGIN + 50                   # nor today, if this start was not told the time
        self.assertEqual(self.tidy(), set())

    def test_a_disk_that_was_copied(self):
        """The numbers are in any order then. Nothing that is younger than thirty days goes all the same."""
        ages = [(i * 37) % 101 for i in range(101)]
        names = {days: [self.file(f"surface-devices-27.3-1.3.{days}.log", days), self.file(f"surface-radio-27.3-1.3.{days}.bin", days)] for days in ages}
        gone = self.tidy()
        self.assertTrue(gone)
        self.assertEqual([days for days in names if days < 30 and gone & set(names[days])], [])

    def test_the_first_possible_date(self):
        begin = re.search(r"uint32_t begin = (\d+);", (ROOT / "platform/sam/Sam.h").read_text())
        first = re.search(r"\bfirst=(\d+)", TIDY.read_text())
        self.assertEqual((int(begin[1]), int(first[1])), (BEGIN, BEGIN + DAY))

    def test_it_stays_in_its_folder(self):
        self.assertNotEqual(subprocess.run(["/bin/sh", TIDY, self.log / "nowhere"], capture_output=True, cwd=self.log).returncode, 0)
        text = "\n".join(line for line in TIDY.read_text().splitlines() if not line.startswith("#"))
        self.assertEqual((text.count("find -E . -maxdepth 1 -type f "), text.count("find"), text.count('unlink "$name"'), text.count("unlink"), text.count("-delete")), (1, 1, 1, 1, 0))
        self.assertIsNone(re.search(r"\brm\b", text))
        self.assertIn("| sort -rn |\n", text)     # as numbers: here they all have as many digits
        job = plistlib.loads((ROOT / "userspace/tidy/org.surfacedarwin.tidy.plist").read_bytes())
        self.assertEqual((job["Label"], job["ProgramArguments"], job["StartInterval"], job["RunAtLoad"]), ("org.surfacedarwin.tidy", ["/bin/sh", "/usr/local/libexec/surface-tidy"], DAY, True))


if __name__ == "__main__":
    unittest.main()

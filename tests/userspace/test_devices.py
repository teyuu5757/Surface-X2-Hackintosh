# SPDX-License-Identifier: MIT
"""installer/internal/devices.sh with other places than the system's: what is not in its folder stays as it is, the video unit's firmware too."""
import importlib.util
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


def module(path):
    spec = importlib.util.spec_from_file_location(path.stem, path)
    found = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(found)
    return found


class Devices(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.addCleanup(self.folder.cleanup)
        self.work, self.system = Path(self.folder.name) / "work", Path(self.folder.name) / "system"
        self.data = self.system / "private/var/db/surface-2076"
        self.data.mkdir(parents=True)
        (self.data / "qcvss8480.mbn").write_text("the video unit's")
        (self.data / "front.txt").write_text("size old")
        stubs = Path(self.folder.name) / "stubs"
        stubs.mkdir()
        for name, does in (("id", "echo 0"), ("chown", "exit 0"), ("stat", "echo 0 644")):
            (stubs / name).write_text(f"#!/bin/sh\n{does}\n")
            (stubs / name).chmod(0o755)
        self.stubs = stubs

    def pack(self):
        out = self.work / "devices"
        module(ROOT / "installer/devices.py").prepare(self.work, out)
        script = (out / "devices.sh").read_text().replace("export PATH=", f"export PATH={self.stubs}:")
        for place in ("DATA=", "HAL=", "JOB=", "TURN=", "ASSETS=", "LINK="):
            self.assertIn(place + "/", script)
            script = script.replace(place + "/", f"{place}{self.system}/")
        script = script.replace('APP="/', f'APP="{self.system}/')
        (out / "devices.sh").write_text(script)
        return out / "devices.sh"

    def run_it(self, script, *words):
        return subprocess.run(["sh", str(script), *words], capture_output=True, text=True)

    def test_only_the_rotation(self):
        module(ROOT / "userspace/rotation/build.py").main(self.work / "rotation")
        script = self.pack()
        for turn in range(2):
            got = self.run_it(script, "--install")
            self.assertEqual(got.returncode, 0, got.stdout + got.stderr)
            self.assertIn("PASS: installed", got.stdout)
            self.assertEqual(got.stdout.count("the same already"), 2 * turn)
        self.assertTrue((self.system / "usr/local/libexec/surface-rotation").is_file())
        self.assertTrue((self.system / "Library/LaunchAgents/org.surfacedarwin.rotation.plist").is_file())
        self.assertFalse((self.system / "Library/Audio").exists())
        self.assertEqual({p.name: p.read_text() for p in self.data.iterdir()}, {"qcvss8480.mbn": "the video unit's", "front.txt": "size old"})
        got = self.run_it(script, "--remove")
        self.assertEqual(got.returncode, 0, got.stdout + got.stderr)
        self.assertFalse((self.system / "usr/local/libexec/surface-rotation").exists())
        self.assertEqual([p.name for p in self.data.iterdir()], ["qcvss8480.mbn"])

    def test_data_beside_the_video_unit(self):
        (self.work / "data").mkdir(parents=True)
        for name, begins in module(ROOT / "installer/devices.py").DATA.items():
            (self.work / "data" / name).write_bytes(begins + b"new")
        script = self.pack()
        self.assertIn("PASS: installed", self.run_it(script, "--install").stdout)
        self.assertEqual((self.data / "qcvss8480.mbn").read_text(), "the video unit's")
        self.assertEqual((self.data / "front.txt").read_bytes(), b"size new")
        self.assertEqual(len(list(self.data.iterdir())), 6)

    def test_nothing_and_damaged(self):
        self.work.mkdir()
        with self.assertRaises(ValueError):
            self.pack()
        module(ROOT / "userspace/rotation/build.py").main(self.work / "rotation")
        script = self.pack()
        with open(script.parent / "files/surface-rotation", "ab") as f:
            f.write(b"x")
        got = self.run_it(script, "--install")
        self.assertIn("STOP", got.stdout)
        self.assertFalse((self.system / "usr").exists())


if __name__ == "__main__":
    unittest.main()

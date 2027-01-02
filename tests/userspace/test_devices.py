# SPDX-License-Identifier: BSD-2-Clause-Patent
"""installer/internal/devices.sh with other places than the system's: what is not in its folder stays as it is, the video unit's firmware too."""
import importlib.util
import os
from pathlib import Path
import signal
import subprocess
import tempfile
import time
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
        for name, does in (("id", "echo 0"), ("chown", "exit 0"), ("stat", "echo 0 644"), ("launchctl", f'echo "$@" >> "{self.folder.name}/asked"'),
                           ("defaults", f'echo "defaults $@" >> "{self.folder.name}/asked"')):
            (stubs / name).write_text(f"#!/bin/sh\n{does}\n")
            (stubs / name).chmod(0o755)
        self.stubs = stubs

    def pack(self):
        out = self.work / "devices"
        module(ROOT / "installer/devices.py").prepare(self.work, out)
        script = (out / "devices.sh").read_text().replace("export PATH=", f"export PATH={self.stubs}:")
        for place in ("DATA=", "HAL=", "JOB=", "TURN=", "QUIT=", "TIDY=", "ABSENT=", "COLOR=", "PACE=", "ASSETS=", "LINK="):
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
            self.assertEqual(got.stdout.count("the same already"), 7 * turn)
        self.assertTrue((self.system / "usr/local/libexec/surface-rotation").is_file())
        self.assertTrue((self.system / "Library/LaunchAgents/org.surfacedarwin.rotation.plist").is_file())
        self.assertTrue((self.system / "usr/local/libexec/surface-quit").is_file())
        self.assertTrue((self.system / "Library/LaunchDaemons/org.surfacedarwin.quit.plist").is_file())
        self.assertTrue((self.system / "usr/local/libexec/surface-tidy").is_file())
        self.assertTrue((self.system / "Library/LaunchDaemons/org.surfacedarwin.tidy.plist").is_file())
        profile = self.system / "Library/ColorSync/Profiles/SurfacePro13OLED.icc"
        self.assertEqual((profile.read_bytes(), profile.stat().st_mode & 0o777), ((ROOT / "userspace/color/SurfacePro13OLED.icc").read_bytes(), 0o644))
        self.assertFalse((self.system / "Library/Audio").exists())
        self.assertEqual({p.name: p.read_text() for p in self.data.iterdir()}, {"qcvss8480.mbn": "the video unit's", "front.txt": "size old"})
        # The record of the battery, without the questions to a Mac's SMC first.
        asked = (Path(self.folder.name) / "asked").read_text().splitlines()
        self.assertEqual(asked[:3], [f"defaults write {self.system}/Library/Preferences/com.apple.powerlogd.plist SMCMonitorCadence -int 0",
                                     "enable system/com.apple.PerfPowerServices", "enable system/com.apple.PerfPowerServicesExtended"])
        got = self.run_it(script, "--remove")
        self.assertEqual(got.returncode, 0, got.stdout + got.stderr)
        self.assertFalse((self.system / "usr/local/libexec/surface-rotation").exists())
        self.assertFalse((self.system / "usr/local/libexec/surface-quit").exists())
        self.assertFalse((self.system / "Library/LaunchDaemons/org.surfacedarwin.quit.plist").exists())
        self.assertFalse((self.system / "usr/local/libexec/surface-tidy").exists())
        self.assertFalse((self.system / "Library/LaunchDaemons/org.surfacedarwin.tidy.plist").exists())
        self.assertFalse(profile.exists())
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

    def test_the_stand_in(self):
        """Upstream's program for services that cannot run, and the one service that is switched off with it, and on again without it."""
        (self.work / "absent").mkdir(parents=True)
        subprocess.run(["xcrun", "clang", "-target", "arm64-apple-macos15.0", "-Os", "-Wall", "-Wextra", "-Werror", "-fblocks", "-framework", "CoreFoundation",
                        "-o", str(self.work / "absent/x1e-absentd"), str(ROOT / "third_party/snapdragon-hackintosh/stage4-absentd/absentd.c")], check=True)
        script = self.pack()
        self.assertIn("PASS: installed", self.run_it(script, "--install").stdout)
        there = self.system / "usr/local/libexec/x1e-absentd"
        self.assertEqual(there.stat().st_mode & 0o777, 0o755)
        self.assertEqual(self.run_it(script, "--remove").returncode, 0)
        self.assertFalse(there.exists())
        self.assertEqual([line for line in (Path(self.folder.name) / "asked").read_text().splitlines() if "prngseedd" in line],
                         ["disable system/com.apple.prngseedd", "bootout system/com.apple.prngseedd", "enable system/com.apple.prngseedd"])

    def test_the_end(self):
        """surface-quit ends the two helpers when launchd ends it, but not while a volume with FAT or exFAT is in use."""
        script = Path(self.folder.name) / "quit"
        script.write_text((ROOT / "userspace/quit/surface-quit").read_text().replace("export PATH=", f"export PATH={self.stubs}:"))
        for volume, ends in (("/dev/disk0s3 on /Volumes/C (ntfs, local, read-only, fskit)", True), ("/dev/disk3s1 on /Volumes/USB (msdos, local, fskit)", False),
                             ("/dev/disk3s1 on /Volumes/USB (exfat, local, fskit)", False)):
            helper, other = (subprocess.Popen(["sleep", "60"]) for _ in range(2))
            (self.stubs / "mount").write_text(f"#!/bin/sh\necho '{volume}'\n")
            (self.stubs / "ps").write_text("#!/bin/sh\necho '  %u /System/Library/ExtensionKit/Extensions/com.apple.fskit.msdos.appex/Contents/MacOS/com.apple.fskit.msdos'\n"
                                           "echo '  %u /usr/libexec/fskitd'\n" % (helper.pid, other.pid))
            for name in ("mount", "ps"):
                (self.stubs / name).chmod(0o755)
            job = subprocess.Popen(["sh", str(script)], start_new_session=True)
            time.sleep(0.3)
            self.assertIsNone(job.poll())
            os.killpg(job.pid, signal.SIGTERM)          # as launchd does: to all of the job
            self.assertEqual(job.wait(5), 0)
            try:
                self.assertEqual(helper.wait(1), -signal.SIGKILL)
                self.assertTrue(ends, volume)
            except subprocess.TimeoutExpired:
                self.assertFalse(ends, volume)
            self.assertIsNone(other.poll())
            for p in (helper, other):
                p.kill()
                p.wait()

    def test_the_services_that_stay(self):
        """Who did nothing for a second while the system goes down is ended; who works, waits for the disk or only has the same name is not."""
        script = Path(self.folder.name) / "quit"
        script.write_text((ROOT / "userspace/quit/surface-quit").read_text().replace("export PATH=", f"export PATH={self.stubs}:"))
        auth = "/System/Library/PrivateFrameworks/AuthKit.framework/Versions/A/Support/akd"
        #        state and time at the first look, the same a second later, program, whether it is ended
        cases = [("S", "0:00.43", "S", "0:00.43", "/usr/libexec/milod", True), ("Ss", "0:00.17", "I", "0:00.17", auth, True),
                 ("S", "0:00.13", "S", "0:00.15", "/usr/libexec/mlhostd", False), ("S", "0:01.00", "U", "0:01.00", "/usr/libexec/mlhostd", False),
                 ("R", "0:02.00", "S", "0:02.00", "/usr/libexec/milod", False), ("S", "0:00.01", "S", "0:00.01", "/usr/local/bin/akd", False),
                 ("S", "0:00.02", "S", "0:00.02", "/usr/libexec/milodx", False)]
        there = [subprocess.Popen(["/bin/sleep", "60"]) for _ in cases]
        looks = ["".join(f"{p.pid} {c[i]} {c[i + 1]} {c[4]}\n" for p, c in zip(there, cases)) for i in (0, 2)]
        for n, look in enumerate(looks):
            (self.stubs / f"look{n}").write_text(look)
        (self.stubs / "mount").write_text("#!/bin/sh\n")
        (self.stubs / "ps").write_text(f"""#!/bin/sh
case "$*" in *state=*) ;; *) exit 0;; esac
cat {self.stubs}/look0; [ -e {self.stubs}/look1 ] && mv {self.stubs}/look1 {self.stubs}/look0; exit 0
""")
        (self.stubs / "sleep").write_text("#!/bin/sh\n[ $1 = 86400 ] && exec /bin/sleep 86400; echo $1 >>" + f"{self.stubs}/slept; exec /bin/sleep 0.05\n")
        for name in ("mount", "ps", "sleep"):
            (self.stubs / name).chmod(0o755)
        try:
            job = subprocess.Popen(["sh", str(script)], start_new_session=True)
            time.sleep(0.3)
            os.killpg(job.pid, signal.SIGTERM)
            self.assertEqual(job.wait(5), 0)
            time.sleep(0.1)
            self.assertEqual([p.poll() == -signal.SIGKILL for p in there], [c[5] for c in cases])
            self.assertEqual((self.stubs / "slept").read_text().split(), ["0.5", "1"])
            # None of them is there: half a second, and not one more.
            (self.stubs / "look0").write_text("")
            (self.stubs / "slept").unlink()
            job = subprocess.Popen(["sh", str(script)], start_new_session=True)
            time.sleep(0.3)
            os.killpg(job.pid, signal.SIGTERM)
            self.assertEqual(job.wait(5), 0)
            self.assertEqual((self.stubs / "slept").read_text().split(), ["0.5"])
        finally:
            for p in there:
                p.kill()
                p.wait()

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

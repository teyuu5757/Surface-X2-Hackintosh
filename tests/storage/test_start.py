# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""27.3-0.1.8. A new start partition for the internal disk (installer/internal/start.sh), on a disk image of this Mac: above all that nothing
is written while the graphics driver that the new kernel asks for is not there, as in 27.3-0.1.7."""
import gzip
import hashlib
import os
from pathlib import Path
import plistlib
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / "installer"), str(Path(__file__).resolve().parent)]
import images
import disk_layout as layout
import last_words
import start_update

SUMS = ROOT / "drivers/gpu/turnip/driver.sums"
DRIVER = start_update.VERSION["TURNIP"]
WINDOWS = layout.UUID("EBD0A0A2-B9E5-4433-87C0-68B6B72699C7")


def files(folder):
    return {str(f.relative_to(folder)): f.read_bytes() for f in folder.rglob("*") if f.is_file()}


def sums(folder):
    return "".join(f"{hashlib.sha256(data).hexdigest()}  {name}\n" for name, data in sorted(files(folder).items()))


class Driver(unittest.TestCase):
    def test_number(self):
        """The kernel and the test program ask for the driver by its own number, never by the port's version."""
        for file in ("drivers/gpu/X1ECpuMetal.cpp", "drivers/gpu/turnip/tool.m"):
            text = (ROOT / file).read_text()
            self.assertEqual(set(re.findall(r'SurfaceTurnip_" (\w+)', text)), {"SURFACE_DRIVER_ID"}, file)
        with self.assertRaises(ValueError):
            start_update.driver_of(b"\0SurfaceTurnip_27_3_0_1_7\0")
        with self.assertRaises(ValueError):
            start_update.driver_of(b"\0" + DRIVER.encode() + b"\0SurfaceTurnip_27_3_0_1_7\0")
        self.assertEqual(start_update.driver_of(b"\0" + DRIVER.encode() + b"\0"), DRIVER)

    def test_pages_of_16_KB_only_on_trial(self):
        """Neither the version that stays nor the one that a trial falls back to may have them."""
        with tempfile.TemporaryDirectory() as tmp:
            room = Path(tmp)
            for name, args in (("small", "cpus=12"), ("large", "cpus=12 surface-pages=16")):
                (room / name / "EFI/UniXNU").mkdir(parents=True)
                (room / name / "EFI/UniXNU/unixnu.toml").write_text(f'args = "{args}"\n')
            start_update.stays(room / "small")
            for call in (lambda: start_update.stays(room / "large"), lambda: start_update.trial_image(room / "small", room / "large", room / "boot.img")):
                with self.assertRaisesRegex(ValueError, "only for a version on trial"):
                    call()

    def test_files(self):
        """What was built last is what the number stands for. Another driver needs a new number and new sums."""
        self.assertEqual([line.split("  ")[1] for line in SUMS.read_text().splitlines()],
                         ["Contents/" + n for n in ("Info.plist", "MacOS/TurnipMetal", "Resources/compiler.identity", "Resources/libAdrenoCompiler.dylib", "_CodeSignature/CodeResources")])
        built = ROOT / "build/surface-m7/turnipmetal/out/TurnipMetal.bundle"
        if not built.is_dir():
            self.skipTest("the driver was not built here")
        self.assertEqual(sums(built), SUMS.read_text())


class Start(unittest.TestCase):
    def setUp(self):
        images.alone(self)
        room = tempfile.TemporaryDirectory()
        self.addCleanup(room.cleanup)
        self.room = Path(room.name)
        # A small driver with a signature of its own, in both places where the Surface has it.
        self.first, self.second = self.room / f"GPUBundles/{DRIVER}.bundle", self.room / f"Caches/{DRIVER}.bundle"
        (self.first / "Contents/MacOS").mkdir(parents=True)
        (self.first / "Contents/Info.plist").write_bytes(plistlib.dumps(dict(CFBundleIdentifier="test.driver", CFBundleExecutable="driver", CFBundlePackageType="BNDL")))
        subprocess.run(["clang", "-bundle", "-x", "c", "-", "-o", self.first / "Contents/MacOS/driver"], input=b"int driver(void) { return 1; }\n", check=True)
        subprocess.run(["codesign", "-f", "-s", "-", self.first], check=True, capture_output=True)
        shutil.copytree(self.first, self.second)
        # A disk with a partition of Windows on each side of ours.
        kernel = os.urandom(1 << 20) + b"\0" + DRIVER.encode() + b"\0" + os.urandom(1 << 20)
        self.new, self.old = (bytes(4096 * 3) + last_words.content() + kernel + os.urandom(1 << 20)).ljust(8 << 20, b"\0"), os.urandom(8 << 20)
        at, table = 2048, []
        for kind, mib in ((WINDOWS, 4), (layout.BOOT, 8), (WINDOWS, 4)):
            table.append(layout.entry(kind, at, at + mib * 2048 - 1))
            at += mib * 2048
        head, tail = layout.tables(table, at + 2048)
        self.place = (2048 + 4 * 2048) * 512
        around = os.urandom((at + 2048) * 512)
        self.disk = self.room / "disk.img"
        self.disk.write_bytes(head + around[len(head):self.place] + self.old + around[self.place + len(self.old):-len(tail)] + tail)
        self.before = self.disk.read_bytes()
        # The folder as start_update.py makes it; the script itself differs only in where it looks for the driver.
        (self.room / "boot.img").write_bytes(self.new)
        (self.room / "m5.kc").write_bytes(kernel)
        with mock.patch.object(layout, "OWN", (("boot", layout.BOOT, 8),)):
            start_update.prepare(self.room / "boot.img", self.room / "m5.kc", self.room / "update")
            # An image without the place for the kernel's last words, or with a hole in it, does not get there.
            for wrong in (self.new.replace(last_words.MARK, bytes(16)), self.new[:4096 * 50] + bytes(4096) + self.new[4096 * 51:]):
                (self.room / "wrong.img").write_bytes(wrong)
                with self.assertRaisesRegex(ValueError, "last words"):
                    start_update.prepare(self.room / "wrong.img", self.room / "m5.kc", self.room / "wrong")
        (self.room / "update/driver.sums").write_text(sums(self.first))
        script = self.room / "update/start.sh"
        text = script.read_text()
        for old, new in (("/Library/GPUBundles/$DRIVER.bundle", str(self.room / "GPUBundles/$DRIVER.bundle")), ("/System/Library/Caches/$DRIVER.bundle", str(self.room / "Caches/$DRIVER.bundle"))):
            self.assertEqual(text.count(old), 1)
            text = text.replace(old, new)
        script.write_text(text)
        info = plistlib.loads(subprocess.run(["hdiutil", "attach", "-nomount", "-noverify", "-plist", "-imagekey", "diskimage-class=CRawDiskImage", self.disk],
                                             check=True, capture_output=True).stdout)
        whole, = (e["dev-entry"] for e in info["system-entities"] if e.get("content-hint") == "GUID_partition_scheme")
        self.addCleanup(subprocess.run, ["hdiutil", "detach", "-force", whole], capture_output=True)
        self.whole = whole

    def run_it(self, *words):
        done = subprocess.run(["sh", str(self.room / "update/start.sh"), *words], capture_output=True, text=True, timeout=60)
        return done.returncode, done.stdout + done.stderr

    def refused(self, reason):
        for words in ((), ("--write",)):
            code, said = self.run_it(*words)
            self.assertEqual(code, 1, said)
            self.assertIn(reason, said)
            self.assertIn("nothing was written", said)
        self.assertEqual(self.disk.read_bytes(), self.before)
        self.assertFalse(list((self.room / "update").glob("before*")))

    def test_writes_only_with_the_driver(self):
        moved = self.room / "elsewhere"
        for place in (self.first, self.second):         # 27.3-0.1.7: not there under that name
            place.rename(moved)
            self.refused("needs the graphics driver")
            moved.rename(place)
        code = self.first / "Contents/MacOS/driver"     # another driver under the same name
        good = code.read_bytes()
        code.write_bytes(good[:-1] + bytes([good[-1] ^ 1]))
        self.refused("is not the one")
        code.write_bytes(good)
        more = self.first / "Contents/more"
        more.write_text("x")
        self.refused("is not the one")
        more.unlink()
        image = self.room / "update/boot.img.gz"        # not all of it arrived
        sent = image.read_bytes()
        image.write_bytes(gzip.compress(self.new[:-1] + b"x"))
        self.refused("did not arrive whole")
        image.write_bytes(sent)

        code, said = self.run_it()
        self.assertEqual((code, self.disk.read_bytes()), (0, self.before), said)
        code, said = self.run_it("--write")
        self.assertEqual(code, 0, said)
        self.assertIn(f"PASS: {start_update.VERSION['VERSION']} was written and read back", said)
        end = self.place + len(self.new)
        self.assertEqual(self.disk.read_bytes(), self.before[:self.place] + self.new + self.before[end:])
        self.assertEqual(gzip.decompress((self.room / "update/before.img.gz").read_bytes()), self.old)


if __name__ == "__main__":
    unittest.main()

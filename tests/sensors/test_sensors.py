# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""The sensors behind the audio processor: the files it gets (27.3-0.1.10), and what is asked of them and heard."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
THIRD = ROOT / "third_party/snapdragon-hackintosh/stage1-kc/native-display"
FLAGS = ["-Wall", "-Wextra", "-Werror", "-g", "-O1", "-fsanitize=address,undefined", "-fno-sanitize-recover=all"]


class Sensors(unittest.TestCase):
    def run_one(self, source, *parts):
        with tempfile.TemporaryDirectory() as tmp:
            objects = []
            for part in parts:
                objects.append(Path(tmp) / (part.name + ".o"))
                subprocess.run(["clang", "-c", "-Wall", "-g", "-fsanitize=address,undefined", part, "-o", objects[-1]], check=True)
            tool = Path(tmp) / "test"
            subprocess.run(["clang++", "-std=c++20", *FLAGS, Path(__file__).with_name(source), *objects, "-o", tool], check=True)
            done = subprocess.run([tool], capture_output=True, text=True)
            self.assertEqual((done.returncode, done.stdout.splitlines()[-1:]), (0, ["PASS"]), done.stderr[-2000:])

    def test_parts(self):
        with ThreadPoolExecutor() as pool:
            for one in [pool.submit(self.run_one, "test_files.cpp"), pool.submit(self.run_one, "test_motion.cpp", THIRD / "QcomQrtr.c")]:
                one.result()

    def test_names(self):
        """The names by which the drivers and the program that turns the picture find each other."""
        read = lambda name: (ROOT / name).read_text()
        device, audio, program = read("drivers/sensors/MotionDevice.h"), read("drivers/audio/SurfaceAudio.cpp"), read("userspace/rotation/SurfaceRotation.m")
        self.assertIn('@"SurfaceMotionDevice"', program)
        self.assertIn('say("SurfaceEdge"', audio)
        self.assertIn('number(@"SurfaceEdge"', program)
        self.assertIn('IORegistryEntrySetCFProperty(gDriver, CFSTR("SurfaceRotation")', program)
        self.assertIn('r->setProperty("SurfaceRotation", to, 32)', device)
        for reader in ("drivers/audio/SurfaceAudio.cpp", "drivers/buttons/SurfaceButtons.cpp", "drivers/touch/TouchDriver.h"):
            self.assertIn('numberResource("SurfaceRotation")', read(reader))
        # An empty battery (27.3-1.1.21).
        battery = read("platform/sam/SurfaceSAM.cpp")
        self.assertIn('setProperty("SurfaceEnding", seconds, 32)', battery)
        self.assertIn('all->getObject("SurfaceEndAnswer")', battery)
        for word in ('CFSTR("SurfaceEnding")', 'CFSTR("SurfaceEndAnswer")', 'IOServiceMatching("SurfaceSAM")'):
            self.assertEqual(program.count(word), 1, word)
        # The user is asked only by the command, and nothing is sent without their yes.
        self.assertEqual((program.count("AESendMessage("), program.count("kAEDoNotPromptForUserConsent"), program.count("mayEnd(true)"), program.count("shutDown(true, false)")), (1, 1, 1, 1))
        self.assertNotIn("shutDown(true, true)", program)
        body = battery[battery.index("IOReturn SurfaceSAM::setProperties"):]
        self.assertLess(body.index("kIOReturnNotPrivileged"), body.index("&sooner, true"))
        self.assertLess(body.index("kIOReturnNotReady"), body.index("&sooner, true"))
        # The angle comes from a program: whoever may not set it is refused before it is looked at.
        body = device[device.index("IOReturn setProperties"):]
        self.assertLess(body.index("kIOReturnNotPrivileged"), body.index("unsigned64BitValue"))


if __name__ == "__main__":
    unittest.main()

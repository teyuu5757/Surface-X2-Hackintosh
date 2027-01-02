# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""How often the loops look that cannot be told (platform/QuietPace.h), the sleep of those that can (platform/LineWake.h), and how the SAM's answers are waited for (platform/sam/SerialPace.h)."""
from pathlib import Path
import subprocess
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]


class Quiet(unittest.TestCase):
    def run_host(self, name):
        with tempfile.TemporaryDirectory() as scratch:
            test = Path(scratch) / name
            subprocess.run(["clang++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                            "-fno-sanitize-recover=all", HERE / (name + ".cpp"), "-o", test], check=True)
            subprocess.run([test], check=True, timeout=60)

    def test_pace(self):
        self.run_host("quiet")

    def test_wake(self):
        self.run_host("wake")

    def test_serial(self):
        self.run_host("serial_pace")

    def test_switches(self):
        """Every start begins with level 1, none of the three begins with an interrupt, and a word is on the disk before one is switched on."""
        for name, level in {"platform/sam/SerialPace.h": "uint32_t level = Awake,", "drivers/audio/SoundPace.h": "uint32_t level = 1,",
                            "drivers/buttons/SurfaceButtons.cpp": "uint32_t level = 1,"}.items():
            self.assertIn(level, (ROOT / name).read_text(), name)
        self.run_host("pace_switch")
        # The SAM's thread turns the engine's interrupt off before it lets go of the engine, and who ends it wakes it.
        sam = (ROOT / "platform/sam/SurfaceSAM.cpp").read_text()
        self.assertLess(sam.index("engine.stop(port);"), sam.index("port.release();"))
        ending = sam[sam.index("IOReturn SurfaceSAM::ending("):sam.index("void SurfaceSAM::heard(")]
        self.assertLess(ending.index("&d->leaving, true"), ending.index("d->engine.wake.kick();"))
        # So does whoever wants sound.
        audio = (ROOT / "drivers/audio/SurfaceAudio.cpp").read_text()
        want = audio[audio.index("IOReturn SurfaceAudio::want("):audio.index("bool SurfaceAudio::pull(")]
        self.assertLess(want.index("asked[side] = true;"), want.index("p->wake.kick();"))

    def test_used(self):
        """Every loop that has been slowed down still takes its rest from the rule."""
        for name, words in {"drivers/bluetooth/BluetoothDriver.h": "quiet.rest(uptimeMs(), moved)",
                            "drivers/npu/SurfaceNpu.cpp": "quiet.rest(unsigned(now), h.open && made != asked)",
                            "drivers/gpu/GpuTrial.h": "quiet.rest(now/1000,worked)"}.items():
            self.assertIn(words, (ROOT / name).read_text(), name)


if __name__ == "__main__":
    unittest.main()

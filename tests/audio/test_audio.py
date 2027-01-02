# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""27.3-0.1.10. The sound driver's parts that need no hardware, and what keeps the speakers and the microphones safe."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
FLAGS = ["-Wall", "-Wextra", "-Werror", "-g", "-fsanitize=address,undefined"]


class Audio(unittest.TestCase):
    def test_parts(self):
        with tempfile.TemporaryDirectory() as tmp:
            objects = []
            for part in ():
                objects.append(Path(tmp) / (Path(part).name + ".o"))
                subprocess.run(["clang", "-c", "-Wall", "-g", "-fsanitize=address,undefined", ROOT / part, "-o", objects[-1]], check=True)
            tool = Path(tmp) / "test"
            subprocess.run(["clang++", "-std=c++20", *FLAGS, Path(__file__).with_name("test_sound.cpp"), *objects, "-o", tool], check=True)
            done = subprocess.run([tool], capture_output=True, text=True)
            self.assertEqual((done.returncode, done.stdout.splitlines()[-1:]), (0, ["PASS"]), done.stderr[-2000:])

    def test_pace(self):
        """How often the thread looks without sound and with it, and the doorbell."""
        with tempfile.TemporaryDirectory() as tmp:
            tool = Path(tmp) / "test"
            subprocess.run(["clang++", "-std=c++17", "-O1", *FLAGS, Path(__file__).with_name("sound_pace.cpp"), "-o", tool], check=True)
            subprocess.run([tool], check=True, timeout=60)

    def test_quiet(self):
        """The gain of the amplifiers is the lowest there is, and the speaker block cannot be made louder than Linux lets it on this model. A
        higher number in 0x34b1 is quieter: whoever lowers it makes the speakers louder (27.3-0.1.9 nearly did)."""
        text = (ROOT / "drivers/audio/Codec.cpp").read_text()
        self.assertIn("setByte(d, 0x34b1, 0x3f, (25 << 1) | 1)", text)
        self.assertIn("io.volume > 0 ? 0 : io.volume", text)
        driver = (ROOT / "drivers/audio/SurfaceAudio.cpp").read_text()
        self.assertRegex(driver, r"constexpr int8_t speakers = (0|-[1-9][0-9]?);")
        # With 0 dB only behind the limiter.
        plugin = (ROOT / "drivers/audio/hal/SurfaceAudioPlugIn.c").read_text()
        self.assertLess(plugin.index("loudness_run(&gLoudness"), plugin.index("floatToS16(pcm["))

    def test_loudness(self):
        with tempfile.TemporaryDirectory() as tmp:
            tool = Path(tmp) / "test"
            subprocess.run(["clang", "-O1", *FLAGS, Path(__file__).with_name("test_loudness.c"), "-o", tool], check=True)
            done = subprocess.run([tool], capture_output=True, text=True)
            self.assertEqual((done.returncode, done.stdout.splitlines()[-1:]), (0, ["PASS"]), done.stderr[-2000:])

    def test_voice(self):
        with tempfile.TemporaryDirectory() as tmp:
            tool = Path(tmp) / "test"
            subprocess.run(["clang", "-O1", *FLAGS, Path(__file__).with_name("test_voice.c"), "-o", tool], check=True)
            done = subprocess.run([tool], capture_output=True, text=True, timeout=60)
            self.assertEqual((done.returncode, done.stdout.splitlines()[-1:]), (0, ["PASS"]), done.stdout + done.stderr[-2000:])
        # Without values it is the old sound; whatever works, a limiter comes before the 16 bits; and measured values never work without the bands.
        driver, plugin, voice = ((ROOT / "drivers/audio" / name).read_text() for name in ("SurfaceAudio.cpp", "hal/SurfaceAudioPlugIn.c", "hal/Voice.h"))
        self.assertIn("return gWhy ? 0 : gValues.serial ? parts : parts & ~(unsigned)(M8VoiceBends | M8VoiceMatch);", plugin)
        self.assertIn("r.voice(version, set.parts, set.values, crossed, maker)", driver)
        self.assertLess(plugin.index("voice_run(&gVoice"), plugin.index("voice_round(&gVoice"))
        self.assertLess(voice.index("section_run(&v->high, x + 1e-20)"), voice.index("section_run(&v->bend[k], x)"))
        self.assertLess(voice.index("guard_run(&v->band[0], v->at, low, v->ceiling[0])"), voice.index("guard_run(&v->all, v->at, x, LOUD_CEILING)"))

    def test_values(self):
        """The line of numbers on its way through the kernel."""
        with tempfile.TemporaryDirectory() as tmp:
            tool = Path(tmp) / "test"
            subprocess.run(["clang++", "-std=c++20", "-O1", *FLAGS, Path(__file__).with_name("sound_voice.cpp"), "-o", tool], check=True)
            done = subprocess.run([tool], capture_output=True, text=True, timeout=60)
            self.assertEqual((done.returncode, done.stdout), (0, "PASS\n"), done.stderr[-2000:])
        # The correction of second harmonics: as Linux has it, back to what it was, and never a reason to stop.
        codec = (ROOT / "drivers/audio/Codec.cpp").read_text()
        self.assertIn("a + 0x30, 0x3f, 0x11) && change(output, Page::WSA, a + 4, 4, 4)", codec)
        self.assertIn("a + 4, 4, 0) && change(output, Page::WSA, a + 0x30, 0x3f, 0)", codec)
        self.assertIn("if (second) (void)correct(true);", codec)

    def plugin(self, name):
        with tempfile.TemporaryDirectory() as tmp:
            tool = Path(tmp) / "test"
            subprocess.run(["clang", "-O1", *FLAGS, "-Wno-unused-function", Path(__file__).with_name(name), "-framework", "CoreAudio", "-framework", "CoreFoundation", "-framework", "IOKit",
                            "-o", tool], check=True)
            done = subprocess.run([tool], capture_output=True, text=True, timeout=60)
            self.assertEqual((done.returncode, done.stdout.splitlines()[-1:]), (0, ["PASS"]), done.stdout + done.stderr[-2000:])

    def test_old_sound(self):
        """Without values, with refused ones and with the switch off: the old sound to the last bit."""
        self.plugin("test_plugin.c")

    def test_clock(self):
        """The time that the plug-in tells, to a sound service that has 24 MHz written into it."""
        self.plugin("test_clock.c")
        # The beat goes on from the last piece, with those counted that were played before anybody was heard.
        driver = (ROOT / "drivers/audio/SurfaceAudio.cpp").read_text()
        self.assertIn("ring->begin(side, last, length, p.done - (p.in - p.out))", driver)

    def test_closed(self):
        """Only the system's sound service, or root, gets at the microphones."""
        driver = (ROOT / "drivers/audio/SurfaceAudio.cpp").read_text()
        client = driver[driver.index("IOReturn SurfaceAudio::newUserClient"):]
        self.assertLess(client.index("who != soundServer && who"), client.index("OSTypeAlloc"))
        self.assertIn("uid_t soundServer = 202;", driver)


if __name__ == "__main__":
    unittest.main()

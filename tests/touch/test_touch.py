# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""What macOS hears of a finger, how often the panel is looked at, and the lines about it."""
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(ROOT / "diagnostics"))
import report


class Touch(unittest.TestCase):
    def build(self, name, folder=None, *more):
        with tempfile.TemporaryDirectory() as scratch:
            test = Path(scratch) / name
            extra = ["-I", str(folder)] if folder else []
            subprocess.run(["clang++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                            "-fno-sanitize-recover=all", *more, *extra, HERE / (name + ".cpp"), "-o", test], check=True)
            subprocess.run([test], check=True, timeout=60)

    def test_gestures(self):
        """The driver's own code between the panel's report and the system's."""
        text = (ROOT / "drivers/touch/TouchDriver.h").read_text()
        ours = text[text.index("    // True: the finger is ours"):text.index("    void event(const uint8_t *p, unsigned len)")]
        moved = text[text.index("        const uint64_t stamp = nowUs(nullptr);\n        if (now.count && !touched)"):]
        moved = moved[:moved.index("\n    }\n")]
        self.assertIn("                    if (screen) climb(at);\n", text)
        idle, = re.findall(r"if \(screen && (gestures\.due\(at\)\) \{.*\})", text)
        with tempfile.TemporaryDirectory() as folder:
            (Path(folder) / "touch_driver.inc").write_text(
                ours + "    void moved()\n    {\n" + moved + "\n    }\n    void idle(uint64_t at)\n    {\n        if (" + idle + "\n        climb(at);\n    }\n")
            self.build("gestures", folder)

    def test_taps(self):
        """The number of fingers that were put down, and nothing else of them, for who asks for it."""
        text = (ROOT / "drivers/touch/TouchDriver.h").read_text()
        hand = text[text.index("    void hand(uint64_t us)"):text.index("    // The panel is gone or says nothing")]
        with tempfile.TemporaryDirectory() as folder:
            (Path(folder) / "touch_hand.inc").write_text(hand)
            self.build("taps", folder)
        tapped = text[text.index("void tapped("):text.index("// An event service appears above")]
        self.assertEqual(re.findall(r'setProperty\("(\w+)", (\w+), 32\)', tapped), [("SurfaceTaps", "downs")])
        self.assertEqual(len(re.findall(r"messageClients\(", text)), 1)
        self.assertEqual(re.findall(r'"SurfaceTaps", (\w+), 32', text), ["0ull", "downs"])         # there from the start, before the first finger

    def test_pace(self):
        self.build("pace")

    def test_rest(self):
        """The controller sleeps while the display is dark, and comes back whatever it does; and where the driver meets that."""
        self.build("rest")
        driver = (ROOT / "drivers/touch/TouchDriver.h").read_text()
        said = driver[driver.index("    struct Panel {"):]
        with tempfile.TemporaryDirectory() as folder:
            (Path(folder) / "touch_panel.inc").write_text(said[:said.index("\n    };\n") + 8])
            self.build("panel", folder, "-Wno-unused-function", "-Wno-unused-const-variable")
        loop = driver[driver.index("    void run(IOService *service, bool powerMatched)"):]
        places = [loop.index(t) for t in ("if (const unsigned ms = rests()) { IOSleep(ms); continue; }", "i2c_hid_step(&hid)", "if (!rest.times) break;", "wake.rest(")]
        self.assertEqual(places, sorted(places))                            # nothing is read while it rests, and after a rest no failure ends the thread
        self.assertIn("inline unsigned restWanted = 2, restKnown = 0;", driver)
        self.assertIn("rest.turn(s && TouchTrust::wants(__atomic_load_n(&restWanted, __ATOMIC_RELAXED), __atomic_load_n(&restKnown, __ATOMIC_RELAXED)), s && Shared::read(s->dark))", driver)
        switch = (ROOT / "drivers/touch/SurfaceTouch.cpp").read_text()
        self.assertNotIn("CTLFLAG_ANYBODY", switch)

    def test_pin(self):
        self.build("pin")

    def test_repairs(self):
        text = (ROOT / "drivers/touch/TouchDriver.h").read_text()
        self.assertIn("cfg.max_reinit = 3;", text)
        self.assertIn("if (looks.healed(at, hid.stats.transfer_errors)) hid.reinits = 0;", text)
        step = (ROOT / "drivers/touch/i2c-hid/i2c-hid.c").read_text()
        self.assertIn("if (++d->reinits > d->cfg.max_reinit)", step)

    def test_journal(self):
        rate = "touchrate most=118 quick=900 slow=4000 late=3 repairs=0"
        self.assertEqual(report.decode("Surface M61 " + rate)[1]["most"], 118)
        self.assertEqual(report.decode("Surface M61 touchedge docks=4 late=9")[1]["docks"], 4)
        self.assertEqual(report.decode("Surface M61 touchwake phase=2 rang=90 missed=0 empty=0 rounds=88 code=0 config=a002")[1]["rang"], 90)
        kinds = "touchkinds screens=1 pens=1 trackpads=0 digitizers=1 others=3 places=5 unsure=0"
        row = report.decode("Surface M61 " + kinds)[1]
        self.assertEqual((row["pen"], row["marks_palms"]), (True, True))
        self.assertIsNone(report.decode("Surface M61 " + kinds.replace("places=5", "places=11")))


if __name__ == "__main__":
    unittest.main()

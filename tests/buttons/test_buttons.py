# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / "diagnostics"), str(ROOT / "kernel")]
import collection
import report

LINE = ("Surface M61 buttons why=0 powerkind=901 leftkind=1310 leftmode=8000 rightkind=1310 rightmode=8000 powerbits=10 leftbits=1 rightbits=1 left=3 right=2 power=1 given=0 sent=10 refused=0 missed=0")


class Buttons(unittest.TestCase):
    def test_model(self):
        with tempfile.TemporaryDirectory() as directory:
            binary = Path(directory) / "buttons"
            subprocess.run(["clang++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            str(ROOT / "tests/buttons/buttons.cpp"), "-o", str(binary)], check=True)
            print(subprocess.run([str(binary)], check=True, capture_output=True, text=True).stdout, end="")

    def test_waits(self):
        """The driver's thread waits for the chips on the clock, and only the switch brings the sleeps back."""
        driver = (ROOT / "drivers/buttons/SurfaceButtons.cpp").read_text()
        self.assertIn("using Chips = surface6::PmicRead<LookBus, 3>;", driver)
        self.assertEqual(driver.count("IODelay("), 1)
        self.assertIn("if (naps) IODelay(us); else StillBus::pause(us);", driver)
        self.assertIn("IOSleep(bad ? unsigned(surface6::Buttons::idleMs) : buttons.rest(now));", driver)

    def test_journal(self):
        row = report.decode(LINE)[1]
        self.assertEqual(report.decode(LINE.replace("given=0", "given=1 sleeps=2"))[1]["sleeps"], 2)
        self.assertEqual(report.decode(LINE.replace("given=0", "given=1 sleeps=2 lights=3"))[1]["lights"], 3)
        self.assertEqual((row["reason"], row["left_readable"], row["power_readable"], row["right_readable"]), ("read", True, True, True))
        off = report.decode(LINE.replace("leftmode=8000", "leftmode=0"))[1]
        self.assertEqual((off["left_readable"], off["power_readable"], off["right_readable"]), (False, True, True))
        pins = report.decode("Surface M61 buttonpins pinpage=188 n=3 states=90ff25")[1]["pins"]
        self.assertEqual(pins, [dict(on=True, way="in", high=True, pull=0), None, dict(on=False, way="out", high=False, pull=5)])
        self.assertEqual(len(report.decode("Surface M61 buttonpins pinpage=188 n=18 states=" + "90" * 18)[1]["pins"]), 18)
        self.assertIsNone(report.decode("Surface M61 buttonpins pinpage=188 n=2 states=909090"))
        self.assertEqual(report.decode("Surface M61 buttonmoves pinpage=2589 level=0 at=90000 changes=1")[1]["pinpage"], 0x2589)
        self.assertEqual(report.decode(LINE.replace("why=0", "why=16"))[1]["reason"], "no-map")
        for bad in (LINE.replace("why=0", "why=19"), LINE.replace("given=0", "given=2"), LINE.replace("refused=0", "refused=11")):
            self.assertIsNone(report.decode(bad), bad)

    def test_in_the_collection(self):
        """The system's own HID driver takes the device, and the build knows every file of it."""
        source = (ROOT / "kernel/collection.py").read_text()
        event = source.split('personalities["SurfaceButtonsEvent"]')[1].split("}\n    if unit")[0]
        for word in ('"IOProviderClass": "SurfaceButtonsDevice"', '"DeviceUsagePage": 12, "DeviceUsage": 1'):
            self.assertIn(word, event)
        driver = (ROOT / collection.TABLET["SurfaceButtons"]).read_text()
        self.assertIn("class SurfaceButtonsDevice : public IOHIDDevice", driver)
        # The chips can only be read: no other register of the bus is ever written.
        for name in ("drivers/buttons/SurfaceButtons.cpp", "drivers/buttons/Buttons.h"):
            text = (ROOT / name).read_text()
            self.assertNotIn(".set(", text)
            self.assertNotIn("channels", text)
        # 27.3-0.2.2 took a pin that moved by itself for a button, and the volume went up without end. What the system gets comes from the three
        # fixed places alone, and no other pin is read.
        self.assertEqual(driver.count("device->show("), 3)                              # the volume, and the power key's press and its end
        self.assertIn("held = buttons.look(pages.pressed(state[0], state[1], state[2]), !bad, now);", driver)
        self.assertIn("report = surface6::buttonsReport(sides.look(held, ", driver)
        self.assertNotIn("readChannel", driver)
        # The power button is no key of the volume's report. Sleep is asked of the kernel, and only while it is switched on.
        self.assertIn("power.look(held & surface6::PowerButton, all && read(all->dark), all ? read(all->taps) : 0, x1e_sleep_enabled(), now)", driver)
        self.assertIn("case surface6::PowerPress::Sleep:\n            if (auto *root = getPMRootDomain()) (void)root->receivePowerNotification(kIOPMSleepNow);", driver)
        display = (ROOT / "drivers/display/SurfaceDisplay.cpp").read_text()
        self.assertIn("surface6::Shared::store(s->dark, !enabled);\n        powerstate_notify(true, enabled);", display)
        # A processor whose interrupts are off must not sleep.
        still = driver.split("struct StillBus {")[1].split("\n};")[0]
        self.assertIn("counter() - from < ticks", still)
        self.assertNotIn("IODelay", still)
        self.assertIn("StillBus, 1> chip", driver.split("struct Waker {")[1].split("\n};")[0])


if __name__ == "__main__":
    unittest.main()

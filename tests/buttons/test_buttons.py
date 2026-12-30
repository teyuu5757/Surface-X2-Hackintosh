# SPDX-License-Identifier: MIT
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / "diagnostics"), str(ROOT / "kernel")]
import collection
import report

LINE = ("Surface M61 buttons why=0 powerkind=901 upkind=1010 upmode=8000 powerbits=0 upbits=1 up=3 down=2 power=1 given=0 sent=10 refused=0 missed=0")


class Buttons(unittest.TestCase):
    def test_model(self):
        with tempfile.TemporaryDirectory() as directory:
            binary = Path(directory) / "buttons"
            subprocess.run(["clang++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            str(ROOT / "tests/buttons/buttons.cpp"), "-o", str(binary)], check=True)
            print(subprocess.run([str(binary)], check=True, capture_output=True, text=True).stdout, end="")

    def test_journal(self):
        row = report.decode(LINE)[1]
        self.assertEqual((row["reason"], row["volume_up"], row["volume_down"]), ("read", True, True))
        off = report.decode(LINE.replace("upmode=8000", "upmode=0"))[1]
        self.assertEqual((off["volume_up"], off["volume_down"]), (False, True))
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


if __name__ == "__main__":
    unittest.main()

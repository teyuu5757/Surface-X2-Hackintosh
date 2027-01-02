# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""How often a USB host with something in its ports is looked at, and how its thread hears macOS's doorbell (drivers/usb/UsbPace.h)."""
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "kernel"))
import collection


class Pace(unittest.TestCase):
    def test_rule(self):
        with tempfile.TemporaryDirectory() as work:
            test = Path(work) / "pace"
            subprocess.run(["clang++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            ROOT / "tests/usb/pace.cpp", "-o", test], check=True)
            subprocess.run([test], check=True, timeout=60)

    def test_used(self):
        """The thread takes its rest from the rule, the doorbell goes to macOS's own method first, and whoever has it is known before macOS starts."""
        host = re.sub(r"//[^\n]*", "", (ROOT / "drivers/usb/SurfaceHost.cpp").read_text())
        for steps in (("void SurfaceHost::service(", "action(slot.target", "came |= 1u << i;", "controller.pace.rest(", "controller.pace.wait("),
                      ("bool start(IOService *host) override", "&c->apple, this", "return AppleUSBXHCI::start(host)"),
                      ("opaque398_101095(unsigned slot", "AppleUSBXHCI::opaque398_101095(slot, target)", "c->pace.bell(slot, target)", "thread_wakeup(", "return result;")):
            at = 0
            for step in steps:
                at = host.index(step, at) + len(step)

    def test_slot(self):
        """Only the doorbell of the collection that is known gets its arguments."""
        slots = [["0x0", "0x0", ""]] * 427
        slots[398] = ["0x1", "0xed5", "__ZN12AppleUSBXHCI12ringDoorbellEjj"]
        header = "virtual void opaque397_148090();\nvirtual void opaque398_178090();\n"
        self.assertEqual(collection.doorbell_slot(header, slots),
                         "virtual void opaque397_148090();\nvirtual unsigned long long opaque398_101095(unsigned int, unsigned int);\n")
        for bad in (["0x1", "0xed6", slots[398][2]], ["0x1", "0xed5", "__ZN12AppleUSBXHCI5resetEv"]):
            with self.assertRaises(ValueError):
                collection.doorbell_slot(header, slots[:398] + [bad] + slots[399:])
        for text in (header + header, "virtual void opaque397_148090();\n"):
            with self.assertRaises(ValueError):
                collection.doorbell_slot(text, slots)


if __name__ == "__main__":
    unittest.main()

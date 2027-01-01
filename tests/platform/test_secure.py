# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Calls to the secure world: one at a time (secure.cpp), and in every driver by the same way."""
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class Secure(unittest.TestCase):
    def test_turns(self):
        with tempfile.TemporaryDirectory() as work:
            for name, check in (("a", "-fsanitize=address,undefined"), ("t", "-fsanitize=thread")):
                subprocess.run(["clang++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror", check, str(Path(__file__).with_name("secure.cpp")), "-o", f"{work}/{name}"], check=True)
                print(subprocess.run([f"{work}/{name}"], check=True, timeout=60, capture_output=True, text=True).stdout, end="")

    def test_one_way(self):
        """27.3-0.3.1 had two drivers that called at the same moment, and both were left without an answer. The machine's end is the only other call."""
        found = {}
        for folder in ("platform", "drivers"):
            for p in (ROOT / folder).rglob("*"):
                if p.suffix in (".h", ".cpp", ".c", ".inc") and "smc #0" in (text := re.sub(r"//.*", "", p.read_text(errors="replace"))):
                    found[p.relative_to(ROOT).as_posix()] = text
        self.assertEqual(set(found), {"platform/HardBoard.h", "platform/SurfaceOff.cpp", "drivers/gpu/GpuDriver.h"})
        for name in ("platform/HardBoard.h", "drivers/gpu/GpuDriver.h"):
            self.assertEqual(found[name].count("smc #0"), 1)
            self.assertEqual(found[name].count("SecureCall::make("), 1)
            self.assertLess(found[name].index("SecureCall::make("), found[name].index("smc #0"))

    def test_watch(self):
        """How long the machine goes on without a word from root (27.3-0.7.0 for a version on trial, 27.3-0.8.1 at any time)."""
        with tempfile.TemporaryDirectory() as work:
            subprocess.run(["clang++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror", "-fsanitize=thread", Path(__file__).with_name("watch.cpp"), "-o", f"{work}/t"], check=True)
            print(subprocess.run([f"{work}/t"], check=True, timeout=60, capture_output=True, text=True).stdout, end="")

    def test_trial(self):
        """A version on trial: loader, kernel and installer mean the same by it, and it touches nothing of the firmware's but a variable of its own."""
        loader, menu, kernel, upstream = ((ROOT / f).read_text() for f in ("boot/OwnStart.h", "boot/TrialStart.h", "platform/SurfaceOff.cpp", "kernel/patches/xnu-x1e/0029-x1e-boot-hang-watchdog.patch"))
        self.assertIn('" x1e-boot-wdog=480"', loader)
        for text in (kernel, upstream):
            self.assertIn('PE_parse_boot_argn("x1e-boot-wdog"', text)
            self.assertIn("debug.x1e_boot_wdog=0", text)
        self.assertIn(r'L"\\EFI\\Trial\\"', loader)
        self.assertIn(r'SURFACE_TRIAL_DIR     L"\\EFI\\Trial"', menu)
        code = re.sub(r"//.*", "", menu)
        self.assertEqual(re.findall(r"SetVariable \((\w+)", code), ["SURFACE_TRIAL_NAME"])
        self.assertNotIn("Boot", "".join(re.findall(r'L"[^"]*"', code)))


if __name__ == "__main__":
    unittest.main()

# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""The two USB controllers, their service threads and the owner of a socket."""
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


def code(path):
    return re.sub(r"//[^\n]*", "", (ROOT / path).read_text())


def build(work):
    binary = Path(work) / "rest"
    subprocess.run(["clang++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror",
                    "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                    ROOT / "tests/usb/rest.cpp", "-o", binary], check=True)
    return binary


class Rest(unittest.TestCase):
    def test_rest(self):
        """Advance both sockets even inside the other one's power calls."""
        with tempfile.TemporaryDirectory() as work:
            done = subprocess.run([build(work)], capture_output=True, text=True, timeout=20)
            self.assertEqual((done.returncode, done.stdout), (0, "rest: 498 cases\n"), done.stderr)

    def test_order(self):
        """Check the parts of the model that cross the kernel boundary."""
        def order(body, *steps):
            pos = 0
            for step in steps:
                pos = body.index(step, pos) + len(step)

        driver = code("drivers/usb/UsbRestDriver.h")
        host = code("drivers/usb/SurfaceHost.cpp")
        board = code("drivers/usb4/SurfaceUSB4.cpp")
        trial = code("drivers/usb4/Usb4Trial.h")
        self.assertIn("bool resting = false", host)
        self.assertIn("bool wanted = false", driver)
        order(driver, "if (on && !startsFromDisk())", "note(p.which, old, false)", "kernel_thread_start(run", "&wanted, on, __ATOMIC_RELEASE")
        order(host, "void SurfaceHost::service(", "&controller.resting", "UsbRestDriver::wait(controller)",
              "continue;", "action(slot.target")
        order(driver, "static void hush(", "IOLockLock(guard)", "&p.controller.resting, on",
              "IOLockWakeup(guard", "IOLockUnlock(guard)")
        order(driver, "static void wait(", "IOLockLock(guard)", "&c.resting", "IOLockSleepDeadline(",
              "IOLockUnlock(guard)")
        order(driver, "static unsigned plug(", "&shared->usbTaken[i], __ATOMIC_SEQ_CST")
        order(driver, "static void sleep(", "__atomic_fetch_or(&shared->usbRests", "plug(p.which)",
              "p.rest.look()", "p.rest.down()", "p.rule.went(", "hush(p, true)")
        order(driver, "static void wake(", "p.rest.up()", "p.rule.came(", "if (!p.why)",
              "__atomic_fetch_and(&shared->usbRests")
        order(driver, "static void run(", "IOLockUnlock(guard)", "p.open()", "p.seen = p.rest.level()", "p.rule.next(",
              "sleep(p)", "wake(p)", "IOSleep(50)")
        # Whoever only asks how it is has no right to macOS's driver, which may go at any time.
        self.assertNotIn("state()", driver[driver.index("static int serve("):driver.index("bool UsbRestPort::mark(")])
        order(board, "bool awake(", "__atomic_store_n(&shared->usbTaken[i], 1u, __ATOMIC_SEQ_CST)",
              "rests(i)", "IOSleep(5)", "return !rests(i)", "void left(", "&shared->usbTaken[i], 0u")
        order(board, "while (trial->plugged_.poll())", "&board->shared->plugs,", "trial->sockets()",
              "&board->shared->plugsAt,", "trial->follow()")
        order(trial, "void follow()", "b.rests(i)", "seen[i] = is", "turn(i,")
        order(trial, "bool take(", "__atomic_exchange_n(&hands[i]", "b.awake(i)", "leave(i)",
              "void leave(", "b.left(i)", "__atomic_store_n(&hands[i], 0u")


if __name__ == "__main__":
    unittest.main()

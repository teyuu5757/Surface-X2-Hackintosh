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
            self.assertEqual((done.returncode, done.stdout), (0, "rest: 983 cases\n"), done.stderr)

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
        self.assertIn("unsigned wanted = 0;", driver)
        self.assertIn("static constexpr unsigned atStart = 1;", driver)
        order(driver, "static void begin(", "Rule::early", "&told, __ATOMIC_ACQUIRE", "choose(atStart)", "thread_terminate")
        order(driver, "if (on && !startsFromDisk())", "note(p.which, old, false)", "kernel_thread_start(run", "&wanted, on, __ATOMIC_RELEASE")
        order(host, "void SurfaceHost::service(", "&controller.resting", "UsbRestDriver::wait(controller)",
              "continue;", "action(slot.target")
        # Both of the controller's own wishes (UsbWishes.h), by its own class, and what came of it is kept by the thread that holds the driver.
        order(driver, "int wish(unsigned to)", "if (!driver) return", "driver->wish(to)", "return 0")
        order(host, "void wish(unsigned long to)", "changePowerStateTo(to)", "changePowerStateToPriv(to)")
        # macOS's setPowerFloor() is a lock that it needs for every device: nothing of ours calls it on a controller, or has it under another name.
        for path in (ROOT / "drivers/usb").glob("*"):
            self.assertNotRegex(code(path.relative_to(ROOT)), r"AppleUSBHostController\d*setPowerFloor|surfaceUsbFloor", path.name)
        self.assertNotIn("saw()", driver[driver.index("static int serve("):driver.index("bool UsbRestPort::mark(")].replace("void UsbRestPort::saw()", ""))
        order(driver, "static void hush(", "IOLockLock(guard)", "&p.controller.resting, on",
              "IOLockWakeup(guard", "IOLockUnlock(guard)")
        order(driver, "static void wait(", "IOLockLock(guard)", "&c.resting", "IOLockSleepDeadline(",
              "IOLockUnlock(guard)")
        order(driver, "static unsigned plug(", "&shared->usbTaken[i], __ATOMIC_SEQ_CST")
        order(driver, "static void sleep(", "__atomic_fetch_or(&shared->usbRests", "plug(p.which)",
              "p.rest.look()", "p.rest.down()", "p.rule.went(", "hush(p, true)")
        order(driver, "static void wake(", "p.rest.up()", "p.rule.came(", "if (!p.why)",
              "__atomic_fetch_and(&shared->usbRests")
        # The second level: the supply is at nominal, confirmed, before a controller is touched, and before the system sleeps or ends.
        order(driver, "static bool nominal(", "IOLockLock(rail)", "p->calm = false", "supply.step.up(now())", "IOLockUnlock(rail)", "return is;")
        order(driver, "static void wake(", "if (!nominal(&p)) return;", "p.rest.up()")
        order(driver, "static IOReturn heard(", "kIOMessageSystemWillSleep", "kIOMessageSystemWillPowerOff", "kIOMessageSystemWillRestart", "held = ends;", "supply.step.up(now(), false)")
        # macOS's driver starts one by itself: before its own part of it. Nobody reads a register while the supply is low, and it is not low before the clocks are slow.
        order(driver, "static void starts(", "p.driver != who", "nominal(&p)", "hush(p, false)")
        host = code("drivers/usb/SurfaceHost.cpp")
        order(host, "IOReturn SurfaceXHCI::setPowerState(", "UsbRestDriver::starts(this)", "return AppleUSBXHCI::setPowerState(to, device)")
        order(driver, "IOLockLock(rail);\n                p.seen = supply.step.low ? p.state() : p.rest.level();")
        order(code("drivers/usb4/Usb4Trial.h"), "int plugged(", "if (b.rests(i)) return 0;", "b.get(usb, 0)")
        order(driver, "bool UsbRestSupply::slow()", "::mainClock(i)", "!= ~0u && !(clock[i] >> 8 & 7)")
        order(driver, "static void look()", "IOLockLock(rail)", "p.calm && surface6::UsbPlug::empty(plug(p.which))", "== 2, calm, held, now())")
        order(driver, "if (!err && on == 2 && !listens)", "supplyNote", "EBUSY", "registerPrioritySleepWakeInterest(heard", "&wanted, on, __ATOMIC_RELEASE")
        order(driver, "static void run(", "IOLockUnlock(guard)", "p.open()", "p.rest.level()", "p.rule.next(",
              "sleep(p)", "wake(p)", "IOSleep(p.rule.pace())")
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

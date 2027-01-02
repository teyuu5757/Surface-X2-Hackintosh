# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""Loops that rest longer in the dark: only when asked, only in the dark, and only those that something else ends early."""
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
PACE = """
#include "platform/Shared.h"
#include <cassert>
using surface6::Shared;
int main()
{
    static Shared s;
    assert(Shared::pace(nullptr, 8, 40) == 8 && Shared::pace(&s, 8, 40) == 8);      // after every start
    Shared::store(s.dark, 1); assert(Shared::pace(&s, 8, 40) == 8);
    Shared::store(s.darkCalm, 1); assert(Shared::pace(&s, 8, 40) == 40);
    Shared::store(s.dark, 0); assert(Shared::pace(&s, 8, 40) == 8);                 // lit: at once
}
"""


def code(name):
    return re.sub(r"//[^\n]*", "", (ROOT / name).read_text())


class Dark(unittest.TestCase):
    def test_pace(self):
        with tempfile.TemporaryDirectory() as work:
            (Path(work) / "pace.cpp").write_text(PACE)
            subprocess.run(["clang++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-I", str(ROOT), f"{work}/pace.cpp", "-o", f"{work}/pace"], check=True)
            subprocess.run([f"{work}/pace"], check=True)

    def test_who(self):
        """Each of the four has its caller, and nobody else uses it: a finger, a key, a plug and the radio are heard of as before."""
        users = {p.relative_to(ROOT).as_posix() for top in ("drivers", "platform") for p in (ROOT / top).rglob("*") if p.suffix in (".h", ".cpp", ".inc") and "Shared::pace(" in p.read_text()}
        self.assertEqual(users, {"drivers/audio/SurfaceAudio.cpp", "drivers/cpu/SurfaceCPU.cpp", "drivers/display/SurfaceDisplay.cpp", "drivers/gpu/GpuDriver.h"})
        sound = code("drivers/audio/SurfaceAudio.cpp")
        self.assertIn("IOLockWakeup(lock, &asked, true);", sound)
        self.assertRegex(sound, r"engine->busy\(\) \|\| now - begun < 20000000 \? 1 : surface6::Shared::pace\([^;]*, 8, 40\)[^;]*;\s*\(void\)IOLockSleepDeadline\(lock, &asked, due")
        cpu = code("drivers/cpu/SurfaceCPU.cpp")
        self.assertIn("nap(!eager && rest && tally[0].samples && busy[0] < 20 && busy[1] < 20 ? surface6::Shared::pace(shared, 20, 100) : 8)", cpu)
        self.assertIn("IOLockSleepDeadline(bed, const_cast<uint32_t *>(&surface_clock_wanted)", cpu)
        self.assertIn("line.heed==turnip::Rely ? rest<quiet.quiet ? rest:io.darker(rest):waits ? 1:4", code("drivers/gpu/GpuTrial.h"))
        display = code("drivers/display/SurfaceDisplay.cpp")
        power = display[display.index("IOReturn SurfaceDisplay::do_power_state_change_gated()"):]
        power = power[:power.index("\n}\n")]
        self.assertLess(power.index("store(s->dark, !enabled)"), power.index("if (enabled && seldom && timer) { seldom = false; timer->setTimeoutUS(1); }"))
        self.assertIn("seldom = !self->displayOn && surface6::Shared::pace(", display)


if __name__ == "__main__":
    unittest.main()

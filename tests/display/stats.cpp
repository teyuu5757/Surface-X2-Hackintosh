// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// What the display's driver counts of itself.
#include "../../drivers/display/DisplayStats.h"
#include <cassert>
#include <cstdio>
using surface6::DisplayStats;
DisplayStats surface6::displayStats;

int main()
{
    auto &s = surface6::displayStats;
    assert(!s.mean() && !s.frames);
    s.swapped(1); s.swapped(3); s.swapped(17); s.swapped(15);
    assert(s.layers == ((1u << 1) | (1u << 3) | (1u << 15)));
    s.frame(16666, true); s.frame(16667, false); s.frame(100, true);
    assert(s.frames == 3 && s.slow == 1 && s.peak == 16667 && s.compressed == 2 && s.mean() == (16666 + 16667 + 100) / 3);
    // Weeks of frames: the sum has 64 bits.
    for (unsigned i = 0; i < 2000000; ++i) s.frame(9000, false);
    assert(s.frames == 2000003 && s.mean() == 9000 && s.peak == 16667);
    assert(!s.meanWait() && !s.late);
    s.wait(4000, true); s.wait(6000, true); s.wait(1000000, false);
    assert(s.waits == 3 && s.late == 1 && s.waitPeak == 1000000 && s.meanWait() == (4000 + 6000 + 1000000) / 3 && s.frames == 2000003);
    // 27.3-1.1.4: pictures of another size than the panel's.
    s.other(1, 2868, 1792, 0x42475241, 6, 128);
    assert(s.centred == 1 && !s.refused && s.size == (2868u << 16 | 1792) && s.format == 0x42475241 && s.told == (6u << 16 | 128));
    s.other(0, 1ull << 40, 70000, 7, -1, -2);
    assert(s.centred == 1 && !s.scaled && s.refused == 1 && s.size == 0xffffffff && s.format == 7 && s.told == 0xfffffffe);
    s.other(2, 3240, 2160, 0x42475241, 0, 0);
    assert(s.centred == 1 && s.scaled == 1 && s.refused == 1 && !s.told);
    puts("PASS the display's counts");
}

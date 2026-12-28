// SPDX-License-Identifier: MIT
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
    puts("PASS the display's counts");
}

// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// platform/QuietPace.h: a loop that finds something looks often, one that has been quiet for long seldom, also where the clock goes around.
#include "../../platform/QuietPace.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>
using namespace surface6;

int main()
{
    for (unsigned from : {1u, 5000u, 0xffffe000u}) {
        QuietPace p{1, 4, 10, 500, 3000};
        assert(p.rest(from, false) == 1);                               // the first look counts as something
        assert(p.rest(from + 499, false) == 1 && p.rest(from + 500, false) == 4 && p.rest(from + 2999, false) == 4 && p.rest(from + 3000, false) == 10);
        assert(p.rest(from + 4000, true) == 1 && p.rest(from + 4400, false) == 1 && p.rest(from + 7000, false) == 10);
        for (unsigned t = 0, now = from + 7000; t < 100; ++t, now += 60000000) assert(p.rest(now, false) == 10);   // for weeks
    }
    // The GPU's clock counts microseconds in 32 bits: in ms it falls back to 0 after 71 minutes.
    QuietPace g{4, 4, 20, 100, 250};
    assert(g.rest(4294960, true) == 4 && g.rest(3, false) == 20 && g.rest(50, true) == 4 && g.rest(149, false) == 4 && g.rest(300, false) == 20);
    // A minute at 120 pictures a second, each looked at as it is told: never slower than 4 ms.
    for (unsigned now = 1000, next = 1000; now < 61000;) { const bool job = now >= next; if (job) next += 8; const unsigned r = g.rest(now, job); assert(r == 4); now += r; }

    unsigned regs[0x500 / 4] = {0x01200030};
    unsigned *port = regs + (0x30 + 0x400) / 4;
    port[0] = port[4] = 0x2a0;                                          // powered, nothing there
    assert(usbRest(regs, 2, 29999) == 1 && usbRest(regs, 2, 30000) == 20 && usbRest(regs, 0, 90000) == 1);
    for (unsigned which : {0u, 4u}) for (unsigned bit : {1u, 1u << 17}) {
        port[which] |= bit;
        assert(usbRest(regs, 2, 90000) == 1);
        port[which] &= ~bit;
    }
    assert(usbRest(regs, 2, 90000) == 20);
    const struct Gone { unsigned operator[](unsigned) const { return ~0u; } } gone{};
    assert(usbRest(gone, 2, 90000) == 1);
    puts("PASS quiet loops: often while there is something, seldom after, a USB host with nothing in it 50 times a second");
}

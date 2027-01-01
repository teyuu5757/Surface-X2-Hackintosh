// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// platform/LineTrust.h: an interrupt that comes, one that never does, one that is lost now and then, and one that fails later.
#include "../../platform/LineTrust.h"
#include <cassert>
#include <cstdio>
using Line = surface6::LineTrust;

int main()
{
    {   // It comes: relied on after enough of them, not before, and everything is looked at four times a second.
        Line l; uint64_t now = 1000, n = 7; uint32_t f = 3;
        assert(!l.look(now, n, f) && !l.relies());          // not begun
        l.begin(now, n, f);
        n += Line::enough - 1; assert(!l.look(now += 1000, n, f += 40) && !l.relies());
        ++n; assert(l.look(now += 1000, n, f) && l.relies() && !l.look(now, n, f));
        unsigned sweeps = 0;
        for (unsigned ms = 0; ms < 10000; ++ms) sweeps += l.sweep(now + ms);
        assert(sweeps == 39 || sweeps == 40);
        // Lost now and then, over an hour: it stays.
        for (unsigned i = 1; i < 14400; ++i) { l.found(!(i % 400)); assert(!l.look(now, n, f)); }
        assert(l.relies());
        // It fails: looking is all there is again, for good.
        unsigned k = 0;
        while (!l.look(now, n, f)) { l.found(true); assert(++k < 20); }
        assert(!l.relies() && l.phase == Line::Over && !l.look(now += 100000, n += 1000, f));
    }
    {   // It never comes. A card that is silent as well proves nothing.
        Line l; l.begin(0, 0, 0);
        assert(!l.look(60000, 0, 10) && l.phase == Line::Listens);
        assert(!l.look(Line::deafMs - 1, 0, 1000));
        assert(l.look(60001, 0, Line::deafFrames) && l.phase == Line::Over && !l.relies());
    }
    puts("PASS the Wi-Fi card's interrupt: relied on when it comes, and never without a second look");
}

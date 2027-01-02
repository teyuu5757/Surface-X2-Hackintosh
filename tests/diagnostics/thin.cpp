// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The fixed lines once the journal's first file is full (diagnostics/Thin.h), on a clock of the test's own.
#include "../../diagnostics/Thin.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
using sam::Thin;
static unsigned t;

int main()
{
    auto fresh = [] { auto p = std::make_unique<Thin>(); memset(static_cast<void *>(p.get()), 0, sizeof(Thin)); p->now = [] { return t; }; t = 4000000000u; return p; };     // the clock goes over its end on the way
    auto pass = [](Thin &h, const std::string &s, unsigned turn = 1) { const std::string l = s + "\n"; return h.pass(l.data(), unsigned(l.size()), turn); };
    {   // The first file: every line, and nothing is remembered.
        auto h = fresh();
        for (unsigned i = 0; i < 1000; ++i) assert(pass(*h, "Surface M61 aer available=1", 0));
        assert(!h->left && !h->file);
    }
    {   // The same again and again: once, then after an hour. In the next file once more.
        auto h = fresh();
        unsigned went = 0;
        for (unsigned i = 0; i < 4 * 240; ++i, t += 15000) went += pass(*h, "Surface M61 timeline now=" + std::to_string(t) + " platform=55");
        assert(went == 4);
        assert(pass(*h, "Surface M61 timeline now=1 platform=55") && !pass(*h, "Surface M61 timeline now=2 platform=55"));         // four hours are over just now
        assert(pass(*h, "Surface M61 timeline now=3 platform=55", 2));
    }
    {   // Something that goes on counting: every five minutes.
        auto h = fresh();
        unsigned went = 0;
        for (unsigned i = 0; i < 240; ++i, t += 15000) went += pass(*h, "Surface M61 wifiair scans=" + std::to_string(i) + " channels=7");
        assert(went == 12);
    }
    {   // Trouble after hours of rest is there at the next look, and its last value too, a little later.
        auto h = fresh();
        assert(pass(*h, "Surface M61 aer rootunc=0 cardunc=0 roothead=1 errors=0"));
        t += 200 * 60000;
        assert(pass(*h, "Surface M61 aer rootunc=0 cardunc=0 roothead=1 errors=1"));
        t += 15000;
        assert(!pass(*h, "Surface M61 aer rootunc=0 cardunc=0 roothead=1 errors=2"));
        t += 15000;
        assert(pass(*h, "Surface M61 aer rootunc=0 cardunc=0 roothead=1 errors=2"));
        // If it never stops: seldom, and not silent. After a rest it is at once again.
        unsigned went = 0;
        for (unsigned i = 3; i < 243; ++i, t += 15000) went += pass(*h, "Surface M61 aer errors=" + std::to_string(i));
        if (went < 12 || went > 17) { printf("%u times\n", went); return 1; }
        t += 400000;
        assert(pass(*h, "Surface M61 aer x=1 errors=242"));
        t += 400000;
        assert(pass(*h, "Surface M61 aer x=2 errors=242"));
        t += 31000;
        assert(pass(*h, "Surface M61 aer x=2 errors=243"));
    }
    {   // The charger and the battery's state at once, its voltage not.
        auto h = fresh();
        assert(pass(*h, "Surface M61 power n=1 ac=1 state=0 pct=99 mv=8700"));
        t += 60000;
        assert(!pass(*h, "Surface M61 power n=20 ac=1 state=0 pct=99 mv=8690"));
        assert(pass(*h, "Surface M61 power n=21 ac=0 state=0 pct=99 mv=8690"));
        // Nine sensors under one name: each has its own turn.
        for (unsigned c = 1; c <= 9; ++c) assert(pass(*h, "Surface M61 temp scan=4 channel=" + std::to_string(c) + " decic=381"));
        t += 3000;
        for (unsigned c = 1; c <= 9; ++c) assert(!pass(*h, "Surface M61 temp scan=5 channel=" + std::to_string(c) + " decic=382"));
    }
    {   // What happens is always told, also a hundred times, and so is what is not ours or not whole.
        auto h = fresh();
        for (unsigned i = 0; i < 100; ++i) for (const char *l : {"Surface M61 cpumode at=5 now=1", "Surface M61 cputime n=4 cluster=0 mean=2", "Surface M64 usb4 plug port=1", "Surface M61 journal", "x", "", "Surface M61 ",
                                                                 "Surface M61 aerial a=1", "Surface M61 ae a=1"}) assert(pass(*h, l));
        assert(!h->left);
    }
    {   // More kinds than there is room for go in, and push nobody out.
        auto h = fresh();
        assert(pass(*h, "Surface M61 hci a=1"));
        for (unsigned c = 0; c < 400; ++c) assert(pass(*h, "Surface M61 temp channel=" + std::to_string(c)));
        assert(!pass(*h, "Surface M61 hci a=1") && pass(*h, "Surface M61 temp channel=399"));
    }
    puts("PASS the fixed lines are few, trouble is told at once, and what happens always");
}

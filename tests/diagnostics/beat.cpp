// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// When the journal goes to the disk (diagnostics/Beat.h).
#include "../../diagnostics/Beat.h"
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <cstring>
#include <random>
#include <string>
using sam::Beat;

static bool calm(const std::string &s) { return Beat::calm(s.data(), unsigned(s.size())); }

int main()
{
    assert(calm("") && calm("Surface M61 temp scan=6 mask=f1f\n") && calm("Surface M61 cpumoves t0=1\nSurface M61 temp scan=7\nSurface M61 clock a=1\n"));
    for (const char *s : {"Surface M61 poweroff why=0\n", "Surface M64 video ready=1\n", "Surface M61 \n", "Surface M61 temperature x=1\n", "Surface M61 tem\n", "something\n", "Surface M6", "\n",
                          "Surface M61 disklook why=3 answer=2\n", "Surface M61 loaded\n"}) assert(!calm(s) && !calm(std::string("Surface M61 temp scan=6\n") + s) && !calm(s + std::string("Surface M61 temp scan=6\n")));
    // All at once in the beginning; then figures together, ten seconds apart, and everything else at once with what waits.
    std::mt19937 dice(3);
    Beat b{};
    unsigned writes = 0, before = 0, waited = 0, longest = 0;
    for (unsigned now = 1000, next = 1000, since = 0; now < 1380000; now += 250) {
        const bool line = now >= next;
        if (line) next = now + 250 + dice() % 2800;
        if (line && !since) since = now;
        if (!since) continue;
        const bool event = dice() % 2000 == 0;
        if (!b.due(now, !event)) { assert(now >= Beat::start && !event); continue; }
        if (now < Beat::start) ++before; else ++writes;
        waited = now - since; if (waited > longest) longest = waited;
        since = 0;
    }
    printf("PASS the journal: %u writes in the first three minutes, %u in the twenty after them; a line waits %u ms at most\n", before, writes, longest);
    assert(before > 80 && writes >= 120 && writes < 135 && longest <= Beat::every);
    for (unsigned t = 0; t < 60000; t += 100) assert(Beat::together(t) == (t % 10000 < 500));
}

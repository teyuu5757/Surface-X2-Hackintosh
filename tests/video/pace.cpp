// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// When to look for a picture (drivers/video/DecodePace.h), with a unit that takes one picture after another: how often a processor is woken, and how late a
// picture is noticed, beside a look every 50 microseconds as it was.
#include "../../drivers/video/DecodePace.h"
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <functional>
#include <random>
#include <vector>
using surface9::DecodePace;

struct Seen { unsigned looks = 0, pictures = 0; double late = 0, most = 0, us = 0; };
// PICTURES of a film: how long each takes. EVERY: microseconds between two that are handed in, 0: as fast as it goes, with AHEAD of them in the unit.
// TIMER: how late a sleep ends at most.
static Seen run(const std::function<unsigned(unsigned)> &takes, unsigned pictures, unsigned every, unsigned ahead, unsigned timer, bool old, unsigned films = 1)
{
    std::mt19937 dice(5);
    DecodePace p{};
    p.begin();
    Seen s;
    uint64_t now = 1000, free = 0;
    std::vector<uint64_t> ready;        // when each that is in the unit will be done
    unsigned handed = 0;
    while (s.pictures < pictures) {
        // The service hands in what it has, as long as the unit has room.
        while (handed < pictures && ready.size() < ahead && now >= uint64_t(handed) * every + 1000) {
            const uint64_t from = now > free ? now : free;
            free = from + takes(handed++) * films;
            ready.push_back(free);
            p.handed(now);
        }
        if (ready.empty()) { now = uint64_t(handed) * every + 1000; continue; }
        bool waited = false;
        for (const uint64_t until = now + 20000;; waited = true) {
            ++s.looks;
            now += 8;                   // a look takes that long
            if (ready.front() <= now) {
                const double late = double(now - ready.front());
                s.late += late; if (late > s.most && waited) s.most = late;
                ready.erase(ready.begin());
                ++s.pictures;
                p.came(now, !ready.empty(), waited);
                break;
            }
            if (now >= until) break;
            uint64_t rest = old ? 50 * films : p.rest(now, films);
            if (now + rest > until) rest = until - now;
            now += rest + (timer ? dice() % timer : 0);
        }
    }
    s.late /= s.pictures; s.us = double(now - 1000);
    return s;
}

int main()
{
    std::mt19937 dice(9);
    struct Case { const char *name; std::function<unsigned(unsigned)> takes; unsigned every, ahead, films; double share, most; };
    const Case cases[] = {
        {"the moving wallpaper, 4480 x 3088", [&](unsigned i) { return i % 30 ? 7000 + dice() % 1400 : 9500u; }, 33333, 4, 1, .09, 600},
        {"a film in 1080p", [&](unsigned i) { return i % 48 ? 1400 + dice() % 500 : 2300u; }, 41667, 4, 1, .35, 250},
        {"8K at 60, two films", [&](unsigned) { return 14000 + dice() % 2000; }, 33333, 2, 2, .15, 1200},
        {"as fast as it goes, 4K", [&](unsigned) { return 4300 + dice() % 700; }, 0, 2, 1, .14, 400},
        {"one at a time, 4K", [&](unsigned) { return 4300 + dice() % 700; }, 0, 1, 1, .14, 400},
        {"every picture another", [&](unsigned) { return 500 + dice() % 9000; }, 33333, 4, 1, .6, 6100},
        {"cuts to black", [&](unsigned i) { return i / 50 % 2 ? 300 + dice() % 50 : 7000 + dice() % 1000; }, 33333, 4, 1, .3, 6100},
    };
    for (const auto &c : cases) {
        dice.seed(9); const Seen was = run(c.takes, 1500, c.every, c.ahead, 60, true, c.films);
        dice.seed(9); const Seen is = run(c.takes, 1500, c.every, c.ahead, 60, false, c.films);
        printf("%-36s %6.0f looks a second instead of %6.0f; late %4.0f us (half-way %3.0f before), at most %5.0f; %.1f s instead of %.1f\n",
               c.name, is.looks / is.us * 1e6, was.looks / was.us * 1e6, is.late, was.late, is.most, is.us / 1e6, was.us / 1e6);
        assert(is.pictures == 1500 && is.looks < c.share * was.looks && is.most <= c.most && is.us < was.us * 1.04);
    }
    // Nothing is known yet: soon. Something that was lying there already says nothing about its time. A picture that never comes does not keep it busy.
    DecodePace p{};
    p.begin();
    assert(p.rest(5, 1) == DecodePace::least && p.rest(5, 3) == 3 * DecodePace::least);
    for (unsigned i = 0; i < 40; ++i) { p.handed(i * 10000 + 1); p.came(i * 10000 + 8001, false, true); }
    assert(p.shortest() == 8000 && !p.since);
    p.handed(1000000); p.came(1000010, false, false);
    assert(p.shortest() == 8000);
    p.handed(2000000);
    assert(p.rest(2000000, 1) == DecodePace::most && p.rest(2005950, 1) == 500 && p.rest(2007000, 1) == 500 && p.rest(2100000, 1) == DecodePace::seldom);
    // The clock stands or goes back: no long sleep comes of it.
    assert(p.rest(1999999, 1) <= DecodePace::most);
    puts("PASS looks for a picture when it is due");
}

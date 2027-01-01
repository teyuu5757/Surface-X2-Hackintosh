// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
#include "../../drivers/touch/TouchPace.h"
#include "../../drivers/touch/Touch.h"
#include <cassert>
#include <cstdio>
#include <vector>
using namespace surface6;

// A panel with a report every PERIOD us while touched. The driver sleeps as told, and 1.5 ms go into a report. Returns reports in a second.
static unsigned rate(unsigned period, bool old, uint64_t &latest)
{
    TouchPace p;
    uint64_t t = 1000000, due = t;
    unsigned seen = 0;
    latest = 0;
    for (const uint64_t end = t + 3000000; t < end;) {
        if (t >= due) {
            if (seen > 5 && t - due > latest) latest = t - due;
            t += 1500; ++seen; due = t - (t - due) + period; if (due < t) due = t;
        }
        const unsigned pause = p.next(t, seen);
        t += old ? 8000 : pause;
    }
    return p.most;
}
int main()
{
    TouchPace p;
    uint64_t t = 5000000;
    unsigned reports = 0;
    for (unsigned i = 0; i < 1000; ++i, t += 16000) assert(p.next(t, 0) == p.resting);    // nobody is there
    assert(p.slow == 1000 && !p.quick && !p.most);
    assert(p.next(t, ++reports) == p.active);
    assert(p.next(t + 499999, reports) == p.active && p.next(t + 500000, reports) == p.idle);
    assert(p.next(t + 9999999, reports) == p.idle && p.next(t + 10000000, reports) == p.resting && p.next(t + 10016000, ++reports) == p.active);
    uint64_t late, before;
    const unsigned now = rate(8333, false, late), old = rate(8333, true, before);
    printf("a panel of 120 Hz: %u reports a second, at most %u us late; before %u and %u us\n", now, unsigned(late), old, unsigned(before));
    assert(now >= 118 && now <= 121 && late <= 2000 && old < 110 && before > 6000);

    // Errors count for a minute.
    TouchPace h;
    assert(!h.healed(1000, 0) && !h.healed(100000000, 0));
    assert(!h.healed(200000000, 8) && !h.healed(259999999, 8) && h.healed(260000000, 8) && !h.healed(400000000, 8));
    assert(!h.healed(500000000, 9) && !h.healed(550000000, 10) && !h.healed(600000000, 10) && h.healed(610000000, 10));

    // A panel that marks palms: the mark is found and counted, and changes nothing yet.
    const std::vector<uint8_t> d = {5,13,9,4,0xa1,1,0x85,1, 9,0x22,0xa1,2, 9,0x42,9,0x47,0x15,0,0x25,1,0x75,1,0x95,2,0x81,2,0x75,6,0x95,1,0x81,3,
        9,0x51,0x75,8,0x25,10,0x81,2, 5,1,9,0x30,0x26,0xff,15,0x75,16,0x81,2,9,0x31,0x81,2,0xc0, 5,13,9,0x54,0x25,10,0x75,8,0x81,2,0xc0};
    Finger f;
    assert(f.parse(d.data(), unsigned(d.size()), 67) && f.fingers == 1 && f.every[0].sure.width == 1 && f.every[0].sure.offset == 1);
    Touches c;
    uint8_t r[] = {1, 3, 4, 100, 0, 200, 0, 1};
    assert(c.feed(f, r, sizeof(r)) == Touches::Whole && c.count == 1 && !c.unsure);
    r[1] = 1;
    assert(c.feed(f, r, sizeof(r)) == Touches::Whole && c.count == 1 && c.unsure == 1);
    r[1] = 0; r[7] = 0;
    assert(c.feed(f, r, sizeof(r)) == Touches::Whole && !c.count && c.unsure == 1);
    printf("PASS\n");
}

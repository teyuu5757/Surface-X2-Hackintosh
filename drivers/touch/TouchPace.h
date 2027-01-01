// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// How often the panel is looked at, and how often it may be started anew.
//
// Its line tells whether a report waits, so a look costs one register. While fingers are on it that happens every 2 ms, and for half a
// second after the last report (upstream's SnapI2CHID: 4 ms, not below 2, the same half second); otherwise every 8 ms, as before. Until
// 27.3-0.3 it was 8 ms always, and with the 1.5 ms for a report never more than about 100 in a second, for a picture that has 120.
#pragma once
#include <stdint.h>

namespace surface6 {
struct TouchPace {
    static constexpr unsigned idle = 8000, active = 2000, resting = 16000, hold = 500000, untouched = 10000000, second = 1000000, calm = 60000000;     // us
    uint64_t last = 0, window = 0, wrongAt = 0;
    unsigned reports = 0, inWindow = 0, wrong = 0;
    // For the journal: the most reports in one second, and the looks of both kinds.
    unsigned most = 0, quick = 0, slow = 0;

    // After a look. SEEN: the reports since the start. Returns the pause before the next one.
    unsigned next(uint64_t now, unsigned seen)
    {
        const unsigned came = seen - reports;
        reports = seen;
        if (now - window >= second) { window = now; inWindow = 0; }
        inWindow += came;
        if (inWindow > most) most = inWindow;
        if (came) last = now ? now : 1;
        const bool busy = last && now - last < hold;
        ++(busy ? quick : slow);
        // 27.3-0.9.18: untouched for ten seconds, half as often. The first touch is then heard of up to 8 ms later, and with its real time.
        return busy ? active : !last || now - last >= untouched ? resting : idle;
    }
    // ERRORS: transfers that failed since the start. True, once, after a minute without one: what was repaired before does not count any more.
    // Until now the panel had one repair for as long as the system runs, and with the second one touch was gone.
    bool healed(uint64_t now, unsigned errors)
    {
        if (errors != wrong) { wrong = errors; wrongAt = now ? now : 1; return false; }
        if (!wrongAt || now - wrongAt < calm) return false;
        wrongAt = 0;
        return true;
    }
};
} // namespace surface6

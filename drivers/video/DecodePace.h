// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-1.1.8. When to look whether the unit has a picture ready. Nobody tells us (upstream looks all the time, too), and a look every 50 microseconds woke a
// processor 2030 times a second for a film of 30 pictures (27.3-1.1.6, measured on the lit lock screen: 7.1 % of a processor, nearly all of it for that).
//
// A film's pictures take about as long as those before them. So whoever waits sleeps for three quarters of the shortest time that one of the last sixteen
// took, and looks often only from then on.
//
// At worst a picture is noticed late by those three quarters, never more than MOST, if it took next to no time: the first one behind a cut to black, say.
// That is a shortest time then, and the next ones are waited for accordingly. Else it is the time between two looks, a sixteenth, at most 0.5 ms.
#pragma once
#include <stdint.h>

namespace surface9 {
struct DecodePace {
    static constexpr uint32_t kept = 16, known = 4, least = 100, often = 500, most = 6000, seldom = 1000;     // microseconds, but for the first two
    uint32_t took[kept];
    uint32_t count;             // so many have been noted
    uint64_t since;             // the unit has been at the picture that is waited for since then, 0: it has none

    void begin() { count = 0; since = 0; }
    // One more is handed in. The unit takes them one after another: this one's time begins when it is alone, or when the one before is ready.
    void handed(uint64_t now) { if (!since) since = now ? now : 1; }
    // One is ready. MORE: others are in work. WAITED: somebody was there when it came; else nobody knows since when it has been lying there.
    void came(uint64_t now, bool more, bool waited)
    {
        if (waited && since && now > since) {
            const uint64_t us = now - since;
            took[count++ % kept] = us > 1000000 ? 1000000 : uint32_t(us);
            if (count >= 2 * kept) count -= kept;
        }
        since = more ? now : 0;
    }
    uint32_t shortest() const
    {
        uint32_t us = ~0u;
        for (uint32_t i = 0; i < count && i < kept; ++i) if (took[i] < us) us = took[i];
        return us;
    }
    // Microseconds until the next look. FILMS: so many are in work, and share the unit.
    uint32_t rest(uint64_t now, uint32_t films) const
    {
        const uint32_t others = films > 1 ? films : 1;
        if (count < known || !since) return least * others;
        const uint32_t usual = shortest(), first = usual / 4 * 3 < most ? usual / 4 * 3 : most;
        const uint64_t gone = now > since ? now - since : 0;
        if (gone + least < first) return uint32_t(first - gone);
        if (gone > 4ull * usual + 20000) return seldom;                 // something else is the matter
        const uint32_t step = usual / 16;
        return (step < least ? least : step > often ? often : step) * (others < 4 ? others : 4);
    }
};
} // namespace surface9

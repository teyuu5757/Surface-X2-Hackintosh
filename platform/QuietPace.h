// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.9.18. How long a loop may rest that looks for something which cannot announce itself.
//
// [measured, 27.3-0.9.17, powermetrics] With nobody at the machine our drivers woke a processor about 1750 times a second, all programs of macOS
// together about 50 times. Each time a core has to come back from its rest, and it never rested for long: the machine stayed warm, and the fan turned.
// So a loop looks as often as before while there is something to do and for a while after, and seldom when it has been quiet for long.
#pragma once
#include <stdint.h>

namespace surface6 {
struct QuietPace {
    // In ms: how long it rests with something to do, and once it has been quiet for SOON and for LONG.
    unsigned busy, calm, quiet, soon, longer;
    unsigned last = 0;
    // NOW: ms since the start, may go around. MOVED: there was something this time.
    unsigned rest(unsigned now, bool moved)
    {
        if (moved || !last) last = now ? now : 1;
        const unsigned since = now - last;
        if (since >= 0x40000000u) last = now - longer ? now - longer : 1;       // before it goes around: it stays quiet
        return since < soon ? busy : since < longer ? calm : quiet;
    }
};

// A USB host without anything in its ports. Its driver has no interrupt: macOS's part puts the transfers on the second interrupter, and only the first has
// a line to the processor. Plugged in, even if only just or no longer, it is looked at each millisecond as before; empty, 50 times a second.
// EARLY: the start is still going on, whose steps are counted in looks.
template<class Regs> unsigned usbRest(const Regs &regs, unsigned ports, unsigned now)
{
    constexpr unsigned early = 30000, connected = 1, changed = 1u << 17;
    if (now < early || !ports) return 1;
    const unsigned at = ((regs[0] & 255) + 0x400) / 4;
    for (unsigned i = 0; i < ports && i < 4; ++i) if (regs[at + 4 * i] & (connected | changed)) return 1;     // also a host that reads as ones
    return 20;
}
} // namespace surface6

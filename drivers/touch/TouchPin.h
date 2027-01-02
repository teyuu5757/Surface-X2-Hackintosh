// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.9.24. The pin by which the panel says that a report waits (GPIO 43, low as long as one does), as an interrupt.
//
// Register places and bits: Linux's table for this chip (pinctrl-glymur.c, PINGROUP) and pinctrl-msm.c; upstream's X1ETlmmHidIrq.h has the same for its
// panel. Of the pin's word for interrupts only the low byte is written, and only of this pin; its other registers stay as they are.
#pragma once
#include <stdint.h>

namespace surface6 {
struct TouchPin {
    static constexpr unsigned at = 11 * 4096;                           // GPIO 43, in a window that begins with GPIO 32
    static constexpr unsigned level = at + 4, config = at + 8, status = at + 12;
    // Enabled; low, by level; the raw state is shown; for the processors that run the system.
    static constexpr unsigned enable = 1, wanted = 1u << 4 | 3u << 5;
    unsigned saved = 0, barren = 0;
    bool on = false;

    template<class Pads> bool begin(Pads &p)
    {
        if (on || (saved = p.get(config)) == UINT32_MAX) return false;
        p.set(config, (saved & ~0xffu) | wanted);
        p.set(status, 0);
        p.set(config, (saved & ~0xffu) | wanted | enable);
        on = (p.get(config) & 0xff) == (wanted | enable);
        if (!on) p.set(config, saved);
        return on;
    }
    template<class Pads> void end(Pads &p)
    {
        if (!on) return;
        p.set(config, saved);
        p.set(status, 0);
        on = false;
    }
    // After each look at the panel: GOT, whether it brought a report. True: the pin says that one waits, and three times none was there. Then the panel is
    // looked at from time to time as before, for with the pin alone it would be all the time.
    template<class Pads> bool stuck(Pads &p, bool got)
    {
        barren = got || p.get(level) & 1 ? 0 : barren + 1;
        return barren >= 3;
    }
    // Whether the line has been low since this was asked last, be it for a moment only: the pin notes that by itself.
    template<class Pads> bool rang(Pads &p) const
    {
        const bool noted = on && p.get(status) & 1;
        if (on) p.set(status, 0);
        return noted || !(p.get(level) & 1);
    }
    // Whether a report waits. What the pin has noted of the ones before goes first: with a report still there it is noted again at once.
    template<class Pads> bool waits(Pads &p) const
    {
        if (on) p.set(status, 0);
        return !(p.get(level) & 1);
    }
};
} // namespace surface6

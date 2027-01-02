// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// X2 Surface touch D0. Relative to GPIO32. The interrupt stays input-only.
// Set each output latch high before enabling output. The reset line is pulsed only by pulse(), the last step of a repair (TouchRest.h).
#pragma once
namespace surface6 {
struct TouchPower {
    struct Pin { unsigned ctrl, data; };
    Pin was[2]{};
    unsigned known = 0, before = 0, raised = 0;
    static unsigned off(unsigned i) { return (i == 0 ? 6 : 16) * 4096; }
    template<class GPIO> bool inspect(GPIO &g)
    {
        for (unsigned i = 0; i < 2; ++i) {
            auto &p = was[i];
            p = {g.get(off(i)), g.get(off(i) + 4)};
            if (p.ctrl == ~0u || p.data == ~0u || (p.ctrl & 0x103c)) return false;
            known |= 1u << i;
            if (p.data & (p.ctrl & 0x200 ? 2u : 1u)) before |= 1u << i;
        }
        unsigned irq = g.get(11 * 4096);
        return !(irq & 0x123c);
    }
    template<class GPIO, class Delay> bool wake(GPIO &g, bool authorized, Delay wait)
    {
        if (known != 3) return false;
        if (before == 3) return true;
        if (!authorized) return false;
        for (unsigned i = 0; i < 2; ++i) {
            if (!(before & (1u << i))) {
                auto p = was[i];
                if (p.ctrl != g.get(off(i))) return false;
                raised |= 1u << i;
                g.set(off(i) + 4, p.data | 2u);
                g.set(off(i), p.ctrl | 0x200);
                if (!(g.get(off(i)) & 0x200) || !(g.get(off(i) + 4) & 2)) return false;
            }
            wait(i ? 150 : 5);
        }
        return true;
    }
    // The controller's own reset line, low for 10 ms; then the time that the start gives it as well. Its supply stays on. False: the line is not ours, or does not follow.
    template<class GPIO, class Delay> bool pulse(GPIO &g, Delay wait)
    {
        if (known != 3) return false;
        const Pin p{g.get(off(1)), g.get(off(1) + 4)};
        if (p.ctrl == ~0u || p.data == ~0u || (p.ctrl & 0x103c)) return false;
        g.set(off(1) + 4, p.data & ~2u);
        g.set(off(1), p.ctrl | 0x200);
        wait(10);
        g.set(off(1) + 4, p.data | 2u);
        wait(150);
        const bool up = g.get(off(1) + 4) & 2;
        if (!(p.ctrl & 0x200)) g.set(off(1), p.ctrl);           // it was held high by somebody else, and is again
        return up;
    }
    template<class GPIO, class Delay> void undo(GPIO &g, Delay wait)
    {
        for (unsigned i = 2; i-- > 0;) {
            if (!(raised & (1u << i))) continue;
            g.set(off(i), was[i].ctrl);
            g.set(off(i) + 4, was[i].data);
            if (!i) wait(50);
        }
    }
};
} // namespace surface6

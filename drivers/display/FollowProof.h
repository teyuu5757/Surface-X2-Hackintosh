// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// What PanelFollow.h takes for granted of the display engine and the panel, looked at once by each version (FollowNote.h). PanelStill.h has proven
// before that a refresh of four steps is possible and ends when it is told to. Here: that the counter of lines goes on in a long refresh, that the longest
// refresh can be changed while the display is on, that refreshes of 1, 2, 2 1/2 and 3 steps are as long as they should be, and that one that is told not to
// wait within its first step ends with it. Only registers that PanelStill.h uses as well. About 0.7 seconds, in which no picture changes.
#pragma once
#include "PanelFollow.h"
#include "PanelStill.h"
namespace m7 {
struct FollowWhy {
    // LINE: the lines do not go on. LATCH, KEPT: the new length was not taken. LENGTH: a refresh was not as long as it should be; PLAIN: one of the first step.
    // CUT: one was not ended when its step came. LOST, DRY, BACK: as in PanelStill.h. ODD: too many were of another length than planned, while it was in use.
    // NOTED: a start with this version ended while it was proven, or the last two in the first minute of its use (FollowNote.h). NODISK: that could not be written down.
    enum : unsigned { Fine, Off, Still, Busy, Line, Latch, Kept, Length, Plain, Cut, Lost, Dry, Back, Odd, Noted, NoDisk };
};
template<class IO> struct FollowProof {
    using Rate = PanelRate<IO>;
    using Still = PanelStill<IO>;
    static constexpr unsigned longer = Still::longer, longest = Still::longest, step = Rate::fastLines, steps = 4;       // at 120 Hz; at 90 the same words have other numbers
    unsigned line = 0, milli[3]{}, plainUs = 0, cutUs = 0, back = 0, before = 0, during = 0;
    unsigned atOnce = 0;        // how long a refresh was whose longest length was changed within it, without the word for it: 2 steps are 16704 us, 4 are 33409

    // On the thread that owns the display engine, with no flip under way, at 120 Hz.
    unsigned prove(IO &io, Rate &rate)
    {
        if (io.get(Rate::flush)) return FollowWhy::Busy;
        before = io.sink();
        io.set(Rate::clear, Rate::underrun);
        // The lines of a long refresh, a good step after its beginning.
        io.set(longer, 1);
        if (!rate.edge()) return end(io, FollowWhy::Line);
        io.sleep(12);
        const unsigned frame = io.get(Rate::frame);
        line = io.get(Rate::line);
        if (io.get(Rate::frame) != frame || line < step * 5 / 4 || line > 3 * step) return end(io, FollowWhy::Line);
        constexpr unsigned lengths[] = {2 * step, PanelFollow::length(5, step, steps), 3 * step};
        for (unsigned i = 0; i < 3; ++i) {
            if (const unsigned why = length(io, lengths[i])) return end(io, why);
            milli[i] = rate.measure(120);
            if (!Still::within(milli[i], unsigned(uint64_t(119730) * step / lengths[i]))) return end(io, FollowWhy::Length);
        }
        during = io.sink();
        // For the record: whether a new length counts at once. It is made shorter in the first step, where either is harmless.
        if (const unsigned why = length(io, PanelFollow::longest)) return end(io, why);
        unsigned from = rate.edge();
        io.set(longest, Rate::clocks * 2 * step);
        unsigned to = rate.edge();
        atOnce = from && to ? to - from : 0;
        if (const unsigned why = length(io, PanelFollow::longest)) return end(io, why);
        // One that is told in its first step not to wait, and one that is ended at its second step by the clock.
        from = rate.edge();
        io.sleep(3);
        if (io.get(Rate::line) + 200 > step) return end(io, FollowWhy::Plain);
        io.set(longer, 0);
        to = rate.edge();
        plainUs = to - from;
        if (!from || !to || !near(plainUs, 1)) return end(io, FollowWhy::Plain);
        io.set(longer, 1);
        from = rate.edge();
        io.sleep(12);
        const unsigned at = from + us(2) - 30;
        while (int(at - io.now()) > 0) (void)io.get(Rate::line);
        const unsigned last = io.get(Rate::frame);      // before the word: the next one may begin within a few microseconds
        io.set(longer, 0);
        while (io.get(Rate::frame) == last && io.now() - at < 50000) io.spin();
        cutUs = io.now() - from;
        if (!from || !near(cutUs, 2)) return end(io, FollowWhy::Cut);
        back = rate.measure(100);
        const unsigned after = io.sink();
        if (((during ^ before) | (after ^ before)) & Still::held) return end(io, FollowWhy::Lost);
        if (rate.dry()) return end(io, FollowWhy::Dry);
        return Rate::right(back, 120) ? unsigned(FollowWhy::Fine) : end(io, FollowWhy::Back);
    }

private:
    static constexpr unsigned us(unsigned steps) { return steps * 8352; }
    static bool near(unsigned got, unsigned steps) { return got + 150 > us(steps) && got < us(steps) + 150; }
    // The longest refresh from now on. The one under way is ended first: what the engine does in one that is longer already than the new length is not known.
    unsigned length(IO &io, unsigned lines)
    {
        io.set(longer, 0);
        io.set(longest, Rate::clocks * lines);
        io.set(Rate::intfFlush, Rate::mine);
        io.set(Rate::flush, Rate::flushIntf);
        const unsigned sent = io.now();
        while (io.get(Rate::flush) & Rate::flushIntf) {
            if (io.now() - sent > 60000) return FollowWhy::Latch;
            io.pause();
        }
        if (io.get(longest) != Rate::clocks * lines) return FollowWhy::Kept;
        io.set(longer, 1);
        return FollowWhy::Fine;
    }
    // As PanelStill.h has left it.
    unsigned end(IO &io, unsigned why)
    {
        if (why != FollowWhy::Latch) (void)length(io, PanelFollow::longest);
        io.set(longer, 0);
        return why;
    }
};
} // namespace m7

// SPDX-License-Identifier: BSD-2-Clause-Patent
// 27.3-0.2.1. A picture that does not change is shown 30 times in a second instead of 120. The display engine can wait with the next refresh
// (Qualcomm's name: adaptive variable refresh, continuous): a 1 in one register makes each refresh longer, up to a number of lines, and a 0
// has the next one begin at once. After timing::prepareStill() and Flipper::stretch() of yzddmr6/onepluspad-2pro-macos c19de4b5
// (drivers/soc/display/Sm8750Dpu/DpuTiming.h, DpuFlip.h), which does it on the SM8750. What is different here:
//   - The panel is on DisplayPort, not DSI. It has to be told to follow a refresh that comes later than its timing says (DPCD 0x107, bit 7),
//     and says itself whether it can (0x007, bit 6). [measured, 27.3-0.2.0: it can.] The bits of the DSI host have no counterpart.
//   - A long refresh is cut short when something new comes. There the touch controller forbids it.
//   - 30 Hz is the lowest that the panel's own table (EDID) allows; its line and its clock stay as they are.
//
// Nobody has done this on this chip, so every start proves it first: that refreshes really get longer, that a long one ends at once, that the
// panel keeps its hold on the signal, and that everything is as before afterwards. If not, the panel stays at its rate.
#pragma once
#include "PanelRate.h"
namespace m7 {
struct StillWhy {
    // ASKED: switched off by the boot argument. FIXED: the panel does not follow. TOLD: it did not take the word. KEPT: the registers did not.
    // LONG: refreshes did not get as long as they should. CUT: a long one did not end when it was told to. LOST: the panel lost the signal.
    // DRY: the engine ran out of pixels. BACK: not the old rate afterwards.
    enum : unsigned { Fine, Asked, Fixed, Busy, Told, Latch, Kept, Long, Cut, Lost, Dry, Back };
};

// IO: that of PanelRate, and follow(bool): the panel is told, true if it took it; sink(): DPCD 0x202 to 0x205, the lowest first, 0 if unread.
template<class IO> struct PanelStill {
    using Rate = PanelRate<IO>;
    static constexpr unsigned longer = Rate::vary[0], mode = Rate::vary[1], longest = Rate::vary[3];
    static constexpr unsigned lines = 2 * Rate::slowLines;      // 30 Hz
    static constexpr unsigned held = 0x01017777;                // four lanes with clock and symbols, aligned; the picture in step
    unsigned milli = 0, cutUs = 0, back = 0, before = 0, during = 0, after = 0;

    // On the thread that owns the display engine, with no flip under way; takes about half a second.
    unsigned prove(IO &io, Rate &rate)
    {
        if (io.get(Rate::flush)) return StillWhy::Busy;
        before = io.sink();
        if (!io.follow(true)) return end(io, StillWhy::Told);
        io.set(longer, 0);
        io.set(mode, 0);
        io.set(longest, Rate::clocks * lines);
        io.set(Rate::clear, Rate::underrun);
        io.set(Rate::intfFlush, Rate::mine);
        io.set(Rate::flush, Rate::flushIntf);
        const unsigned sent = io.now();
        while (io.get(Rate::flush) & Rate::flushIntf) {
            if (io.now() - sent > 60000) return end(io, StillWhy::Latch);
            io.pause();
        }
        io.set(longer, 1);
        if (io.get(longest) != Rate::clocks * lines || !(io.get(longer) & 1)) return end(io, StillWhy::Kept);
        milli = rate.measure(160);
        during = io.sink();
        if (!within(milli, 119730 / 4)) return end(io, StillWhy::Long);
        // Behind the usual length, 8.4 ms or 16.7, and well before the end, 33.4 ms.
        const unsigned hz = rate.read() == rate.fast ? 120 : 60;
        cutUs = ~0u;
        for (unsigned i = 0; i < 5 && cutUs == ~0u; ++i) {
            const unsigned began = rate.edge();
            if (!began) return end(io, StillWhy::Cut);
            io.sleep(hz == 120 ? 12 : 20);
            const unsigned at = io.now();
            if (at - began < 1200000 / hz || at - began > 30000) continue;
            // The frame is read before the word: the next one may begin within a few microseconds.
            const unsigned frame = io.get(Rate::frame);
            io.set(longer, 0);
            while (io.get(Rate::frame) == frame && io.now() - at < 50000) io.spin();
            cutUs = io.now() - at;
        }
        if (cutUs > 2000) return end(io, StillWhy::Cut);
        back = rate.measure(100);
        after = io.sink();
        if (((during ^ before) | (after ^ before)) & held) return end(io, StillWhy::Lost);
        if (rate.dry()) return end(io, StillWhy::Dry);
        return Rate::right(back, hz) ? unsigned(StillWhy::Fine) : end(io, StillWhy::Back);
    }
    static bool within(unsigned got, unsigned want) { return got > want - want / 50 && got < want + want / 50; }

private:
    unsigned end(IO &io, unsigned why)
    {
        io.set(longer, 0);
        io.follow(false);
        return why;
    }
};

// When the refreshes get longer: nothing new for a second. STRETCH of the engine does it, and every flush ends it (DisplayEngine.h).
struct StillClock {
    bool ready, counting;           // READY: proven in this start
    unsigned off;                   // debug.surface_still=0
    unsigned quiet, seen, times, ms, since;
    // Once in a refresh, on the display's thread. SENT: the engine's flushes. MAY: the display is on and nothing is under way. LONG: they are
    // long now. True: make them long.
    bool tick(unsigned sent, bool may, bool isLong, unsigned hz, unsigned nowMs)
    {
        if (counting && !isLong) { counting = false; ms += nowMs - since; }
        if (sent != seen || !may || !ready || off) { seen = sent; quiet = 0; return false; }
        if (quiet < hz) { ++quiet; return false; }
        return !isLong;
    }
    void began(unsigned nowMs) { ++times; since = nowMs; counting = true; }
};
} // namespace m7

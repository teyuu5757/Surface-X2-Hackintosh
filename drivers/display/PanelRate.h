// SPDX-License-Identifier: BSD-2-Clause-Patent
// 27.3-0.0.2. The panel between 60 and 120 Hz, by the length of its vertical
// blank alone: no clock, no link training and no picture size changes. After
// X1EDpuTiming.h (sqlsec eaa3489), which does it between 60 and 90 Hz on another
// panel; its order of steps, its checks and its way back are kept, its values
// are not. Here all of them are derived from what the firmware left:
//
//   [measured, Surface] a line has 1520 clocks (two pixels each), a refresh 3904
//   lines, 1920 of them visible at the end, 59.865 Hz.
//   [inferred] half the lines, 1952, are the panel's own 120 Hz: the firmware
//   runs it at 60 by a longer blank, as upstream's panel is run (2880 lines, and
//   1920 for 90 Hz).
//
// 27.3-1.1.8: 90 Hz in the same way, for the saver mode. The panel's own table (EDID) allows 30 to 120. 2602 lines are 89.82 Hz [inferred from the time of a
// line, measured when it is used]; three of them are a refresh of 30 Hz and still within what the panel allows, which 2603 would not be.
//
// Anything that is not as measured is refused before the first write.
#pragma once
#include <stdint.h>
namespace m7 {
struct PanelTiming {
    unsigned period, start, end;    // INTF: clocks of a refresh, the first and the last visible one
    unsigned total, begin;          // the link: lines and pixels of a refresh, and up to the first visible ones
    bool operator==(const PanelTiming &o) const
    { return period == o.period && start == o.start && end == o.end && total == o.total && begin == o.begin; }
};

struct RateWhy {
    enum : unsigned { Fine, Asked, Unconfirmed, NoNote, NoMap, Off, Timing, Fetch, Route, Link, Blank,
                      Busy, Edge, Latch, Readback, Underrun, Pace, Late, Publish };
};

template<class IO> struct PanelRate {
    IO &io;
    static constexpr unsigned intf = 0x39000, ctl = 0x15000;                        // from 0xae01000
    static constexpr unsigned config = intf + 4, hsync = intf + 8, period = intf + 0xc, pulse = intf + 0x14;
    static constexpr unsigned start = intf + 0x1c, end = intf + 0x24, fetch = intf + 0x170;
    static constexpr unsigned countEnable = intf + 0xa8, frame = intf + 0xac, line = intf + 0xb0;
    static constexpr unsigned flush = ctl + 0x18, active = ctl + 0xf4, intfFlush = ctl + 0x110;
    static constexpr unsigned status = 0x14, clear = 0x18, underrun = 1u << 22;     // INTF 5
    static constexpr unsigned linkTotal = 0x1c, linkStart = 0x20, linkActive = 0x28;    // from 0xaf6d000
    static constexpr unsigned clocks = 1520, before = 80, height = 1920, width = 2880, sync = 8;
    static constexpr unsigned slowLines = 3904, midLines = 2602, fastLines = 1952, flushIntf = 1u << 31, mine = 1u << 5;
    PanelTiming slow{}, mid{}, fast{};
    const PanelTiming &timing(unsigned hz) const { return hz == 120 ? fast : hz == 90 ? mid : slow; }
    static constexpr unsigned linesOf(unsigned hz) { return hz == 120 ? fastLines : hz == 90 ? midLines : slowLines; }
    unsigned seenTotal = 0, seenStart = 0, seenActive = 0, seenRoute = 0, latchUs = 0, atLine = 0;
    bool bad = false;       // the interface ran dry during or after a change

    PanelTiming read() const
    { return {io.get(period), io.get(start), io.get(end), io.link(linkTotal), io.link(linkStart)}; }

    static PanelTiming make(unsigned lines, unsigned begin)
    {
        const unsigned blank = lines - height;
        return {clocks * lines, clocks * blank + before, clocks * lines - 1, (lines << 16) | (2 * clocks), begin};
    }

    // The interface's own way to wait with the next refresh until there is a picture (Qualcomm's name: adaptive variable refresh). Linux's
    // dpu_hw_intf.c has the names and places, and intf_5 of this chip reaches beyond them (dpu_12_2_glymur.h). PanelStill.h uses it. Here they are:
    // control, mode, trigger, the longest refresh, and the word that says when changes are taken. 0x26c before them is read since rc22.
    static constexpr unsigned vary[5] = {intf + 0x270, intf + 0x274, intf + 0x278, intf + 0x27c, intf + 0x60};

    // Reads only. The panel must be at 60 Hz, as the firmware leaves it.
    unsigned inspect()
    {
        if (!(io.get(intf) & 1)) return RateWhy::Off;
        if (io.get(hsync) != ((clocks << 16) | 4) || io.get(pulse) != clocks * sync ||
            io.get(period) != clocks * slowLines || io.get(start) != clocks * (slowLines - height) + before ||
            io.get(end) != clocks * slowLines - 1) return RateWhy::Timing;
        if ((io.get(config) >> 31) || io.get(fetch)) return RateWhy::Fetch;
        seenRoute = io.get(active);
        if (!(seenRoute & mine)) return RateWhy::Route;
        return inspectLink();
    }
    // Apart, for the journal: the first look at registers that no build has read here before.
    unsigned inspectLink()
    {
        seenTotal = io.link(linkTotal);
        seenStart = io.link(linkStart);
        seenActive = io.link(linkActive);
        if (seenTotal != ((slowLines << 16) | (2 * clocks)) || seenActive != ((height << 16) | width)) return RateWhy::Link;
        // The lines that make it 60 Hz are either behind the sync pulse or before
        // it. The blank in front of the pulse, or behind it, stays as it is.
        const unsigned lines = seenStart >> 16, blank = fastLines - height, more = slowLines - fastLines;
        if ((seenStart & 0xffff) >= 2 * clocks - width) return RateWhy::Blank;
        unsigned begin, middle = seenStart;
        if (lines >= more + sync && lines <= more + blank) { begin = seenStart - (more << 16); middle = seenStart - ((slowLines - midLines) << 16); }
        else if (lines >= sync && lines <= blank) begin = seenStart;
        else return RateWhy::Blank;
        slow = make(slowLines, seenStart);
        mid = make(midLines, middle);
        fast = make(fastLines, begin);
        return slow == read() ? RateWhy::Fine : RateWhy::Timing;
    }

    // On the thread that owns the display engine, with no flip under way.
    // FORCE is for the way back: it writes without waiting for a calm moment.
    unsigned change(const PanelTiming &to, bool force = false)
    {
        if (!force && io.get(flush)) return RateWhy::Busy;
        // [measured, Surface] They count without being asked to.
        if (!counting() && (io.get(countEnable) & 3) != 3) io.set(countEnable, 3);
        io.set(clear, underrun);
        const unsigned first = io.get(frame), began = io.now();
        bool written = false;
        while (!written) {
            const bool late = io.now() - began > 40000;
            if (late && !force) return RateWhy::Edge;
            const bool held = io.hold();
            const unsigned at = io.get(line);
            // The shorter blank has 32 lines, 137 microseconds.
            if (late || (io.get(frame) != first && at < 12)) {
                atLine = at;
                io.set(period, to.period);
                io.set(start, to.start);
                io.set(end, to.end);
                io.setLink(linkTotal, to.total);
                io.setLink(linkStart, to.begin);
                io.set(intfFlush, mine);
                io.set(flush, flushIntf);
                written = true;
            }
            io.release(held);
            if (!written) io.spin();
        }
        const unsigned sent = io.now();
        while (io.get(flush) & flushIntf) {
            if (io.now() - sent > 60000) return RateWhy::Latch;
            io.pause();
        }
        latchUs = io.now() - sent;
        if (!(read() == to)) return RateWhy::Readback;
        if (dry()) return RateWhy::Underrun;
        return RateWhy::Fine;
    }
    bool counting()
    {
        const unsigned f = io.get(frame), l = io.get(line);
        for (unsigned i = 0; i < 40; ++i) {
            io.spin();
            if (io.get(line) != l || io.get(frame) != f) return true;
        }
        return false;
    }
    bool dry()
    {
        const bool now = io.get(status) & underrun;
        bad |= now;
        return now;
    }

    // Thousandths of a hertz over about MS milliseconds, from one refresh to another; 0: it stands.
    unsigned measure(unsigned ms)
    {
        const unsigned from = edge();
        if (!from) return 0;
        const unsigned first = io.get(frame);
        io.sleep(ms);
        const unsigned to = edge();
        if (!to) return 0;
        const unsigned frames = io.get(frame) - first, us = to - from;
        return us ? unsigned(uint64_t(frames) * 1000000000u / us) : 0;
    }
    // When the next refresh began, 0: none came in 50 ms.
    unsigned edge()
    {
        const unsigned first = io.get(frame), began = io.now();
        while (io.get(frame) == first) {
            if (io.now() - began > 50000) return 0;
            io.spin();
        }
        const unsigned at = io.now();
        return at ? at : 1;
    }
    static bool right(unsigned milli, unsigned hz)
    {
        const unsigned want = unsigned(119730ull * fastLines / linesOf(hz));        // 120 is twice what was measured at 60
        return milli > want - want / 100 && milli < want + want / 100;
    }
};
} // namespace m7

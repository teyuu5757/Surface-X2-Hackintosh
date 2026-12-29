// SPDX-License-Identifier: MIT
// 27.3-0.0.4. The level of each of the CPU's clusters by its load, held down by its
// temperature and by the power that may be used. Specifications read, nothing
// copied: Linux's schedutil (a quarter more than what the busiest core needs),
// and Guoguang's governor of the X1E (X1EGopDisplay.cpp, MIT), whose findings are
// kept: up at once, down after a while, and a floor while frames are shown.
//
// The voltage is not set here or anywhere in this project: the platform's
// firmware gives each level its own.
#pragma once
#include "../../platform/Shared.h"
#include "../../platform/Tsens.h"

namespace surface6 {
struct CpuGovernor {
    static constexpr unsigned mostLevels = 32;
    // MHz. The floors: idle, while frames are shown, and that on the battery.
    static constexpr unsigned idle = 900, shown = 3000, shownBattery = 2200, coolest = 1000;
    static constexpr unsigned battery = 3000, low = 2000, step = 250, unknown = 3000;
    static constexpr unsigned holdMs = 100, holdShownMs = 300;
    static constexpr int warm = 850, hot = 920, veryHot = 1000;     // tenths of a degree; Linux shuts down at 115 C

    unsigned count = 0, mhz[mostLevels]{};
    unsigned at = 0;            // the place in the table that is set
    unsigned wish = 0, since = 0;   // the highest wish of the time before a step down
    unsigned cap = 0;           // by the temperature
    unsigned boot = 0;          // the place that the firmware has chosen
    unsigned held = mostLevels; // 27.3-0.1.1: not above this place, for a test (SurfaceCPU.cpp, setProperties)

    void table(unsigned n, const unsigned *khz, unsigned now)
    {
        count = n < mostLevels ? n : mostLevels;
        for (unsigned i = 0; i < count; ++i) mhz[i] = khz[i] / 1000;
        at = now < count ? now : count - 1;
        cap = count - 1;
        boot = at;
        wish = since = 0;
    }
    // The lowest place that has as much, or the last.
    unsigned least(unsigned need) const
    {
        unsigned i = 0;
        while (i + 1 < count && mhz[i] < need) ++i;
        return i;
    }
    // The highest that has no more, or the first.
    unsigned atMost(unsigned limit) const
    {
        unsigned i = count - 1;
        while (i && mhz[i] > limit) --i;
        return i;
    }
    // Twice a second.
    void heat(int now)
    {
        const unsigned top = count - 1, bottom = least(coolest);
        if (now == Tsens::none) { if (cap > atMost(unknown)) cap = atMost(unknown); return; }
        if (now > hot) {
            const unsigned down = now > veryHot ? 4 : 1;
            if (cap > at) cap = at;
            cap = cap > bottom + down ? cap - down : bottom;
        } else if (now < warm && cap < top) ++cap;
    }
    unsigned powered(const PowerLimit &p) const
    {
        if (p.mode == PowerLimit::Mains) return count - 1;
        const unsigned most = p.mode == PowerLimit::Low ? low : battery, less = p.steps * step;
        return atMost(most > coolest + less ? most - less : coolest);
    }
    // BUSY: percent of the time that the busiest core of the cluster has worked
    // since the last call, at the level that is set. FRAMES: some were shown lately.
    unsigned next(unsigned busy, bool frames, const PowerLimit &power, unsigned nowMs)
    {
        const unsigned allowed = powered(power) < cap ? powered(power) : cap, most = allowed < held ? allowed : held;
        unsigned want = busy >= 90 ? count - 1 : least(mhz[at] * busy / 80);
        unsigned floor = least(!frames ? idle : power.mode == PowerLimit::Mains ? shown : shownBattery);
        // On the mains frames never get less than they had without all this.
        if (frames && power.mode == PowerLimit::Mains && floor < boot) floor = boot;
        if (want < floor) want = floor;
        if (want > most) want = most;
        if (want >= at || at > most) { wish = 0; since = nowMs; return want; }
        if (want > wish) wish = want;
        if (nowMs - since < (frames ? holdShownMs : holdMs)) return at;
        want = wish;
        wish = 0;
        since = nowMs;
        return want;
    }
};

// Whether frames are being shown: some within the last 300 ms, and not one alone.
struct FrameWatch {
    unsigned seen = 0, last = 0, before = 0;
    bool look(unsigned frames, unsigned nowMs)
    {
        if (frames != seen) { seen = frames; before = last; last = nowMs ? nowMs : 1; }
        return last && before && nowMs - last < 300 && last - before < 300;
    }
};
} // namespace surface6

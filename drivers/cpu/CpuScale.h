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

    // 27.3-1.0.21. What the modes change (Shared::mode). The first row is what there was before; the limits by temperature and power are the same in all of them and come last.
    // MOST: no more than this, in MHz. SHOWN and IDLE: the floors, where 0 leaves the one above. FULL: a core that is busy for so many percent gets the highest level. PART: what it
    // needs is counted so that it would be busy for so many. HOLD: how long a level stays when less is needed, without and with frames. SUDDEN: who works after a pause gets all at once.
    struct Rules { unsigned most, shown, idle, full, part, hold, holdShown; bool sudden; };
    static constexpr Rules rules[Shared::Modes] = {
        {~0u, 0, 0, 90, 80, holdMs, holdShownMs, false},            // balanced
        {2920, shownBattery, 0, 90, 80, holdMs, holdMs, false},     // saver: 2918 MHz is a level of the group that works then
        {~0u, 0, 1800, 70, 60, 1000, 1500, true}};                  // performance
    // debug.surface_calm, off at every start. What frames get (LIVELY) does not ask how much work there is: a film or a moving wallpaper keeps a fifth of one core busy and had both
    // groups at 3.07 and 3.44 GHz all the same. Once the work beside the frames has been small for AFTER ms without a break, FLOOR is enough, which is what frames get on the battery.
    // LIGHT and ALL: how many MHz the busiest core and all of a group may really use, as a mean of some looks; SUDDEN: the busiest in a single look. More than that, or a core that works
    // for 3 ms without a rest (quick), and it is as without all this at once. Who is disturbed again soon waits twice as long the next time, up to LONGEST.
    struct Calm {
        static constexpr unsigned after = 3000, longest = 48000, soon = 10000, floor = 2200, light = 800, all = 1600, sudden = 1500, looks = 16;
        bool on = false, counts = false;
        unsigned since = 0, wait = after, mean = 0, sum = 0;    // the means are kept times LOOKS
        // Nothing is shown any more, or another mode: that is no disturbance.
        void end() { on = counts = false; }
        void disturbed(unsigned nowMs)
        {
            if (on) wait = nowMs - since < soon ? (wait < longest / 2 ? wait * 2 : longest) : after;
            end();
        }
        // NEED, TOGETHER: MHz used since the last look. True: FLOOR will do.
        bool look(unsigned need, unsigned together, unsigned nowMs)
        {
            if (!counts) { counts = true; since = nowMs; mean = need * looks; sum = together * looks; }
            mean += need - mean / looks;
            sum += together - sum / looks;
            if (need > sudden || mean > light * looks || sum > all * looks) { disturbed(nowMs); return false; }
            if (!on && nowMs - since >= wait) { on = true; since = nowMs; }
            return on;
        }
    } calm{};

    unsigned mode = Shared::Balanced;
    bool resting = false;       // saver: nobody is given work here, so the lowest level will do

    unsigned count = 0, mhz[mostLevels]{};
    unsigned at = 0;            // the place in the table that is set
    unsigned wish = 0, since = 0;   // the highest wish of the time before a step down
    unsigned cap = 0;           // by the temperature
    unsigned boot = 0;          // the place that the firmware has chosen

    void table(unsigned n, const unsigned *khz, unsigned now)
    {
        count = n < mostLevels ? n : mostLevels;
        for (unsigned i = 0; i < count; ++i) mhz[i] = khz[i] / 1000;
        at = now < count ? now : count - 1;
        cap = count - 1;
        boot = at;
        wish = since = 0;
        mode = Shared::Balanced;
        resting = false;
        calm = {};
    }
    // Another mode counts from now on. RESTS: this cluster gets no work in it. Returns the place to set at once: the lowest for one that rests, and for one that is back as much as
    // frames get, for whoever comes finds it asleep. Otherwise what is set stays, and the next look finds what fits.
    unsigned turn(unsigned to, bool rests, const PowerLimit &p, unsigned nowMs)
    {
        const bool back = resting && !rests;
        mode = to < Shared::Modes ? to : unsigned(Shared::Balanced);
        resting = rests;
        calm = {};
        wish = 0;
        since = nowMs;
        const unsigned most = this->most(p), want = resting ? 0 : back ? lively(p) : at;
        return want < most ? want : most;
    }
    // The highest place that temperature, power and mode allow together.
    unsigned most(const PowerLimit &p) const
    {
        const unsigned hers = atMost(rules[mode].most), lower = powered(p) < cap ? powered(p) : cap;
        return hers < lower ? hers : lower;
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
    // What frames get: on the mains never less than they had without all this.
    unsigned lively(const PowerLimit &p) const
    {
        if (rules[mode].shown) return least(rules[mode].shown);
        const unsigned n = least(p.mode == PowerLimit::Mains ? shown : shownBattery);
        return p.mode == PowerLimit::Mains && n < boot ? boot : n;
    }
    // 27.3-0.10.16. Somebody works after a pause: at once as much as frames get, for as long as anything is held. What it really needs is seen at the next look.
    unsigned quick(const PowerLimit &p, unsigned nowMs)
    {
        if (resting) return at;
        calm.disturbed(nowMs);
        const unsigned most = this->most(p), wanted = rules[mode].sudden ? count - 1 : lively(p), want = wanted < most ? wanted : most;
        if (want <= at) return at;
        wish = 0;
        since = nowMs;
        return want;
    }
    bool slow(const PowerLimit &p) const { return !resting && at < (rules[mode].sudden ? count - 1 : lively(p)) && at < most(p); }
    // BUSY: percent of the time that the busiest core of the cluster has worked
    // since the last call, at the level that is set. TOGETHER: the same of all its
    // cores, added up. FRAMES: some were shown lately.
    //
    // 27.3-0.9.8. Programs that wait for each other (a script and what it starts, a
    // thread and the one that made it, both ends of a pipe) keep one core's worth of
    // work going on two or more, and none of them is busy for long. By the busiest
    // alone the clock went down to 900 MHz, and starting a program took 3.3 ms instead
    // of 1.6 (measured, 27.3-0.9.7). So what they do together counts as well, up to
    // the level that frames get.
    // STEADY: frames alone are the reason for FRAMES, and debug.surface_calm is on.
    unsigned next(unsigned busy, unsigned together, bool frames, const PowerLimit &power, unsigned nowMs, bool steady = false)
    {
        const Rules &r = rules[mode];
        const unsigned most = this->most(power);
        const unsigned lively = this->lively(power);
        if (resting) { wish = 0; since = nowMs; return 0; }
        unsigned want = busy >= r.full ? count - 1 : least(mhz[at] * busy / r.part);
        if (together > busy + busy / 4) {
            const unsigned turns = together >= 75 ? lively : least(mhz[at] * together / 60);
            if (want < turns) want = turns < lively ? turns : lively;
        }
        // Of the balanced mode on the mains alone: the saver and the battery have no higher floor than that.
        const bool may = steady && frames && mode == Shared::Balanced && power.mode == PowerLimit::Mains;
        if (!may) calm.end();
        const unsigned enough = least(Calm::floor), shown = may && calm.look(mhz[at] * busy / 100, mhz[at] * together / 100, nowMs) && enough < lively ? enough : lively;
        const unsigned floor = frames ? shown : least(r.idle ? r.idle : idle);
        if (want < floor) want = floor;
        if (want > most) want = most;
        if (want >= at || at > most) { wish = 0; since = nowMs; return want; }
        if (want > wish) wish = want;
        if (nowMs - since < (frames ? r.holdShown : r.hold)) return at;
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

// 27.3-0.2.8. Whether programs wait for the internal disk. They and the disk's driver take turns then, no core is busy for long, and by the load
// alone the clock goes down to its lowest, where each turn takes several times as long: 16 programs that wrote to one file got 23 MB/s, and
// 84 with some cores kept busy (measured, 27.3-0.2.7). So a working disk counts like frames that are shown. FEW requests since the last
// look, 8 to 20 ms ago: what the system writes now and then by itself does not count.
struct DiskWatch {
    static constexpr unsigned few = 4, holdMs = 100;
    unsigned seen = 0, last = 0;
    bool look(unsigned requests, unsigned nowMs)
    {
        const unsigned more = requests - seen;
        seen = requests;
        if (more >= few) last = nowMs ? nowMs : 1;
        return last && nowMs - last < holdMs;
    }
};
} // namespace surface6

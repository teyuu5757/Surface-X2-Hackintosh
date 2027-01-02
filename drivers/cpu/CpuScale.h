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
    unsigned mode = Shared::Balanced;
    bool resting = false;       // saver: nobody is given work here, so the lowest level will do

    unsigned count = 0, mhz[mostLevels]{};
    unsigned at = 0;            // the place in the table that is set
    unsigned wish = 0, since = 0;   // the highest wish of the time before a step down
    unsigned cap = 0;           // by the temperature
    unsigned boot = 0;          // the place that the firmware has chosen
    unsigned sureAt = 0, sureCount = 0, tired = 0;      // the highest level given to a doubt: since when, how often; until when the lower floor does not count, 0: it does
    bool brief = false;         // a program's start has it at the highest level: that is over soon
    bool doubt = false;         // there may be more work than a burst: next() wants it looked at once more
    unsigned floor = 0;         // 27.3-1.1.7, debug.surface_floor: the lowest clock with frames, in MHz; 0: lively()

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
    }
    // Another mode counts from now on. RESTS: this cluster gets no work in it. Returns the place to set at once: the lowest for one that rests, and for one that is back as much as
    // frames get, for whoever comes finds it asleep. Otherwise what is set stays, and the next look finds what fits.
    unsigned turn(unsigned to, bool rests, const PowerLimit &p, unsigned nowMs)
    {
        const bool back = resting && !rests;
        mode = to < Shared::Modes ? to : unsigned(Shared::Balanced);
        resting = rests;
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
    // What stays while frames are shown and little is done. The second group had never less than 3436 MHz then, only because the firmware starts it there, though it has a level of 3033. What a program
    // gets that works without a rest (quick(), TOGETHER below) is not lower for it. Only in the balanced mode: the others have floors of their own.
    unsigned held(const PowerLimit &p) const
    {
        const unsigned usual = lively(p), lower = floor && !tired && mode == Shared::Balanced ? least(floor) : usual;
        return lower < usual ? lower : usual;
    }
    // 27.3-1.1.8. With that lower clock the signs of work are looked at twice. A moving wallpaper has a burst of work 30 times a second: for one window some cores together have as much as one that never
    // rests, and one of them may work for 3 ms without a rest. Each of it held the usual clock for 300 ms, so on the lit lock screen the second group never went lower, whatever the floor was (measured,
    // 27.3-1.1.7). Now such a sign is a doubt, and the cluster is looked at once more, PATIENCE later: the burst is over then, and who still works gets the highest level at once, which makes up for the wait.
    // Where that comes again and again, MANY times within WHILEMS, the bursts are longer than that, or one program after the other is started: then for RESTMS it is as without a lower floor.
    static constexpr unsigned briefMs = 50;     // a small program is there after 15
    static constexpr unsigned many = 4, whileMs = 2000, restMs = 30000;
    static constexpr unsigned againMs = 2, surely = 90, turns = 75;     // how long is looked; percent: one core that never rests; some that take turns
    bool patient(const PowerLimit &p, bool frames) const { return frames && !resting && held(p) < lively(p); }
    // In microseconds, MS of them at the usual clock: a burst takes longer at a lower one.
    unsigned patience(unsigned ms, const PowerLimit &p) const { return ms * 1000 * mhz[lively(p)] / mhz[at]; }
    // 27.3-0.10.16. Somebody works after a pause: at once as much as frames get, for as long as anything is held. What it really needs is seen at the next look.
    unsigned quick(const PowerLimit &p, unsigned nowMs)
    {
        if (resting) return at;
        const unsigned most = this->most(p), wanted = rules[mode].sudden ? count - 1 : lively(p), want = wanted < most ? wanted : most;
        if (want <= at) return at;
        wish = 0;
        since = nowMs;
        return want;
    }
    // The second look: BUSY and TOGETHER since the first.
    unsigned sure(unsigned busy, unsigned together, const PowerLimit &p, unsigned nowMs)
    {
        const unsigned most = this->most(p);
        if (resting || (busy < surely && together < turns) || most <= at) return at;
        wish = 0;
        since = nowMs;
        if (!sureCount || nowMs - sureAt > whileMs) { sureAt = nowMs; sureCount = 0; }
        if (++sureCount >= many) { tired = nowMs + restMs; if (!tired) tired = 1; sureCount = 0; }
        return most;
    }
    // A program is being started: all that is allowed.
    unsigned program(const PowerLimit &p, unsigned nowMs)
    {
        const unsigned most = this->most(p);
        if (resting || most <= at) return at;
        wish = 0;
        since = nowMs;
        brief = true;
        return most;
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
    unsigned next(unsigned busy, unsigned together, bool frames, const PowerLimit &power, unsigned nowMs)
    {
        const Rules &r = rules[mode];
        const unsigned most = this->most(power);
        const unsigned lively = this->lively(power);
        if (resting) { wish = 0; since = nowMs; return 0; }
        unsigned want = busy >= r.full ? count - 1 : least(mhz[at] * busy / r.part);
        if (tired && int(nowMs - tired) >= 0) tired = 0;
        doubt = false;
        if (together > busy + busy / 4) {
            doubt = together >= CpuGovernor::turns && patient(power, frames) && at < most;
            const unsigned turns = together < CpuGovernor::turns ? least(mhz[at] * together / 60) : doubt ? held(power) : lively;
            if (want < turns) want = turns < lively ? turns : lively;
        }
        const unsigned lowest = frames ? held(power) : least(r.idle ? r.idle : idle);
        if (want < lowest) want = lowest;
        if (want > most) want = most;
        if (want >= at || at > most) { wish = 0; since = nowMs; brief = false; return want; }
        if (want > wish) wish = want;
        if (nowMs - since < (brief ? briefMs : frames ? r.holdShown : r.hold)) return at;
        brief = false;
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

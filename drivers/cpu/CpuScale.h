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

    // 27.3-1.1.11, debug.surface_quiet: the balanced mode by need. Until now a group had never less than 3072 or 3436 MHz while pictures were shown, whatever they needed, on the battery too: its lower
    // floor there hangs on a limit that is switched off (PowerLimit::limits), and the firmware's level of the start came on top. And every level stayed for 300 ms by the highest wish within them, so one
    // busy look of 8 ms in 300 was enough to keep it. A film takes 1.9 W that way, and 0.5 W at 2227 MHz in the saver (measured, 27.3-1.1.9).
    //   Pictures: as much as their busiest core needs on the average to be through in half of the time, NEEDED at the least. Not by one look: a burst that is over needs nothing any more. If all cores
    //   together have no more than one core's worth of work (TURNSMOST), they may be waiting for each other, and then the sum of it has to fit into most of the time (PARTTURNS).
    //   A burst: who works on beyond the patience gets the usual clock, and the highest if that is not enough either; a program's start gets the highest at once.
    //   Down: as soon as three looks in a row want less (HOLDNEED), to what they want and not to the highest wish of a long time. On the model (tests/cpu/desk.inc) 8 to 32 ms give the same power, for a
    //   film does not go up at all any more, and with less than 24 a program that works and waits in turns gets slower. One level lower only after HOLDSTEP, or it goes to and fro between two.
    //   Somebody touches it (INPUT): the floor is the usual one, as until now.
    static constexpr unsigned needed = 2200, holdNeedMs = 24, holdStepMs = 250, partShown = 50, partAlone = 65, partTurns = 85, turnsMost = 130;
    bool need = false, input = false;
    unsigned mean = 0, meanAll = 0;     // what the busiest core does on the average of some looks, and all of them together, in MHz: so it means the same after a step
    unsigned restPlace = 0;     // where a group stays that gets no work
    // 27.3-1.1.18, debug.surface_film_floor. NEEDED is there for the picture of a window that is moved or a page that glides: 3.4 ms of work at 3436 MHz take 5.3 ms at 2200 and 6.9 at 1690, of the 8.35 that
    // there are. Beside a film the panel gets as many pictures (118 a second, measured), but with little work in each. So FILM counts in its place while the busiest core does no more than LIGHT, and not once
    // two looks in a row have more than that, while programs wait for much from the disk, or when somebody touches the machine, and then not for FILMAFTER.
    static constexpr unsigned light = 1000, filmAfterMs = 1000;
    unsigned film = 0, heavies = 0, calmFrom = 0;
    bool easy = false;
    // Why not, at the last look (FILMNO), for the sysctl: EASY it is allowed; no pictures; somebody touches the machine; the disk; two heavy looks in a row; a heavy average; and only the wait after one of them.
    enum FilmNo : unsigned { Easy, NoPictures, Hand, Disk, Heavy, Average, Wait, FilmNos };
    unsigned filmNo = Wait;
    bool disk = false;          // programs wait for much from the disk; INPUT says so as well, but it is no hand
    unsigned behind = 0;        // debug.surface_background and surface_utility: there is such work here, and it may ask for so many MHz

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
        mean = meanAll = 0;
        const unsigned most = this->most(p), want = resting ? restPlace : back ? lively(p) : at;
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
        const unsigned usual = lively(p);
        if (byNeed()) { const unsigned own = input ? usual : least(floor ? floor : easy ? film : needed); return own < usual ? own : usual; }
        const unsigned lower = floor && !tired && mode == Shared::Balanced ? least(floor) : usual;
        return lower < usual ? lower : usual;
    }
    // 27.3-1.1.8. With that lower clock the signs of work are looked at twice. A moving wallpaper has a burst of work 30 times a second: for one window some cores together have as much as one that never
    // rests, and one of them may work for 3 ms without a rest. Each of it held the usual clock for 300 ms, so on the lit lock screen the second group never went lower, whatever the floor was (measured,
    // 27.3-1.1.7). Now such a sign is a doubt, and the cluster is looked at once more, PATIENCE later: the burst is over then, and who still works gets the highest level at once, which makes up for the wait.
    // Where that comes again and again, MANY times within WHILEMS, the bursts are longer than that, or one program after the other is started: then for RESTMS it is as without a lower floor.
    static constexpr unsigned briefMs = 50;     // a small program is there after 15
    static constexpr unsigned many = 4, whileMs = 2000, restMs = 30000;
    static constexpr unsigned againMs = 2, surely = 90, turns = 75;     // how long is looked; percent: one core that never rests; some that take turns
    bool byNeed() const { return need && mode == Shared::Balanced; }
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
        if (resting || (busy < surely && (together < turns || byNeed())) || most <= at) return at;     // by need the tails of several threads are no sign of turns
        wish = 0;
        since = nowMs;
        // By need: first the usual clock. Who is still busy at the next look gets the highest (next()), and a burst that is through by then has not cost it.
        if (byNeed() && at < lively(p)) return lively(p) < most ? lively(p) : most;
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
        doubt = false;              // also of a group that has come to rest with one
        if (resting) { wish = 0; since = nowMs; return restPlace; }
        if (byNeed()) return needs(busy, together, frames, power, nowMs);
        unsigned want = busy >= r.full ? count - 1 : least(mhz[at] * busy / r.part);
        if (tired && int(nowMs - tired) >= 0) tired = 0;
        if (together > busy + busy / 4) {
            doubt = together >= CpuGovernor::turns && patient(power, frames) && at < most;
            const unsigned turns = together < CpuGovernor::turns ? least(mhz[at] * together / 60) : doubt ? held(power) : lively;
            if (want < turns) want = turns < lively ? turns : lively;
        }
        const unsigned lowest = above(frames ? held(power) : least(r.idle ? r.idle : idle));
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
private:
    unsigned above(unsigned place) const { return behind && mhz[place] < behind ? least(behind) : place; }
    unsigned needs(unsigned busy, unsigned together, bool frames, const PowerLimit &power, unsigned nowMs)
    {
        const Rules &r = rules[mode];
        const unsigned most = this->most(power), usual = lively(power);
        mean = (3 * mean + mhz[at] * busy / 100 + 2) / 4;
        meanAll = (3 * meanAll + mhz[at] * together / 100 + 2) / 4;
        heavies = mhz[at] * busy / 100 > light ? heavies + 1 : 0;
        filmNo = !frames ? NoPictures : disk ? Disk : input ? Hand : heavies >= 2 ? Heavy : mean > light ? Average : Wait;
        // 27.3-1.1.19. Only after a hand, or a time without pictures, a second has to be quiet first. Until then that was so after everything, and beside a real film something came about once a second: a file
        // that was read, a burst of 16 ms. So the lower floor was allowed for 32 to 45 % of the time (measured), and the model waits for 64 to 70 % of it, while the reasons themselves take 3 to 10.
        if (!film || filmNo == NoPictures || filmNo == Hand) calmFrom = nowMs;
        easy = film && filmNo == Wait && nowMs - calmFrom >= filmAfterMs;
        if (easy) filmNo = Easy;
        unsigned want;
        const bool full = busy >= r.full;
        if (frames) {
            unsigned wants = mean * 100 / partShown;
            if (const unsigned inTurns = meanAll * 100 / partTurns; meanAll * 100 <= mhz[at] * turnsMost && wants < inTurns) wants = inTurns;
            want = wants > mhz[at] && wants <= mhz[at] + mhz[at] / 20 ? at : least(wants);      // a twentieth more is no reason to go up
            if (full && patient(power, true) && at < usual) { doubt = at < most; if (want < at) want = at; }
            else if (full) want = count - 1;
        } else {
            want = full ? count - 1 : least(mhz[at] * busy / partAlone);
            if (together > busy + busy / 4) { const unsigned all = together < turns ? least(mhz[at] * together / 60) : usual; if (want < all) want = all < usual ? all : usual; }
        }
        const unsigned lowest = above(frames ? held(power) : least(idle));
        if (want < lowest) want = lowest;
        if (want > most) want = most;
        if (want >= at || at > most) { wish = 0; since = nowMs; if (want > at) brief = false; return want; }
        if (want > wish) wish = want;
        // One step lower is worth little, and the next look may want it back.
        if (nowMs - since < (brief ? briefMs : frames && wish + 1 == at ? holdStepMs : holdNeedMs)) return at;
        brief = false;
        want = wish;
        wish = 0;
        since = nowMs;
        return want;
    }
};

// 27.3-1.1.11. Which cores get work in the balanced mode. With little to do one group is enough, and the other one gets none and rests at a low clock: each group takes power for its clock alone,
// 0.25 W at 3072 MHz with hardly any work and 0.055 W at rest (measured). Three arrangements, each with more than the one before:
//   Little: the slower group alone. The same work takes the least there; a program that is started would begin on it, so that and every other sign of more ends this at once.
//   One: the faster group alone. A burst needs only its clock, nothing has to move.
//   All: when that is not enough.
// Up at once, down when none of the signs has come for CALMMS, and for LITTLEMS before work has to move to the other group.
// 27.3-1.1.17: on the Surface Little was left 30 to 60 times a minute beside a film, each time for a second or so: 40 requests to the disk in one look, a thread that works for 20 ms. Most of it is over
// before the other group has begun. So the disk and a thread that works on have to be there in a second look too; they get the clock at once all the same (CpuGovernor).
struct CpuQuiet {
    enum Who : unsigned { All, One, Little };
    enum Why : unsigned { Calm, Input, Program, Busy, Crowd, Work, Disk, Off, Reasons };
    static constexpr unsigned calmMs = 300, littleMs = 600, inputMs = 500;
    // 27.3-1.1.19, debug.surface_quiet_stay: the faster group is asked for in the third look at a thread that works on, not in the second, and left 150 ms after the last sign, not 600. Beside a film it worked for
    // a tenth of the time and took as much as the slower one in all of it (623 and 559 mW, measured two minutes after a start). On the model (tests/cpu/desk.inc, Film) the cores take 13 %
    // less beside a film and 3 to 15 in other scenes; 169 pictures are late in place of 162, of 28737; and a calculation of 228 ms takes 2 ms longer.
    //   No limit where the cost of a level begins to rise, 2764 MHz on the slower and 2841 on the faster group (curve.sh), with more only in the second look that needs it: on the model the cores take 5 % less
    //   beside a film, but all of it comes from the picture's own bursts, and 202 pictures are late. Without those nothing is saved, and no look knows in advance which of them will be late.
    static constexpr unsigned littleStayMs = 150;
    bool stay = false;
    // 27.3-1.1.14, with debug.surface_idle_clock: sooner. On the model (tests/cpu/desk.inc) nothing is slower for it; a real Mac takes its groups down several times a second (measured, M4 Pro).
    static constexpr unsigned calmSoonMs = 100, littleSoonMs = 200, inputSoonMs = 150;
    bool soon = false;
    unsigned inputFor() const { return soon ? inputSoonMs : inputMs; }
    // WORK: what all cores do on the average of some looks, in MHz: every picture is a burst. Six cores at 2200 MHz have 13200; a film or a moving wallpaper takes about 1500. CROWD: percent, of six cores,
    // in one look.
    static constexpr unsigned enterWork = 3600, leaveWork = 7200, littleWork = 3000, outgrown = 4500, crowd = 420;
    static constexpr unsigned steady = 1700;    // MHz that one core does on the average: a film has 500, a picture at every refresh 1400. Who has more waits now and then, but not for long
    // Who has as much as a picture at every refresh needs, or nearly, does not get there at all: a window that moves by itself lost a picture as its work went to the other group (27.3-1.1.11, measured).
    static constexpr unsigned light = CpuGovernor::light;
    unsigned who = All, why = Off, since = 0, changes = 0, work = 0, reasons[Reasons]{};
    unsigned insists = 0;       // so many looks in a row had a thread that works on

    // LEVEL: the switch, 0 off, 1 down to One, 2 down to Little. The signs are those since the last call.
    // STEADY: what the busiest core does on the average, in MHz.
    struct Signs { bool input, program, busy, disk; unsigned crowded, work, steady; };
    // Another mode: it begins with all cores, and what has been counted stays.
    void leave(unsigned nowMs) { who = All; why = Off; since = nowMs; work = insists = 0; }
    unsigned look(unsigned level, const Signs &s, unsigned nowMs, bool whole = true)
    {
        if (!level) { work = 0; return go(All, Off, nowMs); }
        if (whole) work = (7 * work + s.work + 4) / 8;
        insists = s.busy ? insists + 1 : whole ? 0 : insists;
        if (s.crowded >= crowd || work > leaveWork || s.disk) return go(All, s.disk ? Disk : s.crowded >= crowd ? Crowd : Work, nowMs, true);
        if (who == All) {
            if (work > enterWork) since = nowMs;
            return nowMs - since >= (soon ? calmSoonMs : calmMs) ? go(One, Calm, nowMs) : who;
        }
        const bool busy = insists >= (stay ? 3 : 2), much = who == Little ? work > outgrown : work > littleWork || s.steady > light;
        if (s.input || s.program || busy || much) return go(One, s.input ? Input : s.program ? Program : busy ? Busy : Work, nowMs, true);
        return level > 1 && who == One && nowMs - since >= (stay ? littleStayMs : soon ? littleSoonMs : littleMs) ? go(Little, Calm, nowMs) : level == 1 && who == Little ? go(One, Off, nowMs) : who;
    }
private:
    // AGAIN: the sign counts also if the arrangement is this one already.
    unsigned go(unsigned to, unsigned reason, unsigned nowMs, bool again = false)
    {
        if (to != who) { who = to; why = reason; ++changes; ++reasons[reason]; since = nowMs; }
        else if (again) since = nowMs;
        return who;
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
    static constexpr unsigned few = 4, holdMs = 100, many = 24;
    unsigned seen = 0, last = 0;
    bool hard = false;              // 27.3-1.1.11: MANY in this look. What a film or a page reads by the way is less, and no reason for all cores and the usual clock
    bool on = false;                // 27.3-1.1.17: and in the one before: only then all cores are worth it
    bool look(unsigned requests, unsigned nowMs)
    {
        const unsigned more = requests - seen;
        seen = requests;
        if (more >= few) last = nowMs ? nowMs : 1;
        const bool now = more >= many && more < 1u << 31;
        on = now && hard;
        hard = now;
        return last && nowMs - last < holdMs;
    }
};
} // namespace surface6

// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-1.1.7. While the display is dark the panel itself rests. Until now dark was only the brightness 0: the panel, its link and the display engine went on
// as with a picture. Two steps, for they are measured apart (debug.surface_panel_rest, 0 after every start):
//
//   1  the panel is told to sleep (DPCD 0x600 = 2, "D3"); the link and the picture go on
//   2  before that the picture's timing stands and the link sends nothing. Clocks and PHY stay as they are
//
// Its supply stays on in both (pins 18 and 70, not touched here).
//
// After X1EEdpLink.h and X1EGopDisplay.cpp of sqlsec's exp/el2-v5 (patch 0059, BSD-2-Clause-Patent), which do it for the sleep of a Yoga: their order of steps,
// the patterns and the way back are kept. Ours is:
//   - The places are the X2's (DisplayMap.h; glymur.dtsi, displayport-controller@af6c000). The link is at 0xaf6d000; what follows it there is as in X1ETypecDp.h,
//     with which the external display runs on this chip since 27.3-0.10.37.
//
//         0xaf6d000 main link   +4 state   +8 configuration   +0x38 lanes   +0x40 ready        X1E: 0xaea0400 and on
//         0xae3a000 timing of the picture (INTF 5)   +0xac refreshes                            X1E: INTF 5 too
//         0xaf0809c pixels   a0 link   a4 its registers   a8 side channel   b0 registers        dispcc-glymur.c, disp_cc_mdss_dptx3_* and _ahb
//
//   - The PHY is not written. Upstream sets the strength of the lanes by the X1E's table; for the X2's eDP PHY we have none. The one that the firmware found
//     good stays, and the panel is told the same one again. If it asks for another it does not get it, and the training fails.
//   - Nothing of the link is read before its clocks were looked at: without them the machine restarts.
#pragma once
#include <stdint.h>
#include "PanelRate.h"

namespace m7 {
struct RestWhy {
    // LIT: it is not dark any more. CLOCK: one of the five does not run. PICTURE: the timing does not run. LONG: a refresh may be a long one (PanelStill.h).
    // MOVING: a change is under way. LINK: it does not send. LANES: not as the controller has them, or the panel has not got hold of them. TALK: the panel does
    // not answer. BRIGHT: its level is not 0. REFUSED: it does not go to sleep. STANDS: the timing goes on. RUNS: it does not begin again. ASLEEP: the panel
    // does not wake. PATTERN, RECOVERY, EVEN: where the training ended. VIDEO: the link sends no picture. LOST: the panel does not get it.
    // FORGOT: it does not take back how its light is set. WORD: an earlier start with this version did not get it back, so it does not rest by itself.
    enum : unsigned { Fine, Lit, Clock, Picture, Long, Moving, Link, Lanes, Talk, Bright, Refused, Stands, Runs, Asleep, Pattern, Recovery, Even, Video, Lost, Forgot, Word };
};

// IO: get, set from 0xae01000 and link, setLink from 0xaf6d000 as for PanelRate; clock(at) from 0xaf08000, read only; read(at, bytes, n) and write(at, bytes, n)
// for the panel's own registers, true if it took them; mark(step) before what the step does; pause(us), which may sleep; now() in microseconds.
template<class IO> struct PanelRest {
    using Rate = PanelRate<IO>;
    using Why = RestWhy;
    static constexpr unsigned control = 0, state = 4, config = 8, map = 0x38, ready = 0x40;
    static constexpr unsigned runs = 1, renew = 2, boundary = 1u << 25, video = 0x80;
    static constexpr unsigned clocks[] = {0xb0, 0xa8, 0xa4, 0xa0, 0x9c};           // that of the registers first
    static constexpr unsigned power = 0x600, status = 0x202, follows = 0x107, light = 0x720;
    enum Step : unsigned { Look, Stop, Sleep, Wake, Train, Done, Steps };

    struct Kept { uint32_t control, config, map; uint8_t caps[16], set[9], scramble, pick, light[5]; } kept{};
    IO &io;
    bool asleep = false, quiet = false;
    unsigned lanes = 0, mbps = 0, trained = 0, rounds = 0, pattern = 0, wakeUs = 0;
    unsigned forgot = 0;                        // registers that the panel had no longer as they were, a bit for each: 0x107, 0x720, 0x721, 0x724; 16: and did not take
    uint8_t lane[6]{};                          // what the panel said last, 0x202 to 0x207

    explicit PanelRest(IO &i) : io(i) {}

    bool clocked() const
    {
        for (const unsigned at : clocks) { const uint32_t v = io.clock(at); if (!(v & 1) || v >> 31) return false; }
        return true;
    }
    // Of the link, with a look at the clocks before each: one that goes during a pause would end the machine with the next access. 0 then, and nothing is written.
    uint32_t link(unsigned at) const { return clocked() ? io.link(at) : 0; }
    void setLink(unsigned at, uint32_t v) { if (clocked()) io.setLink(at, v); }
    bool each(unsigned bits) const
    {
        for (unsigned i = 0; i < lanes; ++i) if ((lane[i / 2] >> i % 2 * 4 & bits) != bits) return false;
        return lanes;
    }
    bool listen() { return io.read(status, lane, sizeof(lane)); }
    bool even() const { return each(7) && lane[2] & 1; }
    bool good() { return listen() && even() && lane[3] & 1; }

    // Reads only. 0: everything is as it has to be, and KEPT has what the way back needs.
    unsigned look()
    {
        if (!clocked()) return Why::Clock;
        if (!(io.get(Rate::intf) & 1) || !moves()) return Why::Picture;
        if (io.get(Rate::vary[0]) & 1) return Why::Long;
        if (io.get(Rate::flush)) return Why::Moving;
        kept = {};
        kept.control = link(control);
        kept.config = link(config);
        kept.map = link(map);
        if (!(kept.control & runs) || !(link(ready) & 1)) return Why::Link;
        if (!io.read(0, kept.caps, 16) || !io.read(0x100, kept.set, 9) || !io.read(0x10a, &kept.scramble, 1) || !io.read(light, kept.light, 5)) return Why::Talk;
        lanes = kept.set[1] & 31;
        mbps = kept.set[0] * 270u;
        if (!kept.set[0]) {
            // A rate from the panel's own table (eDP 1.4), in steps of 0.2 Mbit/s: its number instead of the rate.
            uint8_t v[2]{};
            if (!io.read(0x115, &kept.pick, 1) || !io.read(0x10 + 2 * (kept.pick & 7), v, 2)) return Why::Talk;
            mbps = (v[0] | unsigned(v[1]) << 8) / 5;
        }
        if ((lanes != 1 && lanes != 2 && lanes != 4) || (kept.config >> 4 & 3) + 1 != lanes || mbps < 1620 || mbps > 8100) return Why::Lanes;
        return good() ? Why::Fine : Why::Lanes;
    }
    // LEVEL 1 or 2. Behind a look() that was fine. Not 0: all is as before, or BROKEN says that it is not.
    unsigned down(unsigned level)
    {
        if (level == 2) {
            io.mark(Stop);
            quiet = true;
            io.set(Rate::intf, 0);
            io.pause(40000);                    // the refresh that is under way still ends
            if (moves()) { (void)up(); return Why::Stands; }
            setLink(state, 0);
            io.pause(20000);
            setLink(control, kept.control & ~runs);
        }
        io.mark(Sleep);
        asleep = true;
        if (tell(2, 2, 500)) return Why::Fine;
        (void)up();
        return Why::Refused;
    }
    // Whatever was done is undone. 0: the panel has the picture again.
    unsigned up()
    {
        const unsigned from = io.now();
        io.mark(Wake);
        trained = rounds = forgot = 0;
        const unsigned why = back();
        wakeUs = io.now() - from;
        if (why) return why;
        if (!remind()) return Why::Forgot;
        asleep = quiet = false;
        io.mark(Done);
        return Why::Fine;
    }

private:
    bool moves()
    {
        const unsigned frame = io.get(Rate::frame);
        for (unsigned i = 0; i < 40; ++i) { io.pause(1000); if (io.get(Rate::frame) != frame) return true; }
        return false;
    }
    // A sleeping panel may lose what it was told. Without its way to set the light (0x721) the backlight's driver would leave it dark for good: false, and it is asked
    // again with all else. The others are tried three times. The level itself is that driver's; it is 0 now.
    bool remind()
    {
        bool lit = false;
        for (unsigned i = 0; i < 3; ++i) {
            uint8_t now[5]{}, one = 0;
            unsigned other = 0;
            const auto back = [&](unsigned at, uint8_t is, uint8_t was, unsigned bit) { if (is != was) { other |= bit; (void)io.write(at, &was, 1); } };
            if (io.read(follows, &one, 1)) back(follows, one, kept.set[7], 1); else other |= 16;
            if (io.read(light, now, 5)) {
                lit = now[1] == kept.light[1];
                back(light + 4, now[4], kept.light[4], 8);
                back(light + 1, now[1], kept.light[1], 4);
                back(light, now[0], kept.light[0], 2);
            } else other |= 16;
            if (!other) { forgot &= ~16u; return true; }
            forgot |= other | 16;
        }
        uint8_t mode = 0;
        return lit || (io.read(light + 1, &mode, 1) && mode == kept.light[1]);
    }
    // What the panel has to do: 1 be awake, 2 sleep.
    bool tell(uint8_t what, unsigned tries, unsigned us)
    {
        for (unsigned i = 0; i < tries; ++i) { if (io.write(power, &what, 1)) return true; io.pause(us); }
        return false;
    }
    unsigned back()
    {
        if (!clocked()) return Why::Clock;
        if (quiet) {
            // First the timing: upstream's first pattern never got ready without it.
            io.set(Rate::intf, 1);
            if (!moves()) return Why::Runs;
        }
        if (!tell(1, 4, 2000)) return Why::Asleep;
        io.pause(5000);
        // It may still have hold of the lanes. Then there is nothing to agree on.
        if (quiet) setLink(control, kept.control | runs);
        for (unsigned i = 0; i < 5; ++i) {
            if (listen() && even() && !show()) return Why::Fine;
            io.pause(2000);
        }
        io.mark(Train);
        unsigned why = Why::Fine;
        for (trained = 1; trained <= 3; ++trained) {
            why = train();
            if (!why) why = show();
            if (!why) return Why::Fine;
            (void)end();
            io.pause(20000);
        }
        // As it was, whatever the panel makes of it.
        trained = 3;
        setLink(config, kept.config);
        setLink(map, kept.map);
        setLink(control, kept.control | runs);
        setLink(state, video);
        return why;
    }
    bool end() { const uint8_t none = 0; return io.write(0x102, &none, 1); }
    // The link sends the picture, and the panel is in step with it.
    unsigned show()
    {
        setLink(state, video);
        bool sends = false;
        for (unsigned i = 0; i < 50 && !sends; ++i) { sends = link(ready) & 1; if (!sends) io.pause(1000); }
        if (!sends) return Why::Video;
        for (unsigned i = 0; i < 50; ++i) { if (good()) return Why::Fine; io.pause(2000); }
        return Why::Lost;
    }
    // The controller sends a pattern: its bit in the state, and the one that says so.
    bool sends(unsigned bit)
    {
        setLink(state, 0);
        setLink(state, bit);
        for (unsigned i = 0; i <= 50; ++i) { if (link(ready) & bit << 3) return true; io.pause(200); }
        return false;
    }
    // The panel looks for it, with the lanes' strength as the firmware had it.
    bool seek(uint8_t what) { const uint8_t v[5] = {what, kept.set[3], kept.set[4], kept.set[5], kept.set[6]}; return io.write(0x102, v, 5); }
    unsigned train()
    {
        const uint32_t base = kept.control & ~(runs | renew);
        setLink(state, 0);
        setLink(control, base);
        setLink(control, base | renew);
        io.pause(100);
        setLink(control, base);
        setLink(control, (base & ~boundary) | runs);     // without the boundary of a picture the patterns do not wait for one
        setLink(config, kept.config);
        setLink(map, kept.map);
        if (!(kept.set[0] ? io.write(0x100, kept.set, 2) : io.write(0x101, kept.set + 1, 1) && io.write(0x115, &kept.pick, 1)) ||
            !io.write(0x107, kept.set + 7, 2) || (kept.scramble && !io.write(0x10a, &kept.scramble, 1))) return Why::Talk;
        const unsigned asked = kept.caps[14] & 127, wait = asked ? (asked > 4 ? 16000 : asked * 4000) : 0;

        if (!sends(1)) return Why::Pattern;
        if (!seek(0x21)) return Why::Talk;
        bool has = false;
        for (unsigned i = 0; i < 10 && !has; ++i) { ++rounds; io.pause(wait ? wait : 100); has = listen() && each(1); }
        if (!has) return Why::Recovery;

        pattern = mbps >= 8100 && kept.caps[3] & 0x80 ? 4 : kept.caps[2] & 0x40 ? 3 : 2;
        if (!sends(pattern == 4 ? 16 : pattern == 3 ? 4 : 2)) return Why::Pattern;
        if (!seek(pattern == 4 ? 7 : 0x20 | pattern)) return Why::Talk;
        has = false;
        for (unsigned i = 0; i < 6 && !has; ++i) {
            ++rounds;
            io.pause(wait ? wait : 400);
            if (!listen()) return Why::Talk;
            if (!each(1)) return Why::Recovery;
            has = even();
        }
        if (!end()) return Why::Talk;
        if (!has) return Why::Even;
        setLink(state, 0);
        setLink(control, kept.control | runs);
        setLink(config, kept.config);
        return Why::Fine;
    }
};

// When. The first time in a start that a level is used is a trial of ten seconds: dark as it is, the panel wakes again by itself and has to get the picture.
// Only then does it rest for as long as the display is dark. A panel that did not come back is asked again every second, and sleeps no more in this start.
struct RestRule {
    enum Do : unsigned { Nothing, Down, Up, Again };
    static constexpr unsigned levels = 2, before = 1000, trial = 10000, pause = 1000, most = 30, looks = 10, early = 60000, never = ~0u;
    unsigned wanted = 0, level = 0;             // LEVEL: the one it rests with, 0: it is awake
    bool dark = false, broken = false, failed = false;  // BROKEN: no picture yet. FAILED: that, or it was refused; until the next start
    bool proven[levels + 1]{};
    unsigned since = 0, tries = 0, looked = 0;  // SINCE the last change, milliseconds. LOOKED: how often it could not go to sleep since it is dark

    // The word that the last start with this version left ("2 fine"): whether the panel was back. Anything else than these two is a step on which that start ended.
    static constexpr bool kept(const char *word)
    {
        const char *fine = "fine", *woke = "woke";
        if ((word[0] != '1' && word[0] != '2') || word[1] != ' ') return false;
        bool a = true, b = true;
        for (unsigned i = 0; i < 4; ++i) { a = a && word[2 + i] == fine[i]; b = b && word[2 + i] == woke[i]; if (!a && !b) return false; }
        return true;
    }
    // The display went dark or is to be lit. True: the panel has to be woken first.
    bool turn(bool isDark, unsigned now)
    {
        dark = isDark;
        looked = 0;
        if (dark) since = now;
        return again() && !dark;
    }
    // Somebody wants the panel, and it is not there: also after the last try there are new ones.
    bool again() { tries = 0; return level || broken; }
    bool ready() const { return dark && wanted && !failed && looked < looks; }
    Do next(unsigned now) const
    {
        const unsigned for_ = now - since;
        if (broken) return tries < most && for_ >= pause ? Again : Nothing;
        if (level) return level != wanted || !dark || (!proven[level] && for_ >= trial) ? Up : Nothing;
        return ready() && for_ >= before ? Down : Nothing;
    }
    // Milliseconds until next() may say something else by itself.
    unsigned left(unsigned now) const
    {
        const unsigned for_ = now - since, until = broken ? (tries < most ? pause : never) : level ? (proven[level] ? never : trial) : ready() ? before : never;
        return until == never ? never : for_ >= until ? 0 : until - for_;
    }
    void went(unsigned to, unsigned why, unsigned now) { since = now; if (why) failed = true; else level = to; }
    // WHY it did not go to sleep, when that is no fault and may be another way in a moment.
    void later(unsigned now) { since = now; ++looked; }
    // FROM: when it was told to wake; that it then took its time is no sleep.
    void came(unsigned why, unsigned from, unsigned now)
    {
        if (!why) { if (level && !broken && from - since >= trial) proven[level] = true; level = 0; broken = false; tries = 0; }
        else { ++tries; broken = failed = true; }
        since = now;
    }
};
} // namespace m7

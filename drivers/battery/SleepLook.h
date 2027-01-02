// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-1.1.21. The battery while the machine sleeps.
//
// Asleep (suspend-to-idle, kernel/patches/surface-desktop/0019) nothing of the system runs: one processor asks the drivers twenty times a second whether to wake, with its interrupts off, and all others stand
// still. So nobody saw the battery run out, and what was not saved would have been lost with it. Now the SAM is asked for the battery from that very place, every few minutes, and the system sleeps on meanwhile:
// no picture, no lock, two questions of about a millisecond each. Only when the battery is nearly empty and nothing charges it, or when nobody can say any more how it is, the system is woken. The driver of the
// SAM sees the same then and has the system shut down, with time for the programs to save (SurfaceSAM::end).
//
// Linux has no such look on these machines, and a Mac has a processor of its own for it; the limits are ours.
#pragma once
#include <stdint.h>

namespace charge {
struct SleepLook {
    enum Answer : unsigned { Stay, Low, Blind };            // BLIND: for so long nobody has said how the battery is
    // EVERY: seconds from one look to the next. One percent of the battery lasts for about six minutes at 5 W, which is what the machine takes awake with a dark display (measured); asleep it takes less.
    // Who does not answer is asked again every AGAINS seconds, and the system is woken when there has been no answer for GRACES more than EVERY.
    // PERCENT: where shutting down begins, so that it is over before 2, at which the machine would go off in any case. With a pack of 53.4 Wh (the least that the SAM has said; 1 % is 0.53 Wh):
    //   at the worst 5 is found with the next look, 300 s after it has begun. At the 5.1 W of an awake machine with a dark display that is 0.43 Wh, 0.8 %. What it takes asleep has not been measured; it has the
    //   same parts on and less to do. Even at 10 W it is 1.6 %
    //   awake again: three readings, 9 s, and at the most ENDS seconds for the programs and some 10 s for the rest. With everything at work, 22.5 W, 0.68 Wh, 1.3 %; at the 13.4 W of the lit lock screen 0.8 %
    // What is shown as 5 is at most 5.5: so 3.4 % are left, and 2.6 at the worst. (Watts measured on 27.3-1.1.1 and 1.1.3, seconds ours.)
    static constexpr unsigned every = 300, percent = 5;
    // How long the system has for shutting down by itself: woken for it, and awake at 2 %, where the same 22.5 W take 0.7 %.
    static constexpr unsigned ends = 90, endsAwake = 40;
    static constexpr unsigned firstS = 2, againS = 5, graceS = 120, readings = 3;
    struct Reading { bool read, external; unsigned percent; };

    uint64_t last = 0, good = 0, due = 0;
    bool begun = false;
    unsigned seen = 0;                                      // readings in a row that were low
    unsigned sleeps = 0, looks = 0, misses = 0;             // since the start. MISSES: looks without an answer
    unsigned said = 0;                                      // the ANSWER that ended the last sleep, if it was this
    Reading found{};                                        // the last one that there was

    // At every question of the kernel. CLOCK: ticks that also go on in a sleep, HZ of them in a second. SECONDS, LIMIT: EVERY and PERCENT, or what root has set for a trial; with LIMIT 0 nobody is woken for
    // an empty battery. ASK: a Reading, in much less than a second.
    template<class Clock, class Ask> Answer look(Clock clock, uint64_t hz, unsigned seconds, unsigned limit, Ask ask)
    {
        const uint64_t now = clock();
        if (!begun || now - last > hz) {
            begun = true;
            seen = said = 0;
            good = now;
            due = now + (seconds < firstS ? seconds : firstS) * hz;
            ++sleeps;
        }
        last = now;
        if (now < due) return Stay;
        ++looks;
        const Reading r = ask();
        last = clock();                                     // the question itself is no pause
        if (!r.read) {
            ++misses;
            seen = 0;
            due = last + againS * hz;
            return last - good > (uint64_t(seconds) + graceS) * hz ? say(Blind) : Stay;
        }
        found = r;
        good = last;
        seen = limit && !r.external && r.percent <= limit ? seen + 1 : 0;
        due = seen ? last : last + seconds * hz;            // a low one is asked for again at once
        return seen >= readings ? say(Low) : Stay;
    }
private:
    Answer say(Answer what) { said = what; seen = 0; return what; }
};
} // namespace charge

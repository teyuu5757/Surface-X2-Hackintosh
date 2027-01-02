// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-1.1.8. The second level of debug.surface_usb_rest: while both USB controllers rest, the supply that only they want at nominal (CX) goes one step down. Who needs how much of it is in
// platform/SupplyStep.h.
//
// That both controllers stand is not enough. Linux gives up nominal only with their main clocks off, and the rest of UsbRest.h leaves those as they are. What a clock at full speed needs
// while nothing is done with it is not written anywhere, so it counts as nominal: nothing is lowered before both come from the crystal. Nobody slows them yet; what they are at is told.
//
// The order is all that matters here. While it is low no register of a controller is read either. Down: both have rested once and come back, rest again, and nobody has taken a socket. Up: before either controller is touched, before the system
// sleeps or ends, and it has to be confirmed. As long as it is not, nothing else is done and it is asked for again.
//
// The first time in a start it is a trial of ten seconds. The word is on the disk before each step, and the disk is on a link that hangs on this supply: that "fine" could be written
// is part of the trial.
//
// IO: slow(), both main clocks come from the crystal; low(bool), the vote, 0 once the power processor has answered; mark(step), true once the word is on the disk; pause(ms).
#pragma once
#include <stdint.h>

namespace surface6 {
template<class IO> struct UsbSupply {
    enum Step : unsigned { Lower, Raise, Good, Steps };
    // BACK: it was not confirmed that the supply is at nominal again, at least once. CLOCK: a controller's main clock is not slow; no fault, looked at again.
    enum Why : unsigned { Fine, Vote, Note, Back, Clock };
    static constexpr unsigned settle = 3000, trial = 10000, again = 1000, tries = 20;
    IO &io;
    bool low = false, proven = false, failed = false;
    unsigned since = 0, why = 0, times = 0, waited = 0;                 // WAITED: the most votes that the way back took
    explicit UsbSupply(IO &i) : io(i) {}

    // CALM: both controllers rest and have been through their trials, and nobody wants one. WANTED: the second level. HELD: the system sleeps or ends.
    void look(bool wanted, bool calm, bool held, unsigned now)
    {
        if (!calm || held || !wanted) { (void)up(now); since = now; return; }
        // The last way back was not confirmed: asked again each second, also while nobody needs it.
        if (low && failed) { if (now - since >= again) { since = now; (void)up(now); } return; }
        if (low) { if (!proven && now - since >= trial && up(now)) { proven = !failed; since = now; } return; }
        if (!failed && now - since >= settle) down(now);
    }
    // True: it is at nominal, and the power processor has said so. NOTES: false when the disk may be gone already.
    bool up(unsigned now, bool notes = true)
    {
        if (!low) return true;
        if (notes) (void)io.mark(Raise);
        for (unsigned i = 1; i <= tries; ++i) {
            if (!io.low(false)) {
                low = false;
                since = now;
                if (i > waited) waited = i;
                if (i > 1) { failed = true; why = Back; }
                if (notes && !io.mark(Good)) { failed = true; why = Note; }
                return true;
            }
            io.pause(10);
        }
        failed = true;
        why = Back;
        return false;
    }
private:
    void down(unsigned now)
    {
        since = now;
        if (!io.slow()) { why = Clock; return; }
        why = Fine;
        if (!io.mark(Lower)) { failed = true; why = Note; return; }
        low = true;                                                     // whatever becomes of the vote: the way back is asked for
        if (io.low(true)) { failed = true; why = Vote; (void)up(now); return; }
        ++times;
    }
};
} // namespace surface6

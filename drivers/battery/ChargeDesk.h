// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-1.1.13. Between the program that hands in a charge limit (powerd, through SurfaceSMC.h) and the thread that talks to the SAM: the one waits for what the other finds out.
//
// powerd asks once or twice, some seven seconds after the start, and after a "no" it takes the limit back and never asks again in this start [measured, 27.3-1.1.12]. So "no" is only said
// when it is one: while it is not known yet, or what the SAM said first is not on the disk yet, the question stays open, for three seconds at the most.
#pragma once
#include "ChargeLimit.h"

namespace charge {
struct Desk {
    enum Ready : unsigned { NotYet, Here, Never };              // the SAM has said how it charges; it has not, and will not
    static constexpr unsigned step = 20, patience = 3000;       // milliseconds
    unsigned wish, asked, answered, ready, holds, calls;        // ASKED counts the wishes; ANSWERED is twice the number of the last one seen to, and 1 more if it is so. HOLDS: the limit now

    // By the program that calls. PAUSE(ms). True: the SAM has it so, by its own word, and nobody has asked for something else since.
    template<class Pause> bool want(unsigned percent, unsigned flags, Pause pause)
    {
        const unsigned mine = Wish::pack(percent, flags);
        __atomic_store_n(&wish, mine, __ATOMIC_RELEASE);
        const unsigned number = __atomic_add_fetch(&asked, 1, __ATOMIC_ACQ_REL);
        for (unsigned ms = 0; ms <= patience && __atomic_load_n(&ready, __ATOMIC_ACQUIRE) != Never; ms += step) {
            const unsigned a = __atomic_load_n(&answered, __ATOMIC_ACQUIRE);
            if (int(a / 2 - number) >= 0) return a & 1 && __atomic_load_n(&wish, __ATOMIC_ACQUIRE) == mine;
            pause(step);
        }
        return false;
    }
    Wish now() const { Wish w = Wish::of(__atomic_load_n(&wish, __ATOMIC_ACQUIRE)); w.percent = __atomic_load_n(&holds, __ATOMIC_ACQUIRE); return w; }

    // By the SAM's thread. The number first: a wish that comes in between is seen to now and once more.
    struct Question { unsigned number; Wish wish; };
    Question question() const { const unsigned n = __atomic_load_n(&asked, __ATOMIC_ACQUIRE); return {n, Wish::of(__atomic_load_n(&wish, __ATOMIC_ACQUIRE))}; }
    bool open() const { return __atomic_load_n(&asked, __ATOMIC_ACQUIRE) != __atomic_load_n(&answered, __ATOMIC_ACQUIRE) / 2; }
    void answer(const Question &q, const Limit &l, bool may, bool kept)
    {
        __atomic_store_n(&holds, l.now(), __ATOMIC_RELEASE);
        __atomic_store_n(&ready, unsigned(l.state == Limit::Known ? Here : l.state == Limit::Without ? Never : NotYet), __ATOMIC_RELEASE);
        if (!l.undecided(q.wish, may, kept)) __atomic_store_n(&answered, q.number * 2 + unsigned(q.wish.any && l.agrees(q.wish)), __ATOMIC_RELEASE);
    }
};
} // namespace charge

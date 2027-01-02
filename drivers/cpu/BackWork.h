// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-1.1.18, debug.surface_background, and debug.surface_utility since 27.3-1.1.19. How much of a core's time went to threads in the background, and to those that do a longer piece of work. The kernel's account of a core (recount) has all of its work in one sum, and by it a thread that
// indexes files kept the clock up as much as one that draws. The signs between the looks leave such threads out already (kernel patches 0031 and 0044); this is for the looks.
//
// The scheduler tells which class a thread has with each change (perfcontrol_thread_data::perfctl_class, by the priority it was given, osfmk/kern/sched_prim.c, thread_get_perfcontrol_class()). Each core
// keeps its own account in a line of its own: nothing is shared, nothing waits, and most changes end after one look at that line. The driver reads it from another core; TURN is odd while it is written.
// yzddmr6/onepluspad-2pro-macos (c19de4b5, SchedulerCallbacks.inc, interactiveFloorEligible()) tells them apart by the same two classes.
#pragma once
#include <stdint.h>

namespace surface6 {
struct BackWork {
    static constexpr unsigned cores = 12;
    // FRONT: all others, and none. BEHIND: the class "background", that nobody waits for: indexing, backups. UTILITY: what somebody may look at the progress of: unpacking, copying, loading.
    enum Kind : unsigned { Front, Behind, Utility, Kinds };
    // WORD: the round (IdleClock::round, which goes up by two), twice, and what kind of thread runs here. SINCE: from when on. SPENT: what each kind has had before that, added up.
    struct alignas(64) Core { unsigned turn = 0, word = 0; uint64_t since = 0, spent[Kinds] = {}; } core[cores];
    static unsigned word(unsigned round, unsigned kind) { return round * 2 + kind; }

    // From the scheduler, on the core itself with interrupts off.
    void changed(unsigned cpu, unsigned round, unsigned kind, uint64_t now)
    {
        if (cpu >= cores) return;
        auto &c = core[cpu];
        const unsigned is = word(round, kind), was = __atomic_load_n(&c.word, __ATOMIC_RELAXED);
        if (was == is) return;
        __atomic_store_n(&c.turn, c.turn + 1, __ATOMIC_RELAXED);
        __atomic_thread_fence(__ATOMIC_RELEASE);
        // Of an earlier round it is not known what came after it.
        if (const unsigned his = was - word(round, Front); his && his < Kinds && now > c.since) __atomic_store_n(&c.spent[his], c.spent[his] + (now - c.since), __ATOMIC_RELAXED);
        __atomic_store_n(&c.since, now, __ATOMIC_RELAXED);
        __atomic_store_n(&c.word, is, __ATOMIC_RELAXED);
        __atomic_store_n(&c.turn, c.turn + 1, __ATOMIC_RELEASE);
    }
    // By the driver: until NOW. It only grows within a round.
    uint64_t time(unsigned cpu, unsigned round, unsigned kind, uint64_t now) const
    {
        const auto &c = core[cpu];
        for (;;) {
            const unsigned turn = __atomic_load_n(&c.turn, __ATOMIC_ACQUIRE);
            const uint64_t since = __atomic_load_n(&c.since, __ATOMIC_RELAXED), spent = __atomic_load_n(&c.spent[kind], __ATOMIC_RELAXED);
            const unsigned is = __atomic_load_n(&c.word, __ATOMIC_RELAXED);
            __atomic_thread_fence(__ATOMIC_ACQUIRE);
            if (!(turn & 1) && __atomic_load_n(&c.turn, __ATOMIC_RELAXED) == turn) return spent + (is == word(round, kind) && now > since ? now - since : 0);
        }
    }
};
} // namespace surface6

// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-1.1.14, debug.surface_idle_clock. A group of cores takes power for its clock alone, also while none of them has work. When its last core goes idle its clock falls to the lowest at once, and the
// first core that has work again brings back the one that it had.
//
// Who tells of it: the scheduler, at each change of the thread on a core (sched_perfcontrol_register_callbacks, osfmk/arm/machine_routines_common.c; Apple's own governor gets its news there). No patch
// of the kernel. yzddmr6/onepluspad-2pro-macos (c19de4b5, drivers/soc/thermal/SchedulerCallbacks.inc, BSD-2-Clause-Patent) governs all of its clocks from there, on a chip with the same channels; the way
// in and out (ENTER, END) follows theirs, with a word for each core in place of one for all. sqlsec/Snapdragon-Hackintosh (4ac64ec) has nothing like it.
//
// That call comes in the middle of a change of threads, with interrupts off. So: nothing that waits, no memory, no line for the journal, two words to the group's own mailbox at the most (FastChannel in
// Scmi.h). Most calls find a core that had work and has other work now, and end after one look at a word of their own.
//
// THE RACE. One core goes idle as the last one while another comes back. Each first changes its bit of WORKING and then, with the group's lock, looks at all of it again and writes what fits. Whoever has
// the lock last sees the last state, so a group with work never keeps the lowest clock (tests/cpu/idle.cpp goes through every order of two and three cores). The lock is only held with interrupts off,
// here as in set(), and for two words, so nobody on the same core can hold it, and who waits for it waits for that long.
//
// THE END. OPEN is taken away, the call is taken off, and then INSIDE of every core has to be 0 once. Each core says INSIDE before it looks at OPEN, and the driver takes OPEN away before it looks at
// INSIDE, in one order for all (SEQ_CST): so a core is either waited for or finds it closed. One that has loaded the call before and comes much later, a core that is being started for one, finds it closed
// as well, or, if it has begun again meanwhile, brings a time from before BASE, for the scheduler takes the time before it loads the call; then it does nothing either. No message to the cores is needed.
//
// A SECOND WAY OUT. The driver's look every 8 ms (look()) puts a group right that works at the lowest clock, and if a group did work of which nobody told, three looks in a row, this is over for the whole start. REPAIRED
// also counts a core that was just on its way to do it itself; a few are no fault.
//
// IO: write(group, word), the two words; relax(), somebody else has the lock; between(where), a place where another core may come in between, and only the test does something there.
#pragma once
#include <stdint.h>

namespace surface6 {
template<class Io> struct IdleClock {
    static constexpr unsigned groups = 2, each = 6, cores = groups * each;
    // THE LIMIT: so long a group must have rested the last time, in microseconds. What one change costs is measured by build/surface-m7/team-b-quiet/step.sh. debug.surface_idle_rest sets another one until the
    // next start, to see what comes of it. It was 2000 until 27.3-1.1.17, and no group ever rested that long: 1.25 ms at the most beside a film and 1.36 with a still screen (measured). A request for another
    // clock is answered after 0.07 to 0.17 ms, with the way through the driver's thread in it, so a rest of 1 ms is some ten times what the core that wakes may have to wait for its clock.
    static constexpr unsigned restUs = 1000, restLeast = 200, restMost = 20000;
    // How long the groups rested, for the sysctl: up to so many microseconds, and the last beyond it.
    static constexpr unsigned bins = 7, upTo[bins - 1] = {100, 250, 500, 1000, 2000, 4000};
    enum Why : unsigned { Fine, Unheard };          // UNHEARD: a group had work and nobody had said so

    struct Group {
        unsigned held = 0;                          // the lock
        unsigned working = 0;                       // a bit for each core; changed without the lock
        unsigned target = 0, lowest = 0, written = 0;   // names of levels: what the driver wants, where it falls to, what the power processor was told last
        bool may = false;                           // it may fall: set by the driver
        uint64_t from = 0, last = 0, low = 0;       // since when it has no work; how long the last such time was; how long it stood at the lowest, added up
        uint64_t longest = 0;                       // the longest time without work since the beginning
        unsigned falls = 0, backs = 0, repaired = 0;
        unsigned odd = 0;                           // looks in a row that found work of which nobody had told
        uint64_t seen = 0;                          // LAST at the look before
        unsigned lasts[bins] = {};                  // what LAST was at the looks, each time once: a sample, for the call itself has no time for it
    } group[groups];
    Io io{};
    // Written by the core itself alone, also at a new beginning, for a late call may just be reading it; each in a line of the cache of its own. SAID: what it has said last, the ROUND and whether it
    // has no work. A word of an earlier round is none.
    // RESTS, WORKS: how often it has said that it has no work, and that it has some.
    struct alignas(64) Core { unsigned said = 0, inside = 0, rests = 0, works = 0; } core[cores];
    alignas(64) unsigned open = 0;
    unsigned round = 0;                             // two more at each beginning
    uint64_t base = 0;
    uint64_t rest = 0;                              // the limit in the clock's ticks
    unsigned ms = 1;                                // those in a millisecond
    unsigned why = Fine;

    // Before the first call comes, and nobody is inside. Who works is not known: all do, until they say that they are idle.
    void begin(unsigned ticksInMs, uint64_t now)
    {
        ms = ticksInMs;
        limit(restUs);
        base = now;
        io.between(0);
        for (auto &g : group) { __atomic_store_n(&g.working, (1u << each) - 1, __ATOMIC_RELAXED); g.from = g.last = g.longest = g.seen = 0; g.odd = 0; }
        io.between(0);
        __atomic_store_n(&round, round + 2, __ATOMIC_RELEASE);
        io.between(0);
        __atomic_store_n(&open, 1u, __ATOMIC_SEQ_CST);
    }
    void limit(unsigned us) { __atomic_store_n(&rest, uint64_t(ms) * us / 1000, __ATOMIC_RELAXED); }
    unsigned us(uint64_t ticks) const { const uint64_t n = ticks * 1000 / ms; return n < ~0u ? unsigned(n) : ~0u; }
    void end() { __atomic_store_n(&open, 0u, __ATOMIC_SEQ_CST); }
    // After END, and when the scheduler has been told that nobody listens.
    bool empty() const
    {
        for (const auto &c : core) if (__atomic_load_n(&c.inside, __ATOMIC_SEQ_CST)) return false;
        return true;
    }
    // From the scheduler, on the core CPU itself with interrupts off: it has no work from now on (NONE), or has some.
    void changed(unsigned cpu, bool none, uint64_t now)
    {
        if (cpu >= cores) return;
        auto &c = core[cpu];
        const unsigned word = __atomic_load_n(&round, __ATOMIC_RELAXED) + none;
        if (__atomic_load_n(&c.said, __ATOMIC_RELAXED) == word) return;
        io.between(0);
        __atomic_store_n(&c.inside, 1u, __ATOMIC_SEQ_CST);
        io.between(1);
        if (__atomic_load_n(&open, __ATOMIC_SEQ_CST) && now > base) {
            __atomic_store_n(&c.said, word, __ATOMIC_RELAXED);
            unsigned &often = none ? c.rests : c.works;
            __atomic_store_n(&often, often + 1, __ATOMIC_RELAXED);
            step(cpu, none, now);
        }
        __atomic_store_n(&c.inside, 0u, __ATOMIC_RELEASE);
    }
    // By the driver, with interrupts off. Another level: written now, or when there is work again if the group has fallen.
    void set(unsigned n, unsigned name)
    {
        auto &g = group[n];
        lock(g);
        const bool fallen = g.written == g.lowest && g.target != g.lowest && g.may && !__atomic_load_n(&g.working, __ATOMIC_SEQ_CST);
        g.target = name;
        if (!fallen || name == g.lowest) put(g, name);
        unlock(g);
    }
    // Whether the group may fall from now on, and how far. One that may not and has fallen has its level again when this returns.
    void allow(unsigned n, bool may, unsigned lowest)
    {
        auto &g = group[n];
        lock(g);
        g.may = may && !why;
        if (g.written != g.target) put(g, g.target);
        g.lowest = lowest;
        unlock(g);
    }
    // By the driver at each regular look, with interrupts off. BUSY: percent that its busiest core worked in the WINDOW ticks before NOW, which is when that was counted; the group may have gone idle since,
    // also while this waited for the lock. False: what the scheduler tells is not all.
    bool look(unsigned n, unsigned busy, uint64_t window, uint64_t now)
    {
        auto &g = group[n];
        lock(g);
        const unsigned works = __atomic_load_n(&g.working, __ATOMIC_SEQ_CST);
        bool right = true;
        if (g.last != g.seen) {
            g.seen = g.last;
            unsigned i = 0;
            while (i + 1 < bins && us(g.last) > upTo[i]) ++i;
            ++g.lasts[i];
        }
        // Idle since before the last look, and a core has worked in between: the group gets its clock. If the driver's own thread was held up while it read the cores' accounts, a part of the last time without
        // work is missing in this one, and it only looks like that (seen in the emulator on a busy Mac); three looks in a row are no such accident.
        const bool odd = !works && busy >= 25 && g.from && now > g.from && now - g.from > window + window / 4;
        g.odd = odd ? g.odd + 1 : 0;
        if (g.written != g.target) {
            if (works) { ++g.repaired; put(g, g.target); }
            else if (odd) put(g, g.target);
        }
        // Idle for long enough by now, though the time before was short.
        else if (!works && !odd && g.may && g.target != g.lowest && g.from && now > g.from && now - g.from >= __atomic_load_n(&rest, __ATOMIC_RELAXED)) { ++g.falls; put(g, g.lowest); }
        if (g.odd >= 3) { right = false; why = Unheard; g.may = false; }
        unlock(g);
        return right;
    }
private:
    void step(unsigned cpu, bool none, uint64_t now)
    {
        auto &g = group[cpu / each];
        const unsigned bit = 1u << cpu % each;
        io.between(2);
        const unsigned before = none ? __atomic_fetch_and(&g.working, ~bit, __ATOMIC_SEQ_CST) : __atomic_fetch_or(&g.working, bit, __ATOMIC_SEQ_CST);
        if (none ? before != bit : before != 0) return;     // others work on, or did already
        io.between(3);
        lock(g);
        const unsigned works = __atomic_load_n(&g.working, __ATOMIC_SEQ_CST);
        io.between(4);
        if (works) {
            if (g.from) { g.last = now > g.from ? now - g.from : 0; g.from = 0; if (g.last > g.longest) g.longest = g.last; }
            if (g.written != g.target) { g.low += g.last; ++g.backs; put(g, g.target); }
        } else {
            if (!g.from) g.from = now ? now : 1;
            if (g.may && g.last >= __atomic_load_n(&rest, __ATOMIC_RELAXED) && g.written != g.lowest && g.target != g.lowest) { ++g.falls; put(g, g.lowest); }
        }
        unlock(g);
    }
    void lock(Group &g) { while (__atomic_exchange_n(&g.held, 1u, __ATOMIC_ACQUIRE)) while (__atomic_load_n(&g.held, __ATOMIC_RELAXED)) io.relax(); }
    static void unlock(Group &g) { __atomic_store_n(&g.held, 0u, __ATOMIC_RELEASE); }
    void put(Group &g, unsigned name)
    {
        g.written = name;
        io.write(unsigned(&g - group), name);
    }
};
} // namespace surface6

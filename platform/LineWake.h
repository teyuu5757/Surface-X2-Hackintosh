// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// A driver's thread sleeps until something comes, or somebody wants something of it. 27.3-0.9.23 for the serial line of the Bluetooth controller, 27.3-0.9.24
// for the touch panel.
//
// Until then these drivers looked, at fixed times, and what came in between waited as long. The hardware can tell by itself: the serial engine has an
// interrupt when a word is there, and one for the last word of what came (geni-se.h of Linux, S_RX_FIFO_WATERMARK and S_RX_FIFO_LAST); the panel has a pin
// that is low as long as a report waits. LineTrust.h decides when that is relied on; until then, and if it turns out not to come, the thread looks as before.
//
// The interrupt only wakes. It is let through while the thread sleeps and shut off by the first one, so it can never come twice without the thread having
// run in between, whatever the hardware says. For one thread; ring() from the interrupt, kick() from anywhere.
//
// IO: arm(MS), then cancel() or block(), which is true when the time ran out; wake(); let(ON), whether the interrupt may come.
#pragma once
#include "LineTrust.h"
#include <stdint.h>

namespace surface6 {
template<class IO> struct LineWake {
    static constexpr unsigned nothing = 1000;       // interrupts in a row with nothing there
    IO io{};
    LineTrust trust{};
    uint32_t rang = 0, kicked = 0;
    unsigned empty = 0, rounds = 0;                 // ROUNDS: times that something had come
    uint64_t judged = 0;

    void begin(uint64_t now) { trust.begin(now, __atomic_load_n(&rang, __ATOMIC_RELAXED), rounds); judged = now; }
    void end() { trust.phase = LineTrust::Over; io.let(false); }
    void ring()
    {
        io.let(false);
        __atomic_add_fetch(&rang, 1u, __ATOMIC_RELEASE);
        io.wake();
    }
    void kick()
    {
        __atomic_store_n(&kicked, 1u, __ATOMIC_RELEASE);
        io.wake();
    }
    // LOOK takes what has come, and is true if that was something new. MS: how long to rest without the interrupt; SOON: not longer with it either. STALLED:
    // what came before has not been taken away yet, and nothing more is read. SWEEP: how long it rests at most while the interrupt is relied on.
    template<class Look> void rest(uint64_t now, unsigned ms, bool soon, bool stalled, Look look, unsigned sweep = LineTrust::sweepMs)
    {
        if (now - judged >= 1000) {
            judged = now;
            (void)trust.look(now, __atomic_load_n(&rang, __ATOMIC_ACQUIRE), rounds);
        }
        const bool listens = !stalled && (trust.phase == LineTrust::Listens || trust.relies());
        const uint32_t before = __atomic_load_n(&rang, __ATOMIC_ACQUIRE);
        io.arm(listens && trust.relies() && !soon ? sweep : ms);
        // After arm(): whoever kicks from here on ends the sleep.
        const bool there = !stalled && look();
        if (__atomic_exchange_n(&kicked, 0u, __ATOMIC_ACQ_REL) || there) {
            io.cancel();
            if (there) heard(false);
            return;
        }
        if (listens) io.let(true);
        const bool late = io.block();
        if (!listens) return;
        io.let(false);
        const bool came = __atomic_load_n(&rang, __ATOMIC_ACQUIRE) != before, data = look();
        if (data) heard(late && !came);
        else if (came && ++empty >= nothing) end();
    }
private:
    void heard(bool unheard)
    {
        ++rounds;
        empty = 0;
        if (trust.relies()) trust.found(unheard);
    }
};
} // namespace surface6

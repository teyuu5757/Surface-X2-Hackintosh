// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-1.1.18. How the thread of the SAM waits for its serial engine (Registers::delay and wait, UartKernel.h).
//
// An answer takes the SAM the better part of a millisecond. Until 27.3-1.1.17 it was waited for in steps of 3 us with IODelay, which on this machine puts the thread to sleep however short
// it is: dozens of times for each answer, and there are four answers a second. Now
//   level 1  the same steps are waited out on the clock, and the processor stays awake for that millisecond, as it did in effect before
//   level 2  between the questions the thread sleeps with the engine's interrupt on. That is for the keyboard cover, whose reports come by themselves: it was looked for every 4 ms. The line is
//            GIC_SPI 461 of glymur.dtsi (i2c22@898000, the same engine in its other use) and 493, a level, in the DSDT of a sister machine (a published sample) beside the same address. The engine's two registers for
//            it are those that the Bluetooth controller's engine has used since 27.3-0.9.23 (Uart.h, interrupts)
// The answers are not waited for with the interrupt: each would end two or three sleeps (tests/platform/serial_pace.cpp: 11 a second instead of 4), and the engine keeps 64 bytes, less than the
// longest answer. WAKE: a LineWake (../LineWake.h). CLOCK: nap(us), doze() for 1 ms, spin(us), ms().
#pragma once
#include <stdint.h>
#include "../LineTrust.h"

namespace sam {
template<class Wake, class Clock> struct SerialPace {
    enum Level : uint32_t { Naps, Awake, Line };
    enum State : uint32_t { Untried, On, Refused };         // as PaceLine in ../PaceSwitch.h
    static constexpr unsigned coverMs = 4, lineMs = 50;     // how often a cover is looked for, without and with an interrupt that is relied on: the engine keeps two reports
    uint32_t level = Awake, line = Untried;
    uint32_t naps = 0, dozes = 0, spun = 0, rests = 0;      // short sleeps, those of 1 ms, us on the clock, and sleeps that the interrupt may end
    bool taken = false;                                     // the kernel's part gives a line once, and it is never given back
    Wake wake{};
    Clock clock{};

    bool listens() const { return line == On && wake.trust.phase != surface6::LineTrust::Over; }
    bool relies() const { return line == On && wake.trust.relies(); }
    // By the thread, whenever it is about to rest: what the switch wants. PORT: interrupts(on).
    template<class Port> void turn(Port &port, void (*rang)(void *), void *context)
    {
        const bool wants = __atomic_load_n(&level, __ATOMIC_ACQUIRE) == Line;
        if (wants == (line != Untried)) return;
        if (!wants) return stop(port);
        if (!taken) taken = wake.io.take(rang, context);
        if (taken) { port.interrupts(true); wake.trust = {}; wake.empty = 0; wake.begin(clock.ms()); }
        __atomic_store_n(&line, uint32_t(taken ? On : Refused), __ATOMIC_RELEASE);
    }
    template<class Port> void stop(Port &port)
    {
        if (line == On) { wake.end(); port.interrupts(false); }
        __atomic_store_n(&line, uint32_t(Untried), __ATOMIC_RELEASE);
    }
    void brief(unsigned us)
    {
        if (__atomic_load_n(&level, __ATOMIC_RELAXED) == Naps) { count(naps); clock.nap(us); }
        else { count(spun, us); clock.spin(us); }
    }
    // For an answer. ELAPSED: us since it was asked for.
    void wait(uint64_t elapsed)
    {
        if (elapsed < 3000) return brief(3);
        count(dozes);
        clock.doze();
    }
    // Only while it LISTENS, for MS at the most. SPEAKS: there is a cover. THERE: whether the engine has something.
    template<class There> void sleep(unsigned ms, bool speaks, There there)
    {
        const unsigned quick = ms < coverMs ? ms : coverMs, slow = ms < lineMs ? ms : lineMs;
        count(rests);
        wake.rest(clock.ms(), speaks ? quick : ms, !speaks, false, there, slow);
    }
private:
    static void count(uint32_t &n, uint32_t by = 1) { __atomic_store_n(&n, n + by, __ATOMIC_RELAXED); }
};
} // namespace sam

// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// How long the machine may go on without a word from root, for SurfaceOff.cpp: from the loader for a version on trial (27.3-0.7.0), and since 27.3-0.8.1
// at any time, before something is tried that could make the system stand still. debug.x1e_boot_wdog: 60 to 600, so many seconds from now on, as often as
// one likes; 0, no longer; read, how many are left.
#pragma once
#include <stdint.h>

namespace surface6 {
struct Watch {
    static constexpr uint32_t least = 60, most = 600;
    uint32_t left, runs;            // seconds, 0: nobody waits. RUNS: there is a thread that counts them
    static constexpr uint32_t within(uint32_t s) { return s < least ? least : s > most ? most : s; }
    // False: no such time. START: a thread is needed now.
    bool want(int seconds, bool &start)
    {
        start = false;
        if (seconds && (seconds < int(least) || seconds > int(most))) return false;
        __atomic_store_n(&left, uint32_t(seconds), __ATOMIC_SEQ_CST);
        start = seconds && !__atomic_exchange_n(&runs, 1u, __ATOMIC_SEQ_CST);
        return true;
    }
    enum What : unsigned { Wait, End, Over };
    // By that thread, once a second. End: it is not needed any more. Over: the time has come.
    What second()
    {
        uint32_t s = __atomic_load_n(&left, __ATOMIC_SEQ_CST);
        if (!s) {
            __atomic_store_n(&runs, 0u, __ATOMIC_SEQ_CST);
            // Somebody may have asked again just now, and found this thread still there.
            return __atomic_load_n(&left, __ATOMIC_SEQ_CST) && !__atomic_exchange_n(&runs, 1u, __ATOMIC_SEQ_CST) ? Wait : End;
        }
        // Renewed at this very moment: then the new time counts.
        return __atomic_compare_exchange_n(&left, &s, s - 1, false, __ATOMIC_SEQ_CST, __ATOMIC_RELAXED) && s == 1 ? Over : Wait;
    }
};
} // namespace surface6

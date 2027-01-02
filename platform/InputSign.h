// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-1.1.11. Somebody touches the display or moves the pointer: the processors' driver (drivers/cpu) hears of it at once, and not when the work that comes of it has gone on for a while. It is woken
// only while it has lowered something (Shared::calm), and then once in INPUTEACH at the most; a word is written otherwise. By threads and timers, not from an interrupt.
#pragma once
#include "Shared.h"
#include <kern/thread.h>
#include <mach/vm_types.h>

extern "C" volatile uint32_t surface_clock_wanted;      // the kernel's (kernel/patches/surface-desktop/0031): a bit for each core that wants more, 31 for the start of a program (0044), 30 for this

namespace surface6 {
struct InputSign {
    static constexpr uint32_t bit = 1u << 30;
    static constexpr unsigned each = 50;                // ms
    static void give(Shared *s, unsigned nowMs)
    {
        if (!s) return;
        const unsigned before = Shared::read(s->inputAt);
        if (nowMs - before < each && before) return;
        Shared::store(s->inputAt, nowMs ? nowMs : 1);
        // The disk comes out of its deep rest now, and not when a program is to be read from it.
        if (const void *disk = __atomic_load_n(&s->diskSleeps, __ATOMIC_ACQUIRE)) thread_wakeup(const_cast<void *>(disk));
        if (!Shared::read(s->calm)) return;
        __atomic_fetch_or(&surface_clock_wanted, bit, __ATOMIC_RELEASE);
        thread_wakeup(const_cast<uint32_t *>(&surface_clock_wanted));
    }
};
} // namespace surface6

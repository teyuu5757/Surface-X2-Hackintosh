// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// When the system sleeps (suspend-to-idle, kernel/patches/surface-desktop/0019) one processor asks twenty times a second whether to wake.
// This is the power button's answer. With interrupts off: it neither waits for a thread nor takes a lock.
#pragma once
#include <stdint.h>

namespace surface6 {
struct WakeKey {
    // DEAF: the chip has not answered for two seconds. Then the machine wakes, because nothing else could wake it any more.
    enum Answer : uint8_t { Stay, Wake, Deaf };
    static constexpr unsigned silentLooks = 40;
    uint64_t last = 0;
    unsigned silent = 0;
    unsigned sleeps = 0;            // the buttons' thread compares it: what it read across a sleep does not count
    bool begun = false, away = false;

    // HZ: ticks of NOW in a second. The press that sent the machine to sleep does not wake it; the button has to be let go of first.
    Answer look(bool answered, bool pressed, uint64_t now, uint64_t hz)
    {
        if (!begun || now - last > hz) { begun = true; away = false; silent = 0; ++sleeps; }
        last = now;
        if (!answered) return ++silent >= silentLooks ? Deaf : Stay;
        silent = 0;
        if (!pressed) { away = true; return Stay; }
        return away ? Wake : Stay;
    }
};
} // namespace surface6

// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// When an interrupt is relied on. 27.3-0.7.2 for the Wi-Fi card, 27.3-0.9.23 for the Bluetooth controller's serial line as well.
//
// Wi-Fi: The card writes a word for each interrupt, and the root port, which knows the address, turns
// it into a line of the GIC. Upstream has relied on that from the beginning; here the driver used to look at everything each millisecond instead.
//
// First the interrupt is only listened to, while the driver goes on looking. When enough have come it is relied on, and the driver sleeps until something
// happens. If none comes although the card is at work, all stays as before. Even when it is relied on the driver looks at everything four times a second:
// should an interrupt be lost, the network waits for a quarter of a second and not for ever. If such a look finds that work has been waiting without an
// interrupt several times, looking is all there is again.
#pragma once
#include <stdint.h>

namespace surface6 {
struct LineTrust {
    static constexpr unsigned enough = 50, deafFrames = 400, deafMs = 10000, sweepMs = 250, most = 8;
    enum Phase : unsigned { Off, Listens, Relies, Over };
    unsigned phase = Off, missed = 0;
    uint64_t from = 0, count = 0, swept = 0;
    uint32_t frames = 0;

    void begin(uint64_t now, uint64_t interrupts, uint32_t seen) { phase = Listens; from = now; count = interrupts; frames = seen; }
    // Once a second. INTERRUPTS and SEEN: how many there were, and how many frames the card has brought. True: something has changed.
    bool look(uint64_t now, uint64_t interrupts, uint32_t seen)
    {
        if (phase == Listens) {
            if (interrupts - count >= enough) { phase = Relies; swept = now; return true; }
            if (interrupts == count && now - from >= deafMs && seen - frames >= deafFrames) { phase = Over; return true; }
        }
        if (phase == Relies && missed >= most) { phase = Over; return true; }
        return false;
    }
    bool relies() const { return phase == Relies; }
    // Whether to look at everything now.
    bool sweep(uint64_t now) { if (now - swept < sweepMs) return false; swept = now; return true; }
    // A look at everything found work (BUSY) although no interrupt had come since the last one.
    void found(bool busy) { if (busy) ++missed; else if (missed && !(++quiet % 64)) --missed; }
private:
    unsigned quiet = 0;
};
} // namespace surface6

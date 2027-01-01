// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Reading and writing on the serial line at the same time, and waking a controller that sleeps. For one thread.
//
// Each side holds the other one up while it is busy (RTS and CTS). A frame that is only written, and nothing read meanwhile, can wait for a
// controller that waits for us. So what comes in while a frame goes out is kept here.
#pragma once
#include <stdint.h>

namespace surface6 {
template<class Port>
struct BluetoothLine {
    static constexpr unsigned size = 4096, patience = 2000000, pause = 20000, tries = 3;    // us
    uint8_t ring[size]{};
    unsigned head = 0, held = 0;
    unsigned waking = 0;
    uint64_t wokeAt = 0;
    // For the journal: errors of the line; times woken up; without an answer; frames that were not taken; the longest wait for one, in us.
    unsigned errors = 0, wakes = 0, deaf = 0, stuck = 0, longest = 0;

    void pull(Port &p)
    {
        uint8_t v = 0;
        while (held < size) {
            const int rc = p.read(v);
            if (rc < 0) ++errors;
            if (rc <= 0) return;
            ring[(head + held++) % size] = v;
        }
    }
    unsigned take(uint8_t *out, unsigned most)
    {
        const unsigned n = held < most ? held : most;
        for (unsigned i = 0; i < n; ++i) out[i] = ring[(head + i) % size];
        head = (head + n) % size;
        held -= n;
        return n;
    }
    // READS: false for an HCI Reset after which the speed changes, since BluetoothSpeed.h listens for the answer itself.
    bool put(Port &p, const uint8_t *bytes, unsigned len, bool reads = true)
    {
        while (len) {
            const unsigned most = p.room(), n = len > most ? most : len;
            if (!p.begin(bytes, n)) return false;
            const uint64_t from = p.us();
            while (!p.sent()) {
                if (reads) pull(p);
                const uint64_t took = p.us() - from;
                if (took > patience) { p.forget(); ++stuck; return false; }
                p.wait(took);
            }
            if (const uint64_t took = p.us() - from; took > longest) longest = unsigned(took);
            if (!p.sentWell()) return false;
            bytes += n;
            len -= n;
        }
        return true;
    }
    // A controller that has announced its sleep answers the wake-up byte (0xfd, by 0xfc) as soon as it can listen. A command before that
    // would be lost. After three without an answer the frame goes out all the same, as it always did.
    bool awake(Port &p, bool asleep)
    {
        if (!asleep) { waking = 0; return true; }
        const uint64_t at = p.us();
        if (waking && at - wokeAt < pause) return false;
        if (waking == tries) { waking = 0; ++deaf; return true; }
        const uint8_t wake = 0xfd;
        if (put(p, &wake, 1)) ++wakes;
        ++waking;
        wokeAt = at;
        return false;
    }
};
} // namespace surface6

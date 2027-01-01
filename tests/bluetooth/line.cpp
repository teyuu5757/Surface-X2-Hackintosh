// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// BluetoothLine.h: a controller that takes nothing before it has sent, one that sleeps, and one that has died.
#include "../../drivers/bluetooth/BluetoothLine.h"
#include <cassert>
#include <cstdio>
#include <vector>
using surface6::BluetoothLine;

struct Port {
    uint64_t time = 0;
    std::vector<uint8_t> wire;          // what has left
    unsigned waiting = 0, next = 0;     // bytes that the controller wants to be rid of first
    bool dead = false, bad = false, busy = false, given = false;
    uint64_t until = 0;
    unsigned room() { return 16; }
    uint64_t us() { return time; }
    void wait(uint64_t elapsed) { time += elapsed < 3000 ? 3 : 1000; }
    bool begin(const uint8_t *p, unsigned n)
    {
        assert(n && n <= room() && !busy);
        wire.insert(wire.end(), p, p + n);
        busy = true; until = time + n * 4;
        return true;
    }
    bool sent() { if (busy && !dead && !waiting && time >= until) busy = false; return !busy; }
    bool sentWell() { return !bad; }
    void forget() { given = true; busy = false; }
    int read(uint8_t &v) { if (!waiting) return 0; --waiting; v = uint8_t(next++); return 1; }
};

int main()
{
    std::vector<uint8_t> frame(1029);
    for (unsigned i = 0; i < frame.size(); ++i) frame[i] = uint8_t(i * 7);
    {
        Port p; BluetoothLine<Port> l;
        p.waiting = 3000;
        assert(l.put(p, frame.data(), unsigned(frame.size())) && p.wire == frame && l.held == 3000 && !l.stuck);
        uint8_t out[128];
        unsigned n, seen = 0;
        p.waiting = 2500;                                   // the end of the ring lies in between
        l.pull(p);
        assert(l.held == 4096 && p.waiting == 1404);        // the rest stays with the controller
        while ((n = l.take(out, sizeof(out)))) {
            for (unsigned i = 0; i < n; ++i) assert(out[i] == uint8_t(seen++));
            l.pull(p);
        }
        assert(seen == 5500 && !p.waiting);
    }
    {   // An answer that somebody else listens for is left alone.
        Port p; BluetoothLine<Port> l;
        const uint8_t reset[] = {1, 3, 12, 0};
        assert(l.put(p, reset, 4, false) && !l.held);
    }
    {
        Port p; BluetoothLine<Port> l;
        p.dead = true;
        assert(!l.put(p, frame.data(), 40) && p.given && l.stuck == 1 && p.time < 2100000);
        Port q; q.bad = true;
        assert(!l.put(q, frame.data(), 40) && q.wire.size() == 16);
    }
    {   // Awake: nothing is sent. Asleep: one byte, and no command before the answer.
        Port p; BluetoothLine<Port> l;
        assert(l.awake(p, false) && p.wire.empty());
        assert(!l.awake(p, true) && p.wire == std::vector<uint8_t>{0xfd});
        for (unsigned i = 0; i < 5; ++i) { p.time += 1000; assert(!l.awake(p, true)); }
        assert(p.wire.size() == 1 && l.awake(p, false) && l.wakes == 1 && !l.deaf && !l.waking);
        // Without an answer three times, and then as it was before.
        unsigned rounds = 0;
        const uint64_t from = p.time;
        while (!l.awake(p, true)) { p.time += 1000; assert(++rounds < 100); }
        assert(p.wire.size() == 4 && l.deaf == 1 && p.time - from >= 60000 && p.time - from < 70000);
    }
    printf("PASS\n");
}

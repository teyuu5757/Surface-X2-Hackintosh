// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
#include "../../drivers/usb/EndpointZero.h"
#include <cassert>
#include <cstring>

// 26C60 xHCI fixture. Synthetic addresses, independent virtual rings.
int main()
{
    M5EndpointZero trace;
    constexpr uint64_t ring = 0x110004000ull, td = 0x110008000ull;
    uint32_t ir[24] = {}, event[8] = {};
    uint32_t chain[] = {
        0x01000680, 0x00120000, 0x00400008, 0x00030841,
        0xdead0000, 0x00000000, 0x00400012, 0x00010c05,
        0x00000000, 0x00000000, 0x00400000, 0x00001021
    };
    trace.add(ring, sizeof(event), event);
    trace.add(td, sizeof(chain), chain);
    ir[14] = uint32_t(ring) | 8;
    ir[15] = ring >> 32;
    auto send = [&](unsigned phase, unsigned residue, unsigned control = 0x01018001) {
        event[0] = uint32_t(td) + 16 * (phase - 1);
        event[1] = td >> 32;
        event[2] = 0x04000000 | residue;
        event[3] = control;
        trace.observe(1, ir + 8);
    };
    const unsigned residual[] = {0, 8, 18, 0};
    for (unsigned phase = 1; phase <= 3; ++phase) {
        memset(event, 0, sizeof(event));
        const auto n = trace.begin(ir);
        assert(n == phase && !trace.begin(ir));
        send(phase, residual[phase]);
        trace.observe(1, ir + 8);
        assert(!trace.finish(n + 1).number);
        const auto r = trace.finish(n);
        assert(r.verified == 1 && r.events == 1 && r.phase == phase);
        assert((r.status >> 24) == 4 && (r.status & 0xffffff) == residual[phase]);
        assert(r.irqMask == 2 && r.readable == 2 && r.control == 0x01018001);
    }
    auto n = trace.begin(ir);
    trace.observe(1, ir + 8);        // stale
    send(1, 8, 0x01038001);         // interrupt IN
    send(1, 8, 0x01018401);         // command completion
    send(1, 8, 0x01018005);         // Event Data
    send(1, 8, 0x00018001);         // slot zero
    assert(!trace.finish(n).events);
    n = trace.begin(ir);
    chain[0] ^= 1;                  // unrelated request
    send(2, 18);
    auto unknown = trace.finish(n);
    assert(unknown.events == 1 && !unknown.verified && !unknown.phase);
    chain[0] ^= 1;
    trace.remove(td);
    n = trace.begin(ir);
    send(2, 18, 0x01018000);
    assert(!trace.finish(n).phase);
    trace.add(td, sizeof(chain) - 1, chain);
    assert(!trace.identify(td));
    assert(!trace.trb(td + 32) && !trace.trb(td - 16) && !trace.trb(td + 1));
    assert(!trace.trb(UINT64_MAX - 15));
    trace.remove(td);
    trace.add(td, sizeof(chain), chain);
    n = trace.begin(ir);
    send(1, 8);
    ir[14] += 16;
    event[4] = uint32_t(td) + 32;
    event[5] = td >> 32;
    event[6] = 0x01000000;
    event[7] = 0x01018001;
    trace.observe(1, ir + 8);
    auto first = trace.finish(n);
    assert(first.events == 2 && first.verified == 2 && first.phase == 1 && first.status == 0x04000008);
    trace.remove(ring);
    n = trace.begin(ir);
    trace.observe(1, ir + 8);
    auto absent = trace.finish(n);
    assert(!absent.events && !absent.readable && absent.irqMask == 2);
    for (unsigned i = n + 1; i <= trace.limit; ++i) {
        assert(trace.begin(ir) == i);
        assert(trace.finish(i).number == i);
    }
    assert(!trace.begin(ir));
}

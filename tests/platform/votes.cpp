// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The clock votes that the SAM's UART, Bluetooth and touch share: in every order
// of starting and ending, whoever still runs keeps its clocks, bits of others
// are left alone, and the firmware's word is back at the end.
#include "../../platform/ClockVotes.h"
#include <cassert>
#include <initializer_list>
#include <cstdio>
using surface6::ClockVotes;

struct Page {
    uint32_t w[32]{};
    unsigned writes = 0;
    uint32_t get(unsigned at) { return w[at/4]; }
    void set(unsigned at, uint32_t v) { w[at/4] = v; ++writes; }
};
static constexpr unsigned N = ClockVotes::Owners;

// What drivers did until rc27: each put back the word it had read.
struct Alone {
    uint32_t saved = 0;
    void take(Page &p, uint32_t bits) { saved = p.get(0x18); p.set(0x18, saved | bits); }
    void drop(Page &p, uint32_t bits) { p.set(0x18, (p.get(0x18) & ~bits) | (saved & bits)); }
};

int main()
{
    unsigned runs = 0;
    // 0x1800: two of the shared bits are the firmware's own, as on the Surface.
    for (uint32_t firmware : {0u, 0x100000u, 0x1800u, 0x7800u, 0x3c20f800u, 0xfffffffeu})
        for (unsigned path = 0; path < 4096; ++path) {
            Page p;
            p.w[0x18/4] = firmware;
            p.w[0x20/4] = 0x800000;
            p.w[0x40/4] = firmware & 1;
            ClockVotes v;
            unsigned on = 0;
            uint32_t foreign = 0;
            for (unsigned step = 0, code = path; step < 6; ++step, code >>= 2) {
                const unsigned o = code & 3;
                if (o == N) { foreign ^= 0x40000000; p.w[0x18/4] ^= 0x40000000; continue; }  // someone else's bit
                if (on & (1u << o)) v.drop(p, o);
                else assert(v.take(p, o));
                on ^= 1u << o;
                uint32_t want = firmware ^ foreign, extra = 0;
                for (unsigned k = 0; k < N; ++k) if (on & (1u << k)) { want |= ClockVotes::wants[k][1]; extra |= ClockVotes::wants[k][2]; }
                assert(p.w[0x18/4] == want && p.w[0x20/4] == (0x800000 | extra));
                assert(p.w[0x40/4] == ((firmware & 1) | ((on & 3) != 0)));
            }
            for (unsigned o = 0; o < N; ++o) v.drop(p, o);
            assert(p.w[0x18/4] == (firmware ^ foreign) && p.w[0x20/4] == 0x800000 && p.w[0x40/4] == (firmware & 1));
            ++runs;
        }
    // A dead bus: nothing written, nothing held.
    for (unsigned bad = 0; bad < ClockVotes::words; ++bad) {
        Page p;
        ClockVotes v;
        p.w[ClockVotes::offset[bad]/4] = UINT32_MAX;
        assert(!v.take(p, ClockVotes::Bluetooth) && !p.writes && !v.held[ClockVotes::Bluetooth]);
        v.drop(p, ClockVotes::Bluetooth);
        assert(!p.writes);
    }
    {
        Page p;
        ClockVotes v;
        assert(v.take(p, ClockVotes::Touch) && !v.take(p, ClockVotes::Touch) && !v.take(p, N));
    }
    // The fault this ends: Bluetooth starts, touch starts, Bluetooth ends.
    {
        Page p;
        Alone bluetooth, touch;
        bluetooth.take(p, 0x207800);
        touch.take(p, 0xf800);
        bluetooth.drop(p, 0x207800);
        assert((p.get(0x18) & 0xf800) == 0x8000);       // touch has lost QUP1's core clocks
        Page q;
        ClockVotes v;
        assert(v.take(q, ClockVotes::Bluetooth) && v.take(q, ClockVotes::Touch));
        v.drop(q, ClockVotes::Bluetooth);
        assert((q.get(0x18) & 0xf800) == 0xf800);
    }
    printf("PASS shared clock votes, %u orders\n", runs);
}

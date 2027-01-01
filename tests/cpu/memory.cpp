// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// drivers/cpu/MemoryVote.h: the words that the power processor gets, and that it gets none if its table of names is another one.
#undef NDEBUG
#include "../../drivers/cpu/MemoryVote.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>
using V = surface6::MemoryVote;
using P = surface6::MemoryPace;

struct Board {
    enum Place { Rsc };
    uint32_t r[0x4000] = {};
    unsigned asked = 0, address[4] = {}, data[4] = {}, count = 0;
    bool held = false, deaf = false;
    Board() { r[0] = 3u << 16; }
    void alone(bool on) { assert(on != held); held = on; }
    void pause(unsigned) {}
    uint32_t get(Place, unsigned at) { return r[at / 4]; }
    void set(Place, unsigned at, uint32_t v)
    {
        assert(held && at >= 0xd00);
        const unsigned box = 0xd00 + 672;
        r[at / 4] = v;
        if (at == 0xd00 + 8) r[(0xd00 + 4) / 4] &= ~v;
        if (at == box + 0x24 && v >> 24 & 1) {
            ++asked;
            for (count = 0; count < 4 && r[(box + 0x2c) / 4] >> count & 1; ++count) { address[count] = r[(box + 0x38 + 24 * count) / 4]; data[count] = r[(box + 0x3c + 24 * count) / 4]; }
            if (!deaf) r[(0xd00 + 4) / 4] |= 2;
        }
    }
};
static void put(std::vector<uint8_t> &d, size_t at, uint64_t v, unsigned n) { for (unsigned i = 0; i < n; ++i) d[at + i] = uint8_t(v >> 8 * i); }
// Two switches as the power processor's table has them: unit, width, group.
static std::vector<uint8_t> table(unsigned unit, unsigned width, unsigned kind = 5, const char *second = "MC0")
{
    std::vector<uint8_t> d(V::databaseBytes);
    put(d, 4, 0x0c0330db, 4);
    put(d, 8, kind, 2); put(d, 10, 0, 2); put(d, 12, 48, 2); put(d, 14, 2, 2);
    const char *names[2] = {"SH0", second};
    for (unsigned i = 0; i < 2; ++i) {
        memcpy(&d[144 + 24 * i], names[i], strlen(names[i]));
        put(d, 144 + 24 * i + 16, kind << 16 | 4 * i, 4); put(d, 144 + 24 * i + 20, 8, 2); put(d, 144 + 24 * i + 22, 8 * i, 2);
        put(d, 192 + 8 * i, unit, 4); put(d, 196 + 8 * i, width, 2); put(d, 198 + 8 * i, i, 1);
    }
    return d;
}

int main()
{
    Board b;
    V v;
    assert(!v.ask(b, 3, 3) && !b.asked);
    assert(v.find(table(1000000, 4).data()) && v.address[0] == 0x50000 && v.address[1] == 0x50004);
    // As the GPU's (tests/gpu/trial.cpp): 1000000 to a unit and 4 wide, SH0 over 16 bytes and MC0 over 4.
    for (unsigned c = 0; c < V::places; ++c) for (unsigned m = 0; m < V::places; ++m) {
        const unsigned before = b.asked;
        assert(v.ask(b, c, m) && v.ask(b, c, m) && b.asked == before + 1 && !b.held && b.count == 2);
        assert(b.address[0] == 0x50000 && b.data[0] == (0x60000000u | V::kbps[c] / 4 / 1000) && b.address[1] == 0x50004 && b.data[1] == (0x60000000u | (V::kbps[m] / 1000 > 0x3fff ? 0x3fff : V::kbps[m] / 1000)));
    }
    assert(!v.ask(b, V::places, 0) && !v.ask(b, 0, V::places) && v.at[0] == V::places - 1);
    for (unsigned i = 1; i < V::places; ++i) assert(V::kbps[i] > V::kbps[i - 1]);
    // Never more than the word has room for, never nothing.
    // The cache's switch on the Surface (measured, 27.3-0.7.5): 9500000 to a unit, 128 wide.
    { V x; assert(x.find(table(9500000, 128).data()) && x.word(V::Cache, 6) == (0x60000000 | 9216)); }
    { V x; assert(x.find(table(70000, 64).data()) && x.word(V::Memory, 11) == 0x60003fff); V y; assert(y.find(table(4000000000u, 4).data()) && y.word(V::Cache, 0) == 0x60000001); }
    // It does not answer: not taken for done, and asked again.
    { Board d; d.deaf = true; assert(!v.ask(d, 1, 1) && v.at[0] == V::places - 1 && !d.held); }
    // Another table: nothing is asked for.
    for (auto &d : {table(1000000, 2000), table(1000000, 4, 4), table(1000000, 4, 5, "MC1"), table(1000000, 0), table(0, 4), table(40000, 4), std::vector<uint8_t>(V::databaseBytes)}) {
        V x; Board none; assert(!x.find(d.data()) && !x.ask(none, 5, 5) && !none.asked);
    }
    for (int n : {0, 1, 101, 1212, 506}) assert(V::may(n));
    for (int n : {-1, 2, 99, 100, 113, 1300, 1213, -101, 2000000000}) assert(!V::may(n));

    // Up at once, down after a while.
    P p;
    assert(p.next(0, 1000) == P::rest && p.next(P::much - 1, 1008) == P::rest && p.next(P::much, 1016) == P::most);
    for (unsigned t = 1024; t < 1016 + P::holdMs; t += 8) assert(p.next(0, t) == P::most);
    assert(p.next(0, 1016 + P::holdMs) == P::rest && p.next(4032, 2000) == P::most && p.next(4032, 2290) == P::most && p.next(0, 2580) == P::most && p.next(0, 2590) == P::rest);
    // The clock goes around after 49 days.
    { P q; assert(q.next(4000, 0xffffff00) == P::most && q.next(0, 0x10) == P::most && q.next(0, 0x40) == P::rest); }
    assert(P::rest < P::most && P::most < V::places);
    puts("PASS MemoryVote.h: the memory's and the cache's points as Linux asks for them, and nothing without the right table");
}

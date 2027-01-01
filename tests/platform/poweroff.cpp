// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// platform/handoff/PowerOff.h: the loader's page tables, walked here as the processor does it.
#undef NDEBUG
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
#include "../../platform/handoff/PowerOff.h"

static constexpr uint64_t self = 0x8f0000000ULL, fn = 0x9f1234560ULL;
struct Area {
    std::vector<uint64_t> w = std::vector<uint64_t>(X2_OFF_PAGES * 512 + 512, 0xa5a5a5a5a5a5a5a5ULL);
    void *at() { return w.data(); }
    X2OffRecord &r() { return *reinterpret_cast<X2OffRecord *>(w.data()); }
    bool whole() const { for (unsigned i = X2_OFF_PAGES * 512; i < w.size(); ++i) if (w[i] != 0xa5a5a5a5a5a5a5a5ULL) return false; return true; }
    // The entry that serves VA, 0 if there is none.
    uint64_t walk(uint64_t va, uint64_t &pa) const
    {
        uint64_t table = reinterpret_cast<const X2OffRecord *>(w.data())->root;
        for (int shift = 39; ; shift -= 9) {
            assert(table > self && table < self + X2_OFF_PAGES * 4096 && !(table & 4095));
            const uint64_t e = w[(table - self) / 8 + (va >> shift & 511)];
            if (!(e & 1)) return 0;
            if (shift == 12 || !(e & 2)) {
                assert(shift == 12 ? (e & 2) : shift == 21);
                const uint64_t mask = (1ULL << shift) - 1;
                pa = (e & 0xfffffffff000ULL & ~mask) | (va & mask);
                return e;
            }
            table = e & 0xfffffffff000ULL;
        }
    }
};

int main()
{
    struct Region { uint64_t at, pages; int device; };
    // Like a firmware's: code and data of a few pages, one across a block, one of many blocks, registers, and the record itself.
    const std::vector<Region> regions = {{0x9f1234000, 7, 0}, {0x9f13ff000, 3, 0}, {0x81c60000, 0x200, 0}, {0x880000000, 0x1000 + 5, 0}, {0x0c400000, 0x900, 1},
                                         {0xffffffff0000, 16, 1}, {self, 1, 0}};
    Area a;
    assert(X2OffBegin(a.at(), self, fn));
    for (auto &r : regions) assert(X2OffMap(a.at(), r.at, r.pages, r.device));
    assert(!X2OffValid(&a.r(), self));
    X2OffSeal(a.at());
    assert(X2OffValid(&a.r(), self) && !X2OffValid(&a.r(), self + 4096) && a.r().regions == regions.size() && a.r().used < 32 && a.whole());
    for (auto &r : regions) {
        for (uint64_t i = 0; i < r.pages; ++i) {
            uint64_t pa = 0;
            const uint64_t va = r.at + i * 4096 + 0x7c8, e = a.walk(va, pa);
            assert(pa == va && (e >> 10 & 1) && !(e & 3 << 6));               // itself; accessed; the kernel's alone, for writing
            assert((e >> 2 & 7) == (r.device ? 3 : 0) && (e >> 53 & 1) == uint64_t(r.device) && (e >> 54 & 1) && (e >> 8 & 3) == (r.device ? 0 : 3));
        }
        uint64_t pa;
        if (r.at) assert(!a.walk(r.at - 1, pa) || r.at == 0x9f13ff000);
        if (r.at + r.pages * 4096 < X2_OFF_LIMIT) assert(!a.walk(r.at + r.pages * 4096, pa));
    }
    // Any change of what counts is seen, and a record is good for one start only.
    for (unsigned i = 0; i < 40; ++i) {
        reinterpret_cast<uint8_t *>(a.at())[i] ^= 1;
        assert(!X2OffValid(&a.r(), self));
        reinterpret_cast<uint8_t *>(a.at())[i] ^= 1;
    }
    a.r().stage = X2OffHooked;
    assert(!X2OffValid(&a.r(), self));
    // What does not fit is refused, and nothing is written behind the pages.
    for (Region r : {Region{0x1001, 1, 0}, {0x1000, 0, 0}, {X2_OFF_LIMIT, 1, 0}, {X2_OFF_LIMIT - 4096, 2, 0}, {0x1000, ~0ULL, 0}, {0x9f1235000, 1, 0}, {0x880200000, 1, 0}})
        assert(!X2OffMap(a.at(), r.at, r.pages, r.device));
    assert(!X2OffBegin(a.at(), 0, fn) && !X2OffBegin(a.at(), self + 8, fn) && !X2OffBegin(a.at(), self, 0) && !X2OffBegin(a.at(), self, fn + 2) && !X2OffBegin(a.at(), X2_OFF_LIMIT, fn));
    assert(X2OffBegin(a.at(), self, fn) && !a.r().regions);
    unsigned made = 0;
    while (X2OffMap(a.at(), 0x1000000000ULL + made * 0x40000000ULL, 1, 0)) ++made;
    assert(made == (X2_OFF_PAGES - 2 - 1) / 2 && a.whole() && a.r().used == X2_OFF_PAGES);
    puts("PASS the way back to the firmware: every page at its own address, whole or not at all");
}

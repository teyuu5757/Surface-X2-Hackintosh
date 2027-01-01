// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// AppsStream.h: memory in scattered pages, as a program's pictures lie (27.3-0.1.12), is found by the device at one run of addresses; and the
// audio processor's shares of the system cache (CacheShare.h).
#include "../../platform/smmu/AppsStream.h"
#include "../../drivers/audio/CacheShare.h"
#include <assert.h>
#include <map>
#include <stdio.h>
#include <stdlib.h>
#include <vector>
struct Io { uint32_t get(unsigned) { return 0; } void set(unsigned, uint32_t) {} void pause(unsigned) {} void barrier() {} };
struct Fake {
    enum Place { Cache_, All };
    static constexpr Place Cache = Cache_, CacheAll = All;
    std::map<uint32_t, uint32_t> r;
    unsigned writes = 0;
    uint32_t get(Place, uint32_t at) { return r[at]; }
    void set(Place p, uint32_t at, uint32_t v) { assert(p == All); ++writes; r[at] = v; }
};
int main()
{
    using Stream = surface6::AppsStream<Io>;
    constexpr uint64_t tablesAt = 0x900000000ULL, page = 4096, from = 0x20000000;
    srand(3);
    for (unsigned round = 0; round < 20; ++round) {
        // 43 MB for three pictures: single pages, short runs, and sometimes 2 MB that lie well.
        const unsigned pages = 3 * 14336000 / 4096;
        std::vector<uint64_t> where;
        uint64_t next = 0x8c0200000ULL;
        while (where.size() < pages) {
            const unsigned kind = unsigned(rand()) % 3;
            const unsigned run = kind == 0 ? 1 : kind == 1 ? 1 + unsigned(rand()) % 40 : 512;
            next += (1 + unsigned(rand()) % 9) * page;
            if (kind == 2 && round % 2) next = (next + 0x1fffff) & ~0x1fffffULL;
            for (unsigned i = 0; i < run && where.size() < pages; ++i, next += page) where.push_back(next);
        }
        std::vector<uint64_t> tables(48 * 512);
        Io io;
        Stream s{io, tables.data(), tablesAt, 48};
        assert(!s.gather(from, pages * page, Stream::Plain, [&](uint64_t at, uint64_t &run) {
            const size_t i = at / page;
            size_t n = 1;
            while (i + n < where.size() && where[i + n] == where[i] + n * page) ++n;
            run = n * page - at % page;
            return where[i] + at % page;
        }));
        // As the SMMU would go: two levels and a page, or a block of 2 MB.
        for (unsigned i = 0; i < pages; ++i) {
            const uint64_t at = from + i * page;
            const uint64_t one = tables[at >> 30];
            assert((one & 3) == 3);
            const uint64_t two = tables[((one & 0xfffffff000ULL) - tablesAt) / 8 + (at >> 21 & 511)];
            uint64_t found;
            if ((two & 3) == 1) found = (two & 0xffffe00000ULL) + (at & 0x1fffff);
            else { assert((two & 3) == 3); const uint64_t three = tables[((two & 0xfffffff000ULL) - tablesAt) / 8 + (at >> 12 & 511)]; assert((three & 3) == 3 && (three >> 2 & 7) == Stream::Plain); found = three & 0xfffffff000ULL; }
            assert(found == where[i]);
        }
        assert(s.gather(from, page, Stream::Plain, [](uint64_t, uint64_t &run) { run = page; return 0x8c0200000ULL; }) != Stream::Fine);     // there is something already
        assert(s.gather(from + pages * page, page, Stream::Plain, [](uint64_t, uint64_t &run) { run = 100; return 0x8c0200000ULL; }) == Stream::Range);
    }
    // The values that Linux's rules give for twelve banks; a share that is there already stays; nothing at all on another cache.
    Fake c;
    c.r[0x64000] = 0x06000000; c.r[0x6400c] = 12u << 28; c.r[0x42080] = ~0u; c.r[0x41000 + 64 * 22 + 0x14] = 77;
    surface8::CacheShare<Fake> share;
    assert(share.run(c) && share.banks == 12);
    assert(c.r[0x41300] == 0x7ff && c.r[0x41308] == 0 && c.r[0x41310] == 0x7100 && c.r[0x41314] == 5632 * 1024 / 12 / 64);
    assert(c.r[0x41180] == 0 && c.r[0x41188] == 0xfff && c.r[0x41190] == 0x1100 && c.r[0x41194] == 1024 * 1024 / 12 / 64);
    assert(c.r[0x41000 + 64 * 22 + 0x14] == 77 && c.r[0x42080] == ~(1u << 12 | 1u << 6) && c.r[0x42040] == (1u << 12 | 1u << 6));
    Fake other;
    other.r[0x64000] = 0x05000000; other.r[0x6400c] = 8u << 28;
    assert(!share.run(other) && !other.writes);
    printf("PASS\n");
}

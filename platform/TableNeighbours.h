// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-1.0.9. What lies in the same 16 KB as the tables and queues of the SMMUs. Our drivers look at these, and with pages of 16 KB in the processor
// (kernel/patches/surface-desktop/0038, not used on the Surface yet) the neighbours would get a place as well: the processor could read ahead into memory that belongs to
// somebody else. This only counts, by MoreMemory's look at the start, and tells the journal. No address leaves it.
#pragma once
#include "handoff/WifiRam.h"

namespace surface6 {
// Pieces of other processors and of the secure world: Linux's glymur.dtsi, reserved-memory, which mahua.dtsi leaves as it is (read, not checked on the Surface).
struct OthersPiece { unsigned first, bytes; };
static constexpr OthersPiece othersPieces[] = {
    {0x81400000, 0x100000}, {0x81c60000, 0x20000}, {0x81e00000, 0x200000}, {0x86e10000, 0x360000}, {0x87170000, 0xbc0000}, {0x87d30000, 0x20000}, {0x87d50000, 0x20000},
    {0x87e00000, 0xc00000}, {0x88a00000, 0x400000}, {0x88e00000, 0x400000}, {0x89200000, 0x20000}, {0x89700000, 0x700000}, {0x89e00000, 0x3a00000}, {0x8d800000, 0x80000},
    {0x8d900000, 0x4000000}, {0x91900000, 0x80000}, {0x919fe000, 0x2000}, {0x91a00000, 0x800000}, {0x92200000, 0x700000}, {0x92900000, 0xc00000}, {0xffe00000, 0x200000}};

struct TableNeighbours {
    // Where the tables are, and who looks at them besides MoreMemory:
    enum Place : unsigned {
        Apps,           // tables of the application processors' SMMU: the display driver
        Ports,          // tables of the SMMU of the PCI Express ports: Wi-Fi
        Queues,         // its queues: the disk writes commands, Wi-Fi does and reads the events
        Directory,      // its directory of devices: the disk and Wi-Fi, one word each
        Devices,        // the entries of the devices: the disk and Wi-Fi
        Contexts,       // and what these name: Wi-Fi
        Places
    };
    // What a neighbour is, in the firmware's map. The first two are harmless, of the others nobody can say so.
    enum Kind : unsigned {
        Free,           // free, or a program of the start: macOS takes these pages
        Data,           // the firmware's data of the start, which its own tables let anybody read
        Same,           // of another kind, but in one part of the map with the table beside it
        Runtime,        // the firmware's services
        Reserved,       // reserved: this does not say for whom
        Acpi,
        NoEntry,        // the map does not know it
        Others,         // in one of the pieces above, whatever the map says
        Kinds
    };
    struct Count { unsigned blocks = 0, clean = 0, of[Kinds]{}; } count[Places];
    static constexpr unsigned most = 4096;
    struct Entry { uint64_t at : 52, place : 12; } entry[most];          // pages of 4 KB with a table
    unsigned used = 0, more = 0;                                         // MORE: had no room

    void begin() { used = more = 0; }
    void add(Place place, uint64_t at, uint64_t bytes)
    {
        for (uint64_t p = at >> 12; p <= (at + bytes - 1) >> 12; ++p) {
            bool there = false;
            for (unsigned i = used; i-- && !there;) there = entry[i].at == p && entry[i].place == place;     // from the end: most come several times in a row
            if (there) continue;
            if (used == most) { ++more; continue; }
            entry[used].at = p;
            entry[used++].place = place;
        }
    }
    static Kind kindOf(const M6Ram *ram, uint64_t at, uint64_t table)
    {
        for (const auto &p : othersPieces) if (at < uint64_t(p.first) + p.bytes && at + 4096 > p.first) return Others;
        const M6RamRun *run = M6FindRun(ram->finalMap, ram->finalCount, at);
        if (!run || run->kind == M6Other) return NoEntry;
        if (run->kind == 7 || run->kind == 1 || run->kind == 3) return Free;
        if (!M6Cover(ram, at, 4096, 0, 0).reason) return Data;
        if (M6Inside(table, 4096, run->base, run->bytes)) return Same;
        return run->kind == 5 || run->kind == 6 || run->kind == M6Runtime ? Runtime : run->kind == 9 || run->kind == 10 ? Acpi : Reserved;
    }
    void sum(const M6Ram *ram)
    {
        for (auto &c : count) c = {};
        for (unsigned i = 0; i < used; ++i) {
            const uint64_t block = entry[i].at >> 2;
            unsigned own = 0;
            bool first = true;
            for (unsigned k = 0; k < used; ++k) {
                if (entry[k].at >> 2 != block) continue;
                own |= 1u << (entry[k].at & 3);
                first &= k >= i || entry[k].place != entry[i].place;
            }
            if (!first) continue;
            Count &c = count[entry[i].place];
            ++c.blocks;
            bool clean = true;
            for (unsigned k = 0; k < 4; ++k) {
                if (own >> k & 1) continue;
                const Kind kind = kindOf(ram, (block << 2 | k) << 12, uint64_t(entry[i].at) << 12);
                ++c.of[kind];
                clean &= kind == Free || kind == Data;
            }
            c.clean += clean;
        }
    }
    // "apps=12/14:f3,d37,o0,r0,s6,a0,n0,x0": 12 of 14 blocks are clean; then the neighbours in pages of 4 KB, in the order of Kind.
    int print(char *text, unsigned room) const
    {
        static const char *const names[Places] = {"apps", "ports", "queues", "directory", "devices", "contexts"};
        int n = snprintf(text, room, "more=%u", more);
        for (unsigned p = 0; p < Places && n > 0 && unsigned(n) < room; ++p) {
            const Count &c = count[p];
            n += snprintf(text + n, room - unsigned(n), " %s=%u/%u:f%u,d%u,o%u,r%u,s%u,a%u,n%u,x%u", names[p], c.clean, c.blocks, c.of[Free], c.of[Data], c.of[Same], c.of[Runtime],
                          c.of[Reserved], c.of[Acpi], c.of[NoEntry], c.of[Others]);
        }
        return n;
    }
};
static_assert(__is_trivially_copyable(TableNeighbours) && __is_trivially_destructible(TableNeighbours));      // made of zeros in MoreBoard.h
} // namespace surface6

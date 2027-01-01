// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-1.0.15. Where MoreMemory.h looks at the SMMUs' tables, up to four at a time. Most are the firmware's, and get a place for exactly their pieces of 4 KB
// (handoff/ExactWindow.h). Some are our drivers' own by the time of the second look: the internal disk has its branch of the stream table in macOS's memory (NvmeStream.h).
// The kernel refuses an exact window onto memory of its own, and there is no stranger beside it, so these get an ordinary place.
// 27.3-1.0.14 asked for an exact window there, too. The look ended at the disk's first device, 0x50100, and macOS had 465 MB less.
//
// A header of its own so that tests/platform/memory.cpp runs these very lines, with what the kernel refuses.
#pragma once
#include "MoreMemory.h"
#include "handoff/ExactWindow.h"

namespace surface6 {
// OWN: open(at, bytes) whole pages of macOS's own memory to be read, or null; close().
template<class Own> struct TableViews {
    // Why there is no place: the kind in the map and the reason of M6Cover (<< 8), or one of these. -1: nothing was refused.
    enum Lost : uint32_t { NoWindow = 0x10000, NoOwn = 0x20000, NoSlot = 0x30000 };
    const M6Ram *ram;
    uint64_t window, windowEnd;                             // macOS's own memory
    uint32_t lost = ~0u;
    struct View { ExactWindow exact; Own own; const volatile uint64_t *data = nullptr; uint64_t at = 0; unsigned bytes = 0; } views[4];

    TableViews(const M6Ram *map, uint64_t from, uint64_t to) : ram(map), window(from), windowEnd(to) {}
    // The processor reads ahead wherever there is a cacheable place, so only memory that the firmware's own tables let it read gets one.
    const volatile uint64_t *view(uint64_t at, unsigned bytes, unsigned slot)
    {
        if (slot >= 4) { lost = NoSlot; return nullptr; }
        View &v = views[slot];
        if (v.data && v.at == at && v.bytes == bytes) return v.data;
        v.exact.close();
        v.own.close();
        v.at = at;
        v.bytes = bytes;
        v.data = nullptr;
        if (at >= window && at + bytes <= windowEnd) {
            if (!(v.data = v.own.open(at, bytes))) lost = NoOwn;
            return v.data;
        }
        const M6Access may = M6Cover(ram, at, bytes, 0, 0);
        if (!MoreMemory<TableViews>::readable(ram, at, bytes)) {
            const M6RamRun *run = M6FindRun(ram->finalMap, ram->finalCount, at);
            lost = run ? run->kind | may.reason << 8 : unsigned(M6Other);
            return nullptr;
        }
        if (!(v.data = v.exact.open(at, bytes, false, may.nc))) lost = NoWindow;
        return v.data;
    }
    void close() { for (auto &v : views) { v.exact.close(); v.own.close(); v.data = nullptr; } }
};
} // namespace surface6

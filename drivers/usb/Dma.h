// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
#pragma once
// One URS0 domain. 32 MiB IOVA aperture, zero valid mappings at startup.
// The caller serializes operations. No identity map or global invalidation.
#include <stdint.h>

struct M5Domain {
    static constexpr unsigned pages = 8192;
    static constexpr unsigned tables = pages / 512 + 2;
    static constexpr uint64_t start = 1ull << 30;
    static constexpr uint64_t end = start + pages * 4096;
    static constexpr uint64_t paMask = (1ull << 40) - 4096;
    uint64_t *pt;
    uint64_t tablePA, first, limit;
    bool (*beside)(uint64_t pa) = nullptr;      // 27.3-1.0.1: whether a page beside that memory has become macOS's (platform/MoreMemory.h)
    struct Extent {
        uint32_t bytes;
        uint16_t skip, count;
    } runs[pages];

    // The memory that macOS has, as the loader gives it: 12 GiB, and nearly 13 since 27.3-0.8.1. Until 27.3-0.9.24 this asked for 12 GiB to the byte,
    // here and in StorageMapper.inc. Nobody had changed it with the window, and no USB controller started any more, without a word of it anywhere.
    // tests/usb compares it with what installer/desktop.py really asks for.
    static bool window(uint64_t ram, uint64_t size)
    {
        return ram && !(ram % 4096) && ram < (1ull << 36) && size >= (4ull << 30) && !(size % (1ull << 20)) && size <= (1ull << 36) - ram;
    }

    bool init(uint64_t *base, uint64_t pa, uint64_t ram, uint64_t size)
    {
        if (!base || pa % 4096 || !window(ram, size) ||
            pa < ram || pa > ram + size - tables * 4096) return false;
        first = ram;
        limit = ram + size;
        tablePA = pa;
        pt = base;
        for (unsigned i=0; i<tables*512; ++i) pt[i]=0;
        for (unsigned i=0; i<pages; ++i) runs[i]={};
        pt[1] = (pa + 4096) | 3;  // 36-bit input starts at L1
        for (unsigned i=0; i<tables-2; ++i) pt[512+i] = (pa + (i+2)*4096) | 3;
        return true;
    }

    bool allowed(uint64_t pa) const
    {
        if ((pa & 4095) || (pa >= tablePA && pa < tablePA + tables*4096)) return false;
        return (pa >= first && pa < limit) || (pa && beside && beside(pa));
    }

    uint64_t translate(uint64_t iova) const
    {
        if (iova < start || iova >= end) return 0;
        unsigned i = (iova-start)>>12;
        uint64_t pte = pt[1024+i];
        return (pte & 1) ? ((pte & paMask) | (iova & 4095)) : 0;
    }

    // The page source must describe the actual prepared DMA transfer. Roll
    // back every leaf if a later page lies outside the owned RAM window.
    template<class Page>
    uint64_t map(unsigned skip, uint64_t len, uint64_t align, unsigned bits, bool write, Page page)
    {
        if (skip>=4096 || !len || len>end-start-skip || (align & (align-1)) ||
            align>end-start || (align && (skip & (align-1))) || (bits && bits<31)) return 0;
        unsigned count = (skip + len + 4095)>>12, i=0;
        for (; i <= pages-count; ++i) {
            if (align && ((start+(i<<12)) & (align-1))) continue;
            unsigned j=0;
            while (j<count && !pt[1024+i+j]) ++j;
            if (j==count) break;
            i+=j;
        }
        if (i>pages-count) return 0;
        for (unsigned j=0; j<count; ++j) {
            uint64_t pa = page(j);
            if (!allowed(pa)) {
                while (j) pt[1024+i+--j] = 0;
                return 0;
            }
            // 4 KiB, normal WB, inner-shareable, AF, nG, XN, no execute.
            pt[1024+i+j] = pa | 0x0060000000000f43ull | (write ? 0 : 128);
        }
        runs[i] = {static_cast<uint32_t>(len), static_cast<uint16_t>(skip), static_cast<uint16_t>(count)};
        return start + (i<<12) + skip;
    }

    bool unmap(uint64_t a, uint64_t len)
    {
        if (a<start || a>=end) return false;
        unsigned i = (a-start)>>12;
        Extent &r = runs[i];
        if (!r.count || r.skip!=(a&4095) || r.bytes!=len) return false;
        for (unsigned j=0; j<r.count; ++j) pt[1024+i+j] = 0;
        r = {};
        return true;
    }
};

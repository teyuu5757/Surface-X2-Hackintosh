// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.1.4. A table of its own for what the internal disk may reach in the memory: one small buffer, page by page.
//
// Measured with 27.3-0.1.3: the firmware leaves one entry in the SMMU for everything on PCIe. Its table is in memory nobody may read, and
// its word 2 (0x064a2558...) has the bit S2S: an access that is not allowed is held until somebody resumes it, and nobody does. The first
// access of the disk ended with a reset of the machine. So the disk gets an entry of its own, as the Wi-Fi card has (WifiPrivate.h), and in
// that one S2S is off: what is not allowed is refused, and the disk is told so.
//
// The change itself is M6Smmu::transition() of drivers/wifi/WifiSmmu.h, which has done it for the card in every start since r11: a copy of
// the branch of the stream table, one word of its directory exchanged, each step followed by the invalidations. The queue for these commands
// is one for both drivers: whoever calls SET holds the turn (platform/Shared.h, SmmuTurn). Which of the two comes first does not matter.
//
// Arm IHI 0070 G.a 5.1, 5.2, 4.3 and 4.4, and the Arm ARM's stage 2 descriptors for pages of 4 KiB.
#pragma once
#include "../wifi/WifiSmmu.h"

namespace surface6 {
// IO, beside what NvmeDisk.h asks for: tables (BYTES for the SMMU alone, at the address TABLESAT, a multiple of 16 KiB), clean(p, n),
// quiet() (the disk may not and does not reach the memory), command(at, n) (memory of the firmware's that may be written, or null),
// ours(at) (the Wi-Fi card's branch of the table, if it has one already).
template<class IO> struct NvmeStream {
    enum Why : unsigned { Fine, Registers, Layout, Unreadable, Entry, Alignment, Tag, Closed, Command, Readback };
    static constexpr unsigned page = 4096, leaf = 16384, bytes = 36864, rootAt = 16384, middleAt = 24576, lastAt = 28672, moreAt = 32768, block = 2u << 20;
    static constexpr uint64_t normal = 0x00400000000007fcULL;       // not to be executed, accessed, shared, read and write, normal memory
    static constexpr uint64_t held = 1ULL << 57;                    // S2S
    // The Wi-Fi driver takes the highest free number of 0xffdf to 0xfffe.
    static constexpr unsigned highestTag = 0xffde, tags = 32;
    // A disk behind a tunnel (drivers/usb4) takes the 32 below those: it comes after the other two, and cannot see which of them they took.
    static constexpr unsigned visitorsTag = highestTag - tags;
    unsigned top = highestTag;

    IO &io;
    explicit NvmeStream(IO &board) : io(board) {}
    M6Smmu domain{};
    unsigned why = 0, kind = 0, tag = 0, branches = 0;

    unsigned set(unsigned who, unsigned pages) { return why = change(who, pages); }
    // 27.3-0.10.15. Memory that the disk may reach as well, for itself alone (LEND of NvmeDisk.h), in pieces of 2 MiB and within one GiB, for which there is one
    // more table. Only after SET, and only where there was nothing until now: the SMMU does not keep a place that led nowhere, so it has nothing to forget.
    bool lend(uint64_t at, uint64_t size)
    {
        auto *t = static_cast<volatile uint64_t *>(io.tables);
        const uint64_t last = at + size - 1;
        if (why || !tag || !size || at % block || size % block || last >> 40 || at >> 30 != last >> 30) return false;
        const bool same = at >> 30 == io.bufferAt >> 30;
        const unsigned middle = (same ? middleAt : moreAt) / 8, n = unsigned(size / block);
        volatile uint64_t *root = t + rootAt / 8 + (at >> 30), *place = t + middle + (at >> 21 & 511);
        if (!same && *root) return false;
        for (unsigned i = 0; i < n; ++i) if (place[i]) return false;
        for (unsigned i = 0; i < n; ++i) place[i] = (at + uint64_t(i) * block) | normal | 1;
        io.clean(t + middle, page);
        if (!same) { *root = (io.tablesAt + moreAt) | 3; io.clean(root, 8); }
        for (unsigned i = 0; i < n; ++i) if (place[i] != ((at + uint64_t(i) * block) | normal | 1)) return false;
        return *root == ((io.tablesAt + middle * 8) | 3);
    }
    // What the SMMU will find for AT, by the tables as they are in the memory: the output, or 0.
    uint64_t walk(uint64_t at) const
    {
        const auto *t = static_cast<const volatile uint64_t *>(io.tables);
        if (at >> 40 || t[rootAt / 8 + (at >> 30)] != ((io.tablesAt + middleAt) | 3) ||
            t[middleAt / 8 + (at >> 21 & 511)] != ((io.tablesAt + lastAt) | 3)) return 0;
        const uint64_t last = t[lastAt / 8 + (at >> 12 & 511)];
        return (last & ~0x0000fffffffff000ULL) == (normal | 3) ? (last & 0x0000fffffffff000ULL) | (at & 4095) : 0;
    }

private:
    // The SMMU's page as M6Smmu asks for it.
    struct Queue {
        IO &io;
        uint32_t r32(unsigned at) const { return io.get(DiskArea::Smmu, at); }
        uint64_t r64(unsigned at) const { return io.get64(DiskArea::Smmu, at); }
        bool quiet() const { return io.quiet(); }
        void clean(volatile uint64_t *p, unsigned n) const { io.clean(p, n); }
        void submit(unsigned n) const { io.set(DiskArea::Smmu, 0x98, n); }
        void pause() const { io.pause(10); }
    };
    unsigned change(unsigned who, unsigned pages)
    {
        Queue bus{io};
        M6Smmu &d = domain;
        d.sid = who;
        // Stage 2 with pages of 4 KiB and 40 bits, tables in the caches, tags of 16 bits, a stream table of two levels, and refusing possible.
        const unsigned id = bus.r32(0), id5 = bus.r32(20);
        d.cr = bus.r32(0x20);
        if (id == UINT32_MAX || id5 == UINT32_MAX || !(id & 1) || !(id & 8) || !(id & 16) || !(id & 1u << 18) || (id >> 27 & 3) != 1 ||
            (id >> 24 & 3) == 2 || !(id5 & 16) || (id5 & 7) < 2 || d.cr == UINT32_MAX || (d.cr & 9) != 9) return Registers;
        d.config = bus.r32(0x88);
        d.st = bus.r64(0x80);
        d.queue = bus.r64(0x90);
        d.fmt = d.config >> 16 & 3; d.split = d.config >> 6 & 31; d.width = d.config & 63;
        d.qlog = unsigned(d.queue & 31);
        const uint64_t table = d.st & M6Smmu::addrMask & ~63ULL, ring = d.queue & M6Smmu::addrMask & ~31ULL;
        if (d.fmt != 1 || d.split != 8 || d.width < 9 || d.width > 20 || d.qlog < 2 || d.qlog > 8 || !table || !ring ||
            table & ((8u << (d.width - 8)) - 1) || ring & (page - 1) || who >> d.width || who & 255) return Layout;
        d.qmask = (2u << d.qlog) - 1;
        d.prod = bus.r32(0x98) & d.qmask;
        if (!d.idle(bus)) return Registers;

        // The whole directory once: this disk's branch, and which tags are in use.
        const unsigned count = 1u << (d.width - 8);
        uint64_t seen[4]{};
        unsigned taken = 0;
        for (unsigned i = 0; i < count; ++i) {
            const volatile uint64_t *up = io.table(table + i / 512 * page, page, 0);
            if (!up) return Unreadable;
            const uint64_t branch = up[i % 512], at = M6LeafBase(branch);
            if (i == who >> 8) d.origin = branch;
            if (!at || io.ours(at)) continue;           // nothing there; or the card's branch, whose tag is one of the higher ones
            bool known = false;
            for (uint64_t s : seen) known |= s == at;
            if (known) continue;
            if (branches >= 4 || (branch & 31) > 9) return Layout;
            seen[branches++] = at;
            const unsigned entries = 1u << ((branch & 31) - 1);
            const volatile uint64_t *entry = io.table(at, leaf, 1);
            if (!entry) return Unreadable;
            for (unsigned j = 0; j < entries; ++j) {
                const unsigned used = unsigned(entry[8 * j + 2] & 0xffff);
                if ((entry[8 * j] & 1) && (entry[8 * j] & 4) && used <= top && top - used < tags) taken |= 1u << (top - used);
            }
        }
        d.span = unsigned(d.origin & 31);
        const uint64_t shared = M6LeafBase(d.origin);
        if (!shared || d.span != 9 || io.ours(shared)) return Entry;
        if (taken == UINT32_MAX) return Tag;
        tag = top - unsigned(__builtin_ctz(~taken));

        auto *t = static_cast<uint64_t *>(io.tables);
        if (!t || io.tablesAt % leaf || io.tablesAt >> 40 || io.bufferAt % page || (io.bufferAt + pages * page) >> 40 ||
            io.bufferAt >> 21 != (io.bufferAt + pages * page - 1) >> 21) return Alignment;
        // Stays mapped: transition() compares the copy with it.
        const volatile uint64_t *source = io.table(shared, leaf, 2);
        if (!source) return Unreadable;
        kind = unsigned(source[0] & 15);
        for (unsigned i = 0; i < 8; ++i) d.old[i] = source[i];
        // An entry as measured: valid, stage 2 alone, a table of 40 bits from level 1 on, pages of 4 KiB.
        const uint64_t form = d.old[2];
        if ((d.old[0] & 0xffffffffffffffffULL) != 13 || d.old[1] & (3ULL << 28) || (form >> 32 & 63) != 24 || (form >> 38 & 3) != 1 ||
            (form >> 46 & 3) || (form >> 48 & 7) != 2 || !(form >> 51 & 1) || (form >> 52 & 1) || d.old[4] || d.old[5] || d.old[6] || d.old[7])
            return Entry;

        for (unsigned i = 0; i < bytes / 8; ++i) t[i] = 0;
        t[rootAt / 8 + (io.bufferAt >> 30)] = (io.tablesAt + middleAt) | 3;
        t[middleAt / 8 + (io.bufferAt >> 21 & 511)] = (io.tablesAt + lastAt) | 3;
        for (unsigned i = 0; i < pages; ++i) t[lastAt / 8 + (io.bufferAt >> 12 & 511) + i] = (io.bufferAt + i * page) | normal | 3;
        for (unsigned i = 8; i < leaf / 8; ++i) t[i] = source[i];
        for (unsigned i = 1; i < 8; ++i) t[i] = source[i];      // the first word, and with it the entry, stays invalid until the end
        io.clean(t, bytes);
        d.next[0] = d.old[0];
        d.next[1] = d.old[1];
        d.next[2] = (form & ~0xffffULL & ~held) | tag;
        d.next[3] = io.tablesAt + rootAt;
        d.replacement = io.tablesAt | d.span;
        d.managed.source = source;
        d.managed.copy = t;
        d.managed.tag = tag;
        d.entry = const_cast<volatile uint64_t *>(source);      // only read until the directory points to the copy
        d.ring = io.command(ring, page);
        d.parent = io.command(table + (who >> 8) * 8, 8);
        if (!d.ring || !d.parent || *d.parent != d.origin) return Closed;
        if (!d.transition(bus, false)) return Command;
        // As it stands in the memory now, and every page of the buffer, no more.
        if (*d.parent != d.replacement || !d.same(d.next) || !d.idle(bus)) return Readback;
        for (unsigned i = 0; i < pages; ++i) if (walk(io.bufferAt + i * page) != io.bufferAt + i * page) return Readback;
        return walk(io.bufferAt - page) || walk(io.bufferAt + pages * page) ? Readback : Fine;
    }
};
} // namespace surface6

// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.1.9. What a device behind the application processors' SMMU (Arm MMU-500, 0x15000000) may reach: a context bank of its own with a
// stage 1 table of its own, and the entries that send the device's streams there. Under Gunyah, as on Guoguang's Yoga, the hypervisor has done
// that for the audio processor; here nobody has, and a stream that is not known is refused (sCR0.USFCFG, measured).
//
// The registers are written as in drivers/usb/Stream.h (Leo Zhang's X1EUsbXhci, BSD-2-Clause-Patent), which has the USB controller's stream on
// this machine; unlike there, the streams are new, so free entries of the stream table are taken. Arm IHI 0062D.c.
#pragma once
#include <stdint.h>

namespace surface6 {
// IO: get(at), set(at, value), pause(microseconds), barrier(). TABLES: PAGES pages of 4 KiB, zeros, which the processor writes past its caches.
template<class IO> struct AppsStream {
    enum Kind : unsigned { Cached, Plain, Device };         // of the memory, as the attribute's number in MAIR
    enum Why : unsigned { Fine, Registers, NoBank, NoTag, Bank, NoSlot, Overlap, Slot, NoTables, Range, Sync };
    static constexpr unsigned page = 4096, block = 2u << 20, reach = 36, groups = 0x800, routes = 0xc00;
    static constexpr uint32_t control = 0x00250406, id1 = 0x6000006f;
    // 36 bits, pages of 4 KiB, nothing in the upper half, as Stream.h; but the tables past the caches, as they are written.
    static constexpr uint32_t tcr = 0x809c201c, tcr2 = 7u << 15 | 1, mair = 0x000444ff;

    IO &io;
    volatile uint64_t *tables;
    uint64_t at;
    unsigned pages, used = 1, bank = 0, tag = 0, slots[8]{}, streams = 0;

    AppsStream(IO &board, volatile uint64_t *memory, uint64_t where, unsigned count) : io(board), tables(memory), at(where), pages(count) {}

    unsigned base() const { return page * (128 + bank); }
    // AT and TO: whole pages. Blocks of 2 MiB where they fit. Before or after open(); not for something that is mapped already. OWN (27.3-0.3.1): only for
    // the device's privileged accesses. A processor's program needs that: what anybody may write is never fetched as privileged code (Arm ARM, D8.4).
    unsigned map(uint64_t from, uint64_t to, uint64_t bytes, Kind kind, bool write = true, bool own = false)
    {
        if ((from | to | bytes) % page || !bytes || from >> reach || (from + bytes - 1) >> reach || to >> 40) return Range;
        // Accessed, not global; shared as far as the caches go.
        const uint64_t leaf = 0xc00 | (own ? 0 : 0x40) | (write ? 0 : 0x80) | (kind == Cached ? 3u : 2u) << 8 | kind << 2;
        while (bytes) {
            volatile uint64_t *middle = next(tables + (from >> 30));
            if (!middle) return NoTables;
            volatile uint64_t *slot = middle + (from >> 21 & 511);
            uint64_t step = block;
            if (!((from | to) % block) && bytes >= block) {
                if (*slot) return Overlap;
                *slot = to | leaf | 1;
            } else {
                volatile uint64_t *last = next(slot);
                if (!last) return NoTables;
                if (last[from >> 12 & 511]) return Overlap;
                last[from >> 12 & 511] = to | leaf | 3;
                step = page;
            }
            from += step; to += step; bytes -= step;
        }
        io.barrier();
        return bank ? sync() : unsigned(Fine);
    }
    // Memory that is not in one piece: PLACE(offset, run) says where the memory from that offset on lies, and sets for how many bytes.
    template<class Place> unsigned gather(uint64_t from, uint64_t bytes, Kind kind, Place place)
    {
        for (uint64_t at = 0; at < bytes;) {
            uint64_t run = 0;
            const uint64_t to = place(at, run);
            run = (run < bytes - at ? run : bytes - at) & ~uint64_t(page - 1);
            if (!to || !run) return Range;
            if (const unsigned why = map(from + at, to, run, kind)) return why;
            at += run;
        }
        return Fine;
    }
    unsigned open()
    {
        if (bank || !tables || at % page || !pages || io.get(0) != control || io.get(0x24) != id1) return Registers;
        const unsigned banks = id1 & 255, count = io.get(0x20) & 255;
        bool busy[256]{}, tags[256]{};
        tags[0] = true;
        for (unsigned i = 0; i < count; ++i)
            if (io.get(groups + 4 * i) >> 31 && !(io.get(routes + 4 * i) >> 16 & 3)) busy[io.get(routes + 4 * i) & 255] = true;
        for (unsigned b = 0; b < banks; ++b) {
            const uint32_t bar = io.get(0x1000 + 4 * b);
            tags[bar & 255] = true;
            if ((bar >> 16 & 3) == 3) busy[bar >> 8 & 255] = true;      // the second stage of another one
        }
        unsigned found = 0;
        for (unsigned b = banks - 1; b && !found; --b)
            // Never set up: as it is after a reset, and off. The other registers hold chance values then (measured).
            if (!busy[b] && io.get(0x1000 + 4 * b) == 0x20000 && !(io.get(page * (128 + b)) & 1)) found = b;
        if (!found) return NoBank;
        for (tag = 254; tag && tags[tag]; --tag);
        if (!tag) return NoTag;
        bank = found;
        const unsigned b = base();
        const uint64_t root = at | uint64_t(tag) << 48;                 // the same number for the address space
        io.set(b, 0);
        io.set(0x1800 + 4 * bank, 1);                                   // addresses of 64 bits
        io.set(0x1000 + 4 * bank, 0x1f300 | tag);                       // stage 1, no stage 2
        io.set(b + 0x38, mair);
        io.set(b + 0x3c, 0);
        io.set(b + 0x10, tcr2);
        io.set(b + 0x30, tcr);
        io.set(b + 0x20, uint32_t(root));
        io.set(b + 0x24, uint32_t(root >> 32));
        io.set(b + 0x28, 0);
        io.set(b + 0x2c, tag << 16);
        io.set(b + 0x34, 0);
        io.set(b + 0x58, ~0u);
        if (sync()) return Sync;
        io.set(b, 0x27);                                                // on, faults are reported and end the access
        io.barrier();
        if (io.get(0x1000 + 4 * bank) != (0x1f300 | tag) || io.get(b) != 0x27 || io.get(b + 0x20) != uint32_t(root) || io.get(b + 0x24) != uint32_t(root >> 32) ||
            io.get(b + 0x38) != mair || (io.get(b + 0x10) & ~0x60u) != tcr2) return Bank;
        return Fine;
    }
    // Every stream that is STREAM but for the bits of MASK.
    unsigned route(unsigned stream, unsigned mask)
    {
        if (!bank || streams == sizeof(slots) / sizeof(*slots) || (stream | mask) >> 15) return Range;
        const unsigned count = io.get(0x20) & 255;
        unsigned free = ~0u;
        for (unsigned i = 0; i < count; ++i) {
            const uint32_t entry = io.get(groups + 4 * i);
            if (!(entry >> 31)) { if (free == ~0u && i > 15) free = i; continue; }
            if (!((entry ^ stream) & 0x7fff & ~(entry >> 16) & ~mask)) return Overlap;
        }
        if (free == ~0u) return NoSlot;
        const uint32_t entry = 1u << 31 | mask << 16 | (stream & ~mask);
        io.set(routes + 4 * free, bank);
        io.barrier();
        io.set(groups + 4 * free, entry);
        io.barrier();
        if ((io.get(routes + 4 * free) & 0x300ff) != bank || io.get(groups + 4 * free) != entry) {
            io.set(groups + 4 * free, 0);
            return Slot;
        }
        slots[streams++] = free;
        return Fine;
    }
    // Only when the device is quiet.
    void close()
    {
        while (streams) { io.set(groups + 4 * slots[--streams], 0); io.set(routes + 4 * slots[streams], 1u << 17); }
        io.barrier();
        if (bank) {
            (void)sync();
            io.set(base(), 0);
            io.set(base() + 0x20, 0);
            io.set(base() + 0x24, 0);
            io.set(0x1000 + 4 * bank, 0x20000);                         // as after a reset, so that open() finds it again
        }
        io.barrier();
        bank = 0;
    }
    // Faults of the bank: the reason, or 0. FAR gets the address.
    uint32_t fault(uint64_t &far) const
    {
        const uint32_t f = bank ? io.get(base() + 0x58) & 0xc00001fe : 0;
        far = f ? io.get(base() + 0x60) | uint64_t(io.get(base() + 0x64)) << 32 : 0;
        return f;
    }
    void forgive() { if (bank) io.set(base() + 0x58, ~0u); }

private:
    unsigned sync()
    {
        io.set(base() + 0x618, 0);
        io.set(base() + 0x7f0, 0);
        for (unsigned i = 0; i < 1000; ++i) {
            if (!(io.get(base() + 0x7f4) & 1)) return Fine;
            io.pause(1);
        }
        return Sync;
    }
    volatile uint64_t *next(volatile uint64_t *entry)
    {
        if (!*entry) {
            if (used == pages) return nullptr;
            *entry = (at + uint64_t(page) * used++) | 3;
        }
        if ((*entry & 3) != 3) return nullptr;
        return tables + ((*entry & 0xfffffff000ULL) - at) / 8;
    }
};
} // namespace surface6

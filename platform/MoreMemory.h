// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-1.0.1. The memory beside the window that the loader hands over (boot/SurfaceWindow.h). The window is the largest free piece of the machine;
// 1 GiB below it and much of the 2 GiB below 4 GiB are free as well, in some dozens of parts, and macOS gets them here, page after page, some
// seconds after the desktop is there. The kernel's half is ml_adopt_outside_pages() (kernel/patches/surface-desktop/0036).
//
// What may be taken says the firmware's own map at the moment the loader left it, in this order:
//   Free     what it calls free
//   Code     its programs for the start, and the loader's: nobody runs them any more
//   Data     and their data. Here lies what is still in use without the map saying so: the tables and queues of both SMMUs, which the firmware set up
//            and which the hardware goes on reading. Every table that they can reach stays (Held). They are looked up twice: before our drivers put
//            tables of their own in the place of some, for a driver that fails goes back to the old ones, and again afterwards. And the pages
//            are watched from the start of the kernel until the desktop is there, while every driver gets its device: one whose contents change though
//            no program of ours writes there belongs to some device, and it stays with its neighbours.
// The pools that the loader took for our drivers stay. What is reserved, or belongs to the firmware's services or to other processors, is never taken. Nor is it
// looked at, but for the tables that an SMMU's registers or other tables name: the Surface's firmware keeps its own there (measured, 27.3-1.0.1).
//
// A page that is given to macOS cannot be had back, so in doubt a page is not taken. If a table is found that is not understood or cannot be read, all
// of Data stays.
#pragma once
#include <stdint.h>
#include "handoff/WifiRam.h"
#include "TableNeighbours.h"

namespace surface6 {
// A page here is one of the processor's, 4 KB, as in the firmware's map. The kernel's may be UNIT of them (surface-pages=16): it gets only whole ones of its
// own, of which every part may be taken.
// IO: view(at, bytes, slot) memory of the firmware to be read, null where it may not be; plain(at): the firmware itself could read and write there; apps(at) and pcie(at), pcie64(at) registers of the SMMUs;
// letGo() no memory of the firmware has a place any more; adopt(page, count) how many became macOS's; sum(at) of a page's contents; rest(milliseconds).
template<class IO> struct MoreMemory {
    enum Step : unsigned { Free, Code, Data, Steps };
    enum Why : unsigned { Fine, NoMap, Registers, Format, Unreadable, Deep, Many };
    struct Piece { uint64_t first, last; };                 // the same that the kernel was told of (installer/desktop.py, MEMORY_BESIDE)
    struct Count { uint32_t pages = 0, held = 0, moved = 0, taken = 0, refused = 0; };
    static constexpr unsigned pieces = 2, page = 4096, chunk = 256, breath = 16, around = 256, mostTables = 65536;
    static constexpr uint64_t mask48 = (1ull << 48) - 1;
    // Attributes that a page of ordinary memory does not have: not to be read, not to be written, keeps its contents, special purpose, runtime; and the
    // one that it has. 0x1000 says nothing: it is a way of caching that is possible.
    static constexpr uint64_t strange = 0x800000000006a000ull, writeBack = 8;

    IO &io;
    const M6Ram *ram;
    Piece piece[pieces]{};
    uint64_t *held = nullptr, *seen = nullptr;              // a bit for each page of both pieces: it stays; it is a table that has been looked at
    TableNeighbours *beside = nullptr;                      // only counts; may be missing
    uint32_t *sums = nullptr;
    unsigned unit = 1;                                      // pages to one of the kernel's, 1 or 4. With more than 1:
    uint64_t *ready = nullptr;                              // a bit for each page that may be taken and has not been
    uint32_t room = 0;                                      // of SUMS
    Count of[Steps];
    uint32_t odd = 0;                                       // pages that would be one of these, but for their attributes
    unsigned why = Fine, banks = 0, streams = 0, tables = 0;
    static constexpr unsigned mostRoots = 128;
    struct Root { uint64_t at; unsigned bits, shift, first; } roots[mostRoots]{};
    unsigned known = 0;                                     // of them, in this look
    TableNeighbours::Place place = TableNeighbours::Apps;   // whose tables are looked at now
    uint64_t picture = 0, pictureBytes = 0;                 // of the start, for BESIDE
    uint64_t window = 0, windowEnd = 0;                     // macOS's own; a table there is one of our drivers'

    MoreMemory(IO &board, const M6Ram *map) : io(board), ram(map) {}

    static constexpr uint32_t pagesOf(const Piece *p) { return uint32_t((p[0].last - p[0].first + p[1].last - p[1].first) / page); }
    uint32_t number(uint64_t at) const
    {
        if (at >= piece[0].first && at < piece[0].last) return uint32_t((at - piece[0].first) / page);
        if (at >= piece[1].first && at < piece[1].last) return uint32_t((piece[0].last - piece[0].first + at - piece[1].first) / page);
        return ~0u;
    }
    bool isHeld(uint64_t at) const { const uint32_t n = number(at); return n == ~0u || (held[n / 64] >> n % 64 & 1); }
    // False if the page had been marked before, or is in neither piece.
    bool mark(uint64_t *bits, uint64_t at)
    {
        const uint32_t n = number(at);
        if (n == ~0u || (bits[n / 64] >> n % 64 & 1)) return false;
        bits[n / 64] |= 1ull << n % 64;
        return true;
    }
    bool hold(uint64_t at) { return mark(held, at); }
    // With what lies in the same 16 KiB: our Wi-Fi driver keeps the queues and the directory mapped in pieces of that size (WifiBoard.h).
    void hold(uint64_t at, uint64_t bytes)
    {
        if (!bytes) return;
        for (uint64_t p = at & ~uint64_t(4 * page - 1); p < ((at + bytes + 4 * page - 1) & ~uint64_t(4 * page - 1)); p += page) (void)hold(p);
    }
    void hold(uint64_t at, uint64_t bytes, TableNeighbours::Place what)
    {
        hold(at, bytes);
        if (beside && bytes && (at < window || at >= windowEnd)) beside->add(what, at, bytes);
    }
    static int stepOf(const M6RamRun &run, uint64_t attributes)
    {
        const int step = run.kind == 7 ? Free : run.kind == 1 || run.kind == 3 ? Code : run.kind == 2 || run.kind == 4 ? Data : -1;
        return step >= 0 && (attributes & strange || !(attributes & writeBack)) ? -2 : step;
    }
    // EACH(at, step) for every page of the map that lies in a piece, in its order.
    template<class Each> void pagesIn(Each each) const
    {
        for (unsigned i = 0; i < ram->finalCount; ++i) {
            const M6RamRun &run = ram->finalMap[i];
            const int step = stepOf(run, ram->finalAttributes[i]);
            if (step < 0) continue;
            for (uint64_t at = run.base; at < run.base + run.bytes; at += page)
                if (number(at) != ~0u) each(at, Step(step));
        }
    }

    // Whether the processor may read a table there. In the firmware's data: where its own tables let it. Elsewhere it has to be memory of one of the kinds
    // that the firmware keeps for itself, all of the table. It is in one of the pieces, so it is no device's; and what the SMMU reads for a device of ours is
    // not the secure world's.
    static bool readable(const M6Ram *ram, uint64_t at, unsigned bytes)
    {
        if (!M6Cover(ram, at, bytes, 0, 0).reason) return true;
        const M6RamRun *run = M6FindRun(ram->finalMap, ram->finalCount, at);
        return run && M6Inside(at, bytes, run->base, run->bytes) && (run->kind == 0 || run->kind == 5 || run->kind == 6 || run->kind == 10);
    }

    // --- The tables of the SMMUs ---
    bool stop(unsigned reason) { if (!why) why = reason; return false; }
    // A table, and those that it names. LEVEL: 0 to 3; SHIFT: 12, 14 or 16, for the size of the pages. TOP: a root, which may share its page with others.
    bool table(uint64_t at, unsigned bytes, unsigned level, unsigned shift, bool top)
    {
        if (at >= window && at < windowEnd) return true;
        if (level > 3) return stop(Deep);
        bool fresh = top;
        for (uint64_t p = at & ~uint64_t(page - 1); p < at + bytes; p += page) {
            if (number(p) == ~0u) return stop(Unreadable);  // memory that we know nothing of
            (void)hold(p);
            if (!top) fresh |= mark(seen, p);
        }
        if (beside) beside->add(place, at, bytes);
        if (!fresh) return true;                            // it has been looked at
        if (++tables > mostTables) return stop(Many);
        if (level == 3) return true;                        // nothing below it
        for (uint32_t i = 0; i < bytes / 8; ++i) {
            const volatile uint64_t *t = io.view(at, bytes, level);     // again after what was below it
            if (!t) return stop(Unreadable);
            const uint64_t v = t[i];
            if ((v & 3) == 3 && !table(v & mask48 & ~((1ull << shift) - 1), 1u << shift, level + 1, shift, false)) return false;
        }
        return true;
    }
    // A root for addresses of BITS bits. FIRST: its level, where the format says it (the second stage), or 4.
    bool root(uint64_t at, unsigned bits, unsigned shift, unsigned first)
    {
        const unsigned each = shift - 3;
        if (!(at & mask48 & ~uint64_t(page - 1))) return true;          // a half that is not used: there is no memory at 0
        if (bits < 25 || bits > 52) return stop(Format);
        if (first > 3) { first = 3; while (first && bits > shift + each * (4 - first)) --first; }
        const unsigned below = shift + each * (3 - first);
        if (bits <= below || bits > below + each + 4) return stop(Format);
        const unsigned bytes = 8u << (bits - below);
        // The firmware has entries for 10900 devices of the PCI Express ports, and all but a few name the same table (measured, 27.3-1.0.2).
        const Root now = {at & mask48, bits, shift, first};
        for (unsigned i = 0; i < known; ++i) if (roots[i].at == now.at && roots[i].bits == bits && roots[i].shift == shift && roots[i].first == first) return true;
        if (known < mostRoots) roots[known++] = now;
        return table(at & mask48 & ~uint64_t((bytes < 64 ? 64 : bytes) - 1), bytes, first, shift, true);
    }
    static constexpr unsigned lower(unsigned tg) { return tg == 0 ? 12 : tg == 1 ? 16 : 14; }   // TG0 and S2TG
    static constexpr unsigned upper(unsigned tg) { return tg == 1 ? 14 : tg == 2 ? 12 : 16; }   // TG1

    // The application processors' SMMU, an MMU-500 (Arm IHI 0062D.c): each context bank that is on.
    bool appsTables()
    {
        const unsigned count = io.apps(0x24) & 255;
        if (io.apps(0) == ~0u || !count || count > 128) return stop(Registers);
        for (unsigned b = 0; b < count; ++b) {
            const unsigned at = page * (128 + b);
            if (!(io.apps(at) & 1)) continue;
            ++banks;
            const uint32_t bar = io.apps(0x1000 + 4 * b), tcr = io.apps(at + 0x30);
            const uint64_t low = io.apps(at + 0x20) | uint64_t(io.apps(at + 0x24)) << 32, high = io.apps(at + 0x28) | uint64_t(io.apps(at + 0x2c)) << 32;
            const bool second = !(bar >> 16 & 3), wide = io.apps(0x1800 + 4 * b) & 1;
            if (!wide) {
                // Long descriptors of a 32-bit device; nothing else has been seen, and nothing else is guessed.
                if (!second && !(tcr >> 31)) return stop(Format);
                const int size = second ? int(tcr & 15) - (tcr & 8 ? 16 : 0) : int(tcr & 7);
                if (!root(low, unsigned(32 - size), 12, second ? 2 - (tcr >> 6 & 1) : 4)) return false;
                if (!second && !(tcr >> 23 & 1) && !root(high, 32 - (tcr >> 16 & 7), 12, 4)) return false;
                continue;
            }
            if ((tcr >> 14 & 3) == 3) return stop(Format);
            const unsigned shift = lower(tcr >> 14 & 3);
            if (second) {
                const unsigned start = tcr >> 6 & 3, top = shift == 12 ? 2 : 3;
                if (start > top || !root(low, 64 - (tcr & 63), shift, top - start)) return stop(Format);
                continue;
            }
            if (!(tcr >> 7 & 1) && !root(low, 64 - (tcr & 63), shift, 4)) return false;
            if (!(tcr >> 23 & 1) && high & mask48 & ~0xfffull && ((tcr >> 30) == 0 || !root(high, 64 - (tcr >> 16 & 63), upper(tcr >> 30), 4))) return stop(Format);
        }
        return true;
    }
    // The SMMU of the PCI Express ports (version 3, Arm IHI 0070 G.a): its queues, its directory of devices, and what each entry names.
    bool pcieTables()
    {
        const uint32_t cr = io.pcie(0x20), config = io.pcie(0x88);
        if (cr == ~0u) return stop(Registers);
        if (!(cr & 1)) return true;
        const uint64_t commands = io.pcie64(0x90), events = io.pcie64(0xa0), wishes = io.pcie64(0xc0);
        if (cr & 8) hold(commands & mask48 & ~31ull, 16ull << (commands & 31), TableNeighbours::Queues);
        if (cr & 4) hold(events & mask48 & ~31ull, 32ull << (events & 31), TableNeighbours::Queues);
        if (cr & 2) hold(wishes & mask48 & ~31ull, 16ull << (wishes & 31), TableNeighbours::Queues);
        static constexpr unsigned messages[] = {0x60, 0xb0, 0xd0};           // where its interrupts would be written to
        for (const unsigned at : messages) if (const uint64_t message = io.pcie64(at) & mask48 & ~3ull) hold(message, 4);
        const unsigned width = config & 63, split = config >> 6 & 31;
        const uint64_t directory = io.pcie64(0x80) & mask48 & ~63ull;
        if ((config >> 16 & 3) != 1 || width <= split || width > 20 || (split != 6 && split != 8 && split != 10) || !directory) return stop(Format);
        const unsigned count = 1u << (width - split);
        hold(directory, 8ull * count, TableNeighbours::Directory);
        for (unsigned i = 0; i < count; ++i) {
            const volatile uint64_t *d = io.view((directory + 8ull * i) & ~uint64_t(page - 1), page, 0);
            if (!d) return stop(Unreadable);
            const uint64_t v = d[(directory + 8ull * i) % page / 8];
            const unsigned span = v & 31;
            if (!span) continue;
            if (span > 11) return stop(Format);
            const unsigned entries = 1u << (span - 1);
            const uint64_t at = v & mask48 & ~((64ull << (span - 1)) - 1);      // also one of our drivers': the other devices in it are copied from the firmware's
            hold(at, 64ull * entries, TableNeighbours::Devices);
            for (unsigned e = 0; e < entries; ++e) if (!stream(at + 64ull * e)) return false;
        }
        return true;
    }
    bool stream(uint64_t at)
    {
        const volatile uint64_t *t = io.view(at & ~uint64_t(page - 1), page, 0);
        if (!t) return stop(Unreadable);
        uint64_t s[4];
        for (unsigned i = 0; i < 4; ++i) s[i] = t[at % page / 8 + i];
        if (!(s[0] & 1) || !(s[0] >> 1 & 3) || !(s[0] >> 3 & 1)) return true;     // not valid, refused, or not translated
        ++streams;
        if (s[0] >> 2 & 1) {
            const unsigned tg = s[2] >> 46 & 3, start = s[2] >> 38 & 3, top = tg == 0 ? 2 : 3;
            if (tg == 3 || start > top || !root(s[3] & mask48 & ~15ull, 64 - (s[2] >> 32 & 63), lower(tg), top - start)) return stop(Format);
        }
        if (!(s[0] >> 1 & 1)) return true;
        const uint64_t context = s[0] & mask48 & ~63ull;
        const unsigned many = s[0] >> 59;
        if (many && (s[0] >> 4 & 3)) return stop(Format);            // a directory of two levels
        if (context >= window && context < windowEnd) return true;
        if (many > 10) return stop(Format);
        hold(context, 64ull << many, TableNeighbours::Contexts);
        for (unsigned i = 0; i < 1u << many; ++i) {
            const uint64_t c = context + 64ull * i;
            const volatile uint64_t *w = io.view(c & ~uint64_t(page - 1), page, 0);
            if (!w) return stop(Unreadable);
            const uint64_t word = w[c % page / 8], low = w[c % page / 8 + 1], high = w[c % page / 8 + 2];
            if (!(word >> 31 & 1)) continue;
            if (!(word >> 41 & 1) || (word >> 6 & 3) == 3) return stop(Format);
            if (!(word >> 14 & 1) && !root(low & mask48 & ~15ull, 64 - (word & 63), lower(word >> 6 & 3), 4)) return false;
            if (!(word >> 30 & 1) && high & mask48 & ~0xfffull && ((word >> 22 & 3) == 0 || !root(high & mask48 & ~15ull, 64 - (word >> 16 & 63), upper(word >> 22 & 3), 4))) return stop(Format);
        }
        return true;
    }

    // --- The steps ---
    // What is in use, before anything is taken. More than once: what has been found stays. False: only what the map calls free, and programs, may be had.
    bool survey()
    {
        if (!ram || !held || !seen || ram->magic != M6_RAM_MAGIC || ram->sealed != 1 || !ram->finalCount || ram->finalCount > M6_RAM_FINAL) return stop(NoMap);
        for (uint32_t i = 0; i < (pagesOf(piece) + 63) / 64; ++i) seen[i] = 0;
        banks = streams = tables = known = 0;
        hold(ram->pool, ram->bytes);
        hold(ram->displayBase, ram->displayBytes);
        hold(ram->screenBase, ram->screenBytes);
        if (beside) beside->begin();
        if (beside && (picture < window || picture >= windowEnd)) beside->ends(TableNeighbours::Picture, picture, pictureBytes);
        place = TableNeighbours::Apps;
        const bool first = appsTables();
        place = TableNeighbours::Ports;
        const bool fine = pcieTables() && first;
        if (beside) beside->sum(ram);
        for (auto &c : of) c = {};
        pagesIn([&](uint64_t at, Step s) {
            if (s == Data && !isHeld(at) && !io.plain(at)) hold(at);
            ++of[s].pages;
            of[s].held += isHeld(at);
        });
        for (unsigned i = odd = 0; i < ram->finalCount; ++i)
            if (stepOf(ram->finalMap[i], ram->finalAttributes[i]) == -2 && number(ram->finalMap[i].base) != ~0u) odd += uint32_t(ram->finalMap[i].bytes / page);
        return fine && !why;
    }
    // The pages of DATA as they are now. False without room to remember them.
    bool remember()
    {
        if (why || !sums || of[Data].pages > room) return false;
        uint32_t n = 0;
        pagesIn([&](uint64_t at, Step s) { if (s == Data) sums[n++] = isHeld(at) ? 0 : io.sum(at); });
        return true;
    }
    // Those that are not as they were, and AROUND pages on both sides of each, stay. What changes more slowly than it is looked at is found as well, for
    // the others are compared with the first look every time.
    void compare()
    {
        uint32_t n = 0;
        pagesIn([&](uint64_t at, Step s) {
            if (s != Data) return;
            const uint32_t before = sums[n++];
            if (isHeld(at) || io.sum(at) == before) return;
            const uint64_t from = at > around * page ? at - around * page : 0;
            for (uint64_t p = from; p <= at + around * page; p += page) of[Data].moved += hold(p);
        });
    }
    // Everything of one step that is not held. In pieces, with a rest after every BREATH of them, so that nobody waits for it.
    void take(Step step)
    {
        if (!ram || !held || why == NoMap || (step == Data && why)) return;
        // A page that somebody has a place for when it becomes macOS's ends the system when that place is taken away: the kernel finds no note of it. In
        // 27.3-1.0.3 that was the piece that had been looked at last.
        io.letGo();
        // WHOLE: what is given at once at the least. FROM and BARRED are addresses, COUNT is in the kernel's pages.
        const uint64_t whole = uint64_t(unit) * page;
        uint64_t from = 0, barred = 0;
        uint32_t count = 0, gives = 0;
        const auto give = [&] {
            if (!count) return;
            const uint32_t got = io.adopt(uint32_t(from / whole), count);
            of[step].taken += got * unit;
            of[step].refused += (count - got) * unit;
            if (got < count) barred = from + count * whole;             // another owner's: the rest of this part is not asked for
            count = 0;
            if (!(++gives % breath)) io.rest(1);
        };
        // One of the kernel's pages may have parts that come in different steps. It is given with the last of them, and counted there.
        if (unit > 1) {
            if (!ready) return;
            pagesIn([&](uint64_t at, Step s) { if (s == step && !isHeld(at)) (void)mark(ready, at); });
        }
        pagesIn([&](uint64_t at, Step s) {
            if (s != step || isHeld(at)) return;
            if (unit > 1 && !gather(at &= ~(whole - 1))) return;
            if (count && (at != from + count * whole || count == chunk / unit)) give();
            if (barred && at == barred) { of[step].refused += unit; barred += whole; return; }
            barred = 0;
            if (!count) from = at;
            ++count;
        });
        give();
    }
    // Whether all of the kernel's page at AT may be taken. Once: it is not ready any more afterwards.
    bool gather(uint64_t at)
    {
        for (unsigned i = 0; i < unit; ++i) {
            const uint32_t n = number(at + i * page);
            if (n == ~0u || !(ready[n / 64] >> n % 64 & 1) || (held[n / 64] >> n % 64 & 1)) return false;
        }
        for (unsigned i = 0; i < unit; ++i) { const uint32_t n = number(at + i * page); ready[n / 64] &= ~(1ull << n % 64); }
        return true;
    }
};
} // namespace surface6

// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The pictures of an external display (27.3-0.10.2): the memory that the loader has set aside for them (WifiRam.h, screenBase), two or three pictures in
// it that take turns, and the pointer in a layer of its own. How they reach the socket is ScreenPipe.h; the link is the USB4 driver's (ScreenShare.h).
//
// WindowServer's surface is copied by the CPU, into memory past the caches: the display engine reads only below 4 GiB, where macOS has nothing. That
// is 33 MB for a picture of 3840 by 2160. The copy is made into the picture that nobody sees, and is shown with the next refresh, so nothing tears.
//
// Everything is on the thread of this display, but for the pointer's moves, which come from anywhere: LOCK is for the registers that both write.
#pragma once
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <IOKit/IOMemoryDescriptor.h>
#include "../../platform/Window.h"
#include "DisplayBoard.h"
#include "ScreenPipe.h"

namespace m7 {
struct ScreenHead {
    static constexpr unsigned reach = 0x50000, glyphBytes = 65536, glyphs = 2, none = ~0u;
    surface6::Window regs{}, bus{};
    ScanBoard *board = nullptr;                                 // the panel's: it knows whether the engine reaches the memory
    IOMemoryMap *map = nullptr;
    uint8_t *room = nullptr;
    unsigned at = 0, bytes = 0;
    ScreenPipe<ScreenHead> pipe{*this};
    IOSimpleLock *lock = nullptr;
    surface6::ScreenOffer offer{};
    unsigned mode = 0, row = 0, size = 0, slots = 0, seen = 0, queued = none;
    bool live = false;
    int x = 0, y = 0, trimX = 0, trimY = 0;
    unsigned glyph = 0, glyphW = 0, glyphH = 0;
    bool visible = true;
    surface6::ScreenShare *told = nullptr;                      // the words for the journal are there
    unsigned pictures = 0, waited = 0, most = 0, copied = 0, late = 0;
    void tell()
    {
        if (!told) return;
        told->pictures = pictures; told->copied = copied; told->most = most; told->waited = waited; told->late = late;
    }
    // Once in a refresh.
    void look() { if (pipe.runs && pipe.late()) { ++late; pipe.forgive(); tell(); } }
    // All that decides whether a picture comes out, the panel's beside it: for finding out why one does not. Only while it runs, for some of it has no
    // clock otherwise.
    size_t dump(char *to, size_t room_) const
    {
        static constexpr struct { const char *name; unsigned at[2]; unsigned n; unsigned r[26]; } parts[] = {
            {"ctl", {0x15000, 0x16000}, 14, {0x14, 0x18, 0xe4, 0xe8, 0xf4, 0xfc, 0x100, 0x110, 0x128, 0x12c, 0x130, 0x134, 0x30, 0xf8}},
            {"reader", {0x4000, 0x8000}, 24, {0x0, 0x4, 0x8, 0xc, 0x10, 0x14, 0x24, 0x28, 0x30, 0x34, 0x38, 0x44, 0x48, 0x60, 0x64, 0x68, 0x6c, 0x74, 0x78, 0x108, 0x134, 0x330, 0xa04, 0x70}},
            {"mixer", {0x44000, 0x46000}, 14, {0x0, 0x4, 0x14, 0x1c, 0x20, 0x40, 0x44, 0x48, 0x70, 0x74, 0x78, 0xa4, 0x310, 0x314}},
            {"interface", {0x39000, 0}, 24, {0x0, 0x4, 0x8, 0xc, 0x14, 0x1c, 0x24, 0x2c, 0x34, 0x3c, 0x40, 0x48, 0x50, 0x60, 0x64, 0x68, 0x90, 0xa8, 0xac, 0xb0, 0x170, 0x180, 0x184, 0x25c}},
        };
        size_t n = 0;
        const auto put = [&](const char *f, unsigned a, unsigned b) { if (n + 32 < room_) n += size_t(snprintf(to + n, room_ - n, f, a, b)); };
        n += size_t(snprintf(to, room_, "runs=%u live=%u black=%u slots=%u seen=%u pictures=%u copied=%u most=%u waited=%u late=%u at=%x status=%x\n", pipe.runs, live, pipe.black, slots, seen, pictures,
                             copied, most, waited, late, at, regs.data ? get(0x14) : 0));
        if (!pipe.runs) return n;
        for (const auto &p : parts) for (unsigned k = 0; k < 2; ++k) {
            const unsigned base = p.at[k] ? p.at[k] : pipe.intf;
            if (n + 32 < room_) n += size_t(snprintf(to + n, room_ - n, "%s %x:", p.name, base));
            for (unsigned i = 0; i < p.n; ++i) put(" %x=%x", p.r[i], get(base + p.r[i]));
            put("\n", 0, 0);
        }
        // What is in the picture that is seen, as the engine should find it: nine places spread over it.
        for (unsigned i = 0; i < 9; ++i) put(i ? " %x" : "pixels: %x", *reinterpret_cast<const volatile unsigned *>(slot(seen) + (now().height * (2 * i + 1) / 18) * row + (now().width * (2 * i + 1) / 18) * 4), 0);
        put("\njoint: %x bus %x", get(0x4f004), busGet(0xb0));
        put(" %x %x", busGet(0xb8), busGet(0xbc));
        put(" %x %x\n", busGet(0x200), busGet(0x204));
        for (unsigned i = 0; i < askedN; ++i) put(i % 8 ? " %x" : i ? "\n%x" : "asked:\n%x", get(askedAt + 4 * i), 0);
        if (askedN) put("\n", 0, 0);
        return n;
    }

    // For finding out by hand: one of the engine's registers, some of them to be read with the next dump, or all pictures in one colour.
    unsigned askedAt = 0, askedN = 0;
    bool poke(char kind, unsigned a, unsigned v)
    {
        if (kind == 'c') { if (a > 2) return false; (a == 0 ? pipe.config : a == 1 ? pipe.second : pipe.active) = v; return true; }       // from the next start on
        if (kind == 'r' && !(a & 3) && v <= 64 && a + 4 * v <= reach) { askedAt = a; askedN = v; return true; }
        if (!pipe.runs || !room) return false;
        if (kind == 'w' && a < reach && !(a & 3)) { set(a, v); return true; }
        if (kind != 'f') return false;
        for (unsigned n = 0; n < slots; ++n) for (unsigned i = 0; i + 4 <= size; i += 4) *reinterpret_cast<volatile unsigned *>(slot(n) + i) = a;
        __asm__ volatile("dsb oshst" ::: "memory");
        return true;
    }

    // For ScreenPipe.
    unsigned get(unsigned a) const { return regs.get(a); }
    void set(unsigned a, unsigned v) { regs.set(a, v); }
    unsigned busGet(unsigned a) const { return bus.get(a); }
    void busSet(unsigned a, unsigned v) { bus.set(a, v); }
    void pause(unsigned us) { if (us < 100) IODelay(us); else IOSleep((us + 999) / 1000); }

    const surface6::ScreenMode &now() const { return offer.mode[mode]; }
    unsigned slotAt(unsigned n) const { return at + glyphs * glyphBytes + n * size; }
    uint8_t *slot(unsigned n) const { return room + glyphs * glyphBytes + n * size; }
    static unsigned uptimeUs() { uint64_t t, ns; clock_get_uptime(&t); absolutetime_to_nanoseconds(t, &ns); return unsigned(ns / 1000); }
    // Pair by pair: this memory is mapped past the caches, where memset's own instruction for zeros is a fault.
    static void clear(uint8_t *to, unsigned n)
    {
        for (unsigned i = 0; i + 16 <= n; i += 16) __asm__ volatile("stp xzr, xzr, [%0]" :: "r"(to + i) : "memory");
        __asm__ volatile("dsb oshst" ::: "memory");
    }
    // Before the system hears of this display at all: WindowServer gives it a pointer also while nothing is in the socket (measured, 27.3-0.10.2: it was
    // made only with the first display then, and the start ended there).
    bool ready() { return lock || (lock = IOSimpleLockAlloc()); }
    int open()
    {
        using Share = surface6::ScreenShare;
        if (!ready()) return Share::NoStore;
        if (!regs.data && !regs.open(surface6::DisplayMap::dpu, reach, true)) return Share::NoRegisters;
        if (!bus.data && !bus.open(surface6::DisplayMap::vbif, 0x3000, true)) return Share::NoRegisters;
        if (map) return Share::Fine;
        at = board ? __atomic_load_n(&board->screenAt, __ATOMIC_ACQUIRE) : 0;
        if (!at) return Share::NoStore;
        bytes = board->screenBytes;
        auto *md = IOMemoryDescriptor::withPhysicalAddress(at, bytes, kIODirectionInOut);
        if (!md) return Share::NoStore;
        map = md->createMappingInTask(kernel_task, 0, kIOMapAnywhere | kIOMapWriteCombineCache);
        md->release();
        if (map && map->getLength() < bytes) OSSafeReleaseNULL(map);
        if (!map) return Share::NoStore;
        room = reinterpret_cast<uint8_t *>(map->getVirtualAddress());
        return Share::Fine;
    }
    int begin(const surface6::ScreenOffer &o, unsigned i)
    {
        using Share = surface6::ScreenShare;
        if (o.count > o.most || i >= o.count || (o.intf && o.intf != 4)) return Share::Refused;
        if (const int why = open()) return why;
        if (pipe.runs) return Share::Busy;
        const auto &m = o.mode[i];
        row = (unsigned(m.width) * 4 + 63) & ~63u;
        size = (row * m.height + 4095) & ~4095u;
        const unsigned space = bytes - glyphs * glyphBytes;
        slots = size ? space / size : 0;
        if (slots > 3) slots = 3;
        if (slots < 2) return Share::NoStore;
        // The same display and mode, whose link was made anew: it goes on with the last picture, for the system does not know that one is missing.
        const unsigned first = keeps == size && i == mode ? (queued != none ? queued : seen) : 0;
        if (keeps != size || i != mode) clear(slot(0), size);
        if (!board->awake()) return Share::Busy;                // the engine has neither clock nor power
        if (const int why = pipe.begin(m, o.intf, slotAt(first), row)) return Share::Refused + why * 10;
        offer = o;
        mode = i;
        seen = first;
        queued = none;
        keeps = size;
        // Two refreshes, by the interface's own count.
        const unsigned from = get(pipe.intf + pipe.frames);
        for (unsigned k = 0; k < 40 && get(pipe.intf + pipe.frames) - from < 2; ++k) IOSleep(5);
        if (get(pipe.intf + pipe.frames) - from < 2) { pipe.end(); return Share::Stands; }
        pipe.forgive();
        return Share::Fine;
    }
    void go()
    {
        IOSimpleLockLock(lock);
        live = true;
        put();
        IOSimpleLockUnlock(lock);
    }
    void stay()
    {
        IOSimpleLockLock(lock);
        live = false;
        IOSimpleLockUnlock(lock);
    }
    // The one that waited is what is seen now.
    bool settle(bool wait)
    {
        if (queued == none) return true;
        for (unsigned i = 0; pipe.pending(pipe.pictureBits); ++i) {
            if (!wait || i * 1000 > 3 * pipe.us) return false;
            ++waited;
            IOSleep(1);
        }
        seen = queued;
        queued = none;
        return true;
    }
    // A whole picture of the present mode. False: the display takes nothing any more.
    bool show(const uint8_t *from, uint64_t stride)
    {
        if (!settle(slots < 3)) if (slots < 3) return false;
        unsigned to = 0;
        while (to == seen || to == queued) ++to;
        const unsigned began = uptimeUs(), line = now().width * 4u;
        uint8_t *out = slot(to);
        for (unsigned j = 0; j < now().height; ++j) __builtin_memcpy(out + j * row, from + j * stride, line);
        __asm__ volatile("dsb sy" ::: "memory");
        copied = uptimeUs() - began;
        if (copied > most) most = copied;
        if (!settle(true)) return false;
        IOSimpleLockLock(lock);
        pipe.flip(slotAt(to));
        IOSimpleLockUnlock(lock);
        queued = to;
        ++pictures;
        tell();
        return true;
    }
    // With LOCK.
    void put() { if (live) pipe.place(visible && glyphW, x + trimX, y + trimY, glyphW, glyphH, at + glyph * glyphBytes); }
    void move(int px, int py, bool on)
    {
        IOSimpleLockLock(lock);
        x = px; y = py; visible = on;
        put();
        IOSimpleLockUnlock(lock);
    }
    // WindowServer may give a small pointer in a picture of 256 by 256: only what is in it counts. PIXELS null: none.
    void draw(const uint8_t *pixels, unsigned w, unsigned h, uint64_t stride)
    {
        unsigned l = w, t = h, r = 0, b = 0;
        for (unsigned j = 0; pixels && j < h; ++j) for (unsigned i = 0; i < w; ++i) {
            uint32_t v;
            __builtin_memcpy(&v, pixels + j * stride + 4 * i, 4);
            if (!v) continue;
            if (i < l) l = i;
            if (j < t) t = j;
            if (i >= r) r = i + 1;
            if (j >= b) b = j + 1;
        }
        const bool some = r && r - l <= pipe.glyphSide && b - t <= pipe.glyphSide;
        const unsigned next = (glyph + 1) % glyphs;
        if (some && room) {
            for (unsigned j = t; j < b; ++j) __builtin_memcpy(room + next * glyphBytes + (j - t) * pipe.glyphRow, pixels + j * stride + 4 * l, (r - l) * 4);
            __asm__ volatile("dsb sy" ::: "memory");
        }
        IOSimpleLockLock(lock);
        if (some) glyph = next;
        glyphW = some ? r - l : 0; glyphH = some ? b - t : 0;
        trimX = some ? int(l) : 0; trimY = some ? int(t) : 0;
        put();
        IOSimpleLockUnlock(lock);
    }
    void lit(bool on)
    {
        IOSimpleLockLock(lock);
        pipe.blacken(!on);
        if (on) put();
        IOSimpleLockUnlock(lock);
    }
    // KEEP: it comes again with the same pictures.
    void end(bool keep = false)
    {
        stay();
        pipe.end();
        if (!keep) keeps = 0;
    }
    unsigned keeps = 0;                                         // the size of the pictures that are worth something
    void close()
    {
        if (lock) end();
        OSSafeReleaseNULL(map);
        regs.close();
        bus.close();
        if (lock) IOSimpleLockFree(lock);
        lock = nullptr;
    }
};
} // namespace m7

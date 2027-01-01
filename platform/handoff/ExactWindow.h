// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// A place for memory that is not macOS's, for exactly the pieces of 4 KB that are asked for (kernel/patches/surface-desktop/0040). Our drivers look at the SMMUs' tables and
// queues of the firmware with it. IOMemoryDescriptor shows whole pages of the processor: with those of 16 KB (surface-pages=16) that would be the neighbours too, and some
// of them are reserved for an unknown owner or closed by the firmware itself (measured on the Surface with 27.3-1.0.10).
// Whoever opens one has asked M6CheckRam() before, closes it, and uses nothing of it afterwards.
#pragma once
#include <IOKit/IOLib.h>

extern "C" vm_offset_t ml_exact_window_open(uint64_t pa, uint32_t bytes, bool write, bool combined);
extern "C" void ml_exact_window_close(vm_offset_t va);

namespace surface6 {
// Lives in memory that was made of zeros: no constructor is needed, and none closes it by itself. The queues stay open as long as their driver runs. Where a window is
// for one look only, ExactClose stands beside it. HELD: how many this extension has open now.
struct ExactWindow {
    static constexpr unsigned piece = 4096, most = 65536;
    static inline unsigned held = 0;
    vm_offset_t place = 0;
    uint64_t first = 0;                                     // what PLACE shows, and how
    uint32_t all = 0;
    unsigned way = 0;
    // BYTES from AT on, which need not begin on a piece. Null: refused, too long, or no room. COMBINED: past the caches.
    // 27.3-1.0.16. Whoever asks for the same pieces in the same way as the last time keeps the window: the disk's driver looks at 2048 words of a directory of four pages, and
    // each look was a window of its own. It is the memory itself and no copy, so what has been written there since is seen. To make a window also made sure that
    // nothing was read before what came first, a register of the SMMU for one; where it stays, the barrier does that.
    volatile uint64_t *open(uint64_t at, unsigned bytes, bool write, bool combined)
    {
        const uint64_t from = at & ~uint64_t(piece - 1);
        if (!bytes || bytes > most || at + bytes - from > most) { close(); return nullptr; }
        const auto size = uint32_t((at + bytes - from + piece - 1) & ~uint64_t(piece - 1));
        const unsigned how = unsigned(write) | unsigned(combined) << 1;
        if (place && first == from && all == size && way == how) {
            __asm__ volatile("dsb ld" ::: "memory");
            return reinterpret_cast<volatile uint64_t *>(place + (at - from));
        }
        close();
        place = ml_exact_window_open(from, size, write, combined);
        if (!place) return nullptr;
        first = from;
        all = size;
        way = how;
        __atomic_add_fetch(&held, 1, __ATOMIC_RELAXED);
        return reinterpret_cast<volatile uint64_t *>(place + (at - from));
    }
    void close()
    {
        if (!place) return;
        ml_exact_window_close(place);
        place = 0;
        __atomic_sub_fetch(&held, 1, __ATOMIC_RELAXED);
    }
};
// On every way out of a function: OWNER.close(), for a window or for whoever has several.
template<class Owner> struct ExactClose {
    Owner &owner;
    explicit ExactClose(Owner &o) : owner(o) {}
    ExactClose(const ExactClose &) = delete;
    ~ExactClose() { owner.close(); }
};
} // namespace surface6

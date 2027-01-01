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
    // BYTES from AT on, which need not begin on a piece. Null: refused, too long, or no room. COMBINED: past the caches.
    volatile uint64_t *open(uint64_t at, unsigned bytes, bool write, bool combined)
    {
        close();
        const uint64_t from = at & ~uint64_t(piece - 1);
        if (!bytes || bytes > most || at + bytes - from > most) return nullptr;
        place = ml_exact_window_open(from, uint32_t((at + bytes - from + piece - 1) & ~uint64_t(piece - 1)), write, combined);
        if (!place) return nullptr;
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

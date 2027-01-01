// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The surfaces of a program into which its film's pictures are copied. They are a handful that come round again and again, and to find one, take hold of
// its pages, map them and give everything back cost more for each picture than the copying itself (27.3-0.3.6, measured: 17 ms of 1/60 s in 8K). So they
// are kept while the film runs. The kernel has few addresses, so there is a limit for all programs together; what is beyond it goes the long way.
//
// Everything here is done with the lock of the program's surfaces held. DROP(one) gives back what belongs to it.
#pragma once
#include <stdint.h>

namespace surface9 {
struct HeldSurfaces {
    struct One { uint32_t id; uint64_t base, bytes; void *memory, *map; uint64_t used; };
    static constexpr unsigned places = 16, idle = 64;           // IDLE: pictures in a row for which one was not needed; then its film is over or has moved on
    static constexpr uint64_t most = 320u << 20;
    static inline uint64_t all = 0;             // bytes, of all programs
    One one[places]{};
    uint64_t now = 0, hits = 0;

    One *find(uint32_t id)
    {
        ++now;
        for (One &o : one) if (o.memory && o.id == id) { o.used = now; ++hits; return &o; }
        return nullptr;
    }
    // True: it is ours now.
    template<class Drop> bool keep(const One &fresh, Drop drop)
    {
        for (One &o : one) if (o.memory && now - o.used > idle) let(o, drop);
        One *place = nullptr;
        for (One &o : one) if (!o.memory) { place = &o; break; }
        if (!place) return false;
        if (__atomic_add_fetch(&all, fresh.bytes, __ATOMIC_RELAXED) > most) { __atomic_sub_fetch(&all, fresh.bytes, __ATOMIC_RELAXED); return false; }
        *place = fresh;
        place->used = now;
        return true;
    }
    template<class Drop> void drop(uint32_t id, Drop drop) { for (One &o : one) if (o.memory && o.id == id) let(o, drop); }
    template<class Drop> void dropAll(Drop drop) { for (One &o : one) if (o.memory) let(o, drop); }
private:
    template<class Drop> void let(One &o, Drop drop)
    {
        const One old = o;
        o = One{};
        __atomic_sub_fetch(&all, old.bytes, __ATOMIC_RELAXED);
        drop(old);
    }
};
} // namespace surface9

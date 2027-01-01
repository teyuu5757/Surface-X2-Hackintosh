// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// drivers/video/HeldSurfaces.h: programs whose films come and go; nothing is kept twice, lost or forgotten, and never more than there are addresses for.
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <map>
#include <random>
#include <vector>
#include "../../drivers/video/HeldSurfaces.h"
using Held = surface9::HeldSurfaces;

int main()
{
    std::mt19937 dice(16);
    std::map<void *, uint64_t> live;            // what somebody has, and how large it is
    uint64_t next = 1, sum = 0, most = 0, long_ = 0, pictures = 0, hits = 0;
    const auto drop = [&](const Held::One &o) { assert(live.count(o.memory) && o.map); sum -= live[o.memory]; live.erase(o.memory); };
    std::vector<Held> programs(6);
    struct Film { std::vector<uint32_t> surfaces; uint64_t bytes = 0; };
    std::vector<Film> films(6);
    for (unsigned step = 0; step < 200000; ++step) {
        const unsigned n = dice() % 6;
        Held &h = programs[n];
        Film &f = films[n];
        if (f.surfaces.empty() || dice() % 400 == 0) {          // another film: other surfaces; now and then the old one was closed properly
            if (dice() % 2) h.dropAll(drop);
            f.surfaces.clear();
            f.bytes = (1 + dice() % 100) << 20;
            for (unsigned i = 0, k = 2 + dice() % 10; i < k; ++i) f.surfaces.push_back(uint32_t(next++));
        }
        const uint32_t id = f.surfaces[step / 6 % f.surfaces.size()];
        ++pictures;
        if (Held::One *o = h.find(id)) { assert(o->id == id && o->bytes == f.bytes && live.count(o->memory)); ++hits; continue; }
        void *const memory = reinterpret_cast<void *>(uintptr_t(next++ << 4));
        live[memory] = f.bytes; sum += f.bytes;
        if (!h.keep({id, id * 4096ull, f.bytes, memory, memory, 0}, drop)) { drop({id, 0, 0, memory, memory, 0}); ++long_; }
        assert(sum == Held::all && Held::all <= Held::most);
        if (sum > most) most = sum;
        if (dice() % 500 == 0) { h.drop(id, drop); assert(!h.find(id)); }
    }
    for (Held &h : programs) h.dropAll(drop);
    assert(live.empty() && !Held::all && hits > pictures / 20 && long_ && most > Held::most / 2);
    // One program with a film whose surfaces have room: from the second round on every picture finds its own.
    Held h;
    for (unsigned i = 0; i < 600; ++i) {
        const uint32_t id = 1 + i % 10;
        if (h.find(id)) { assert(i >= 10); continue; }
        assert(i < 10);
        void *const memory = reinterpret_cast<void *>(uintptr_t(id << 4));
        live[memory] = 12u << 20; sum += 12u << 20;
        assert(h.keep({id, 1, 12u << 20, memory, memory, 0}, drop));
    }
    assert(h.hits == 590);
    h.dropAll(drop);
    assert(live.empty() && !Held::all);
    printf("PASS the surfaces: %llu pictures, %llu of them into surfaces that were still there, %llu the long way\n", (unsigned long long)pictures, (unsigned long long)hits, (unsigned long long)long_);
}

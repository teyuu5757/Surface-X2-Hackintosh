// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-1.1.10. How long nobody has wanted anything of the disk, and in which of its states it says it is. The first is free: the driver knows when it has
// nothing to do, and after how long the disk goes to rest by itself (NvmeDisk.h, nextRest). That it is at rest then is inferred. The second asks the disk,
// which root switches on for a measurement (debug.surface_disk_look), for it wakes a processor and the link each time.
#pragma once
#include <stdint.h>

namespace surface6 {
struct DiskNap {
    unsigned pauses[4];         // of up to 100 ms, up to a second, up to ten, and longer
    uint64_t lightUs, deepUs;   // at rest, if the disk does as it was told: behind the first time, and behind the second
    uint64_t from;              // since when there has been nothing to do, 0: there is something
    unsigned asked, said[8];    // how often it was asked, and how often it was in which state; of each look that found it with nothing to do

    // LIGHT, DEEP: after so many milliseconds it goes there, 0: it does not.
    void works(uint64_t now, unsigned light, unsigned deep)
    {
        if (!from) return;
        const uint64_t us = now > from ? now - from : 0;
        from = 0;
        ++pauses[us < 100000 ? 0 : us < 1000000 ? 1 : us < 10000000 ? 2 : 3];
        const uint64_t down = uint64_t(deep) * 1000, first = light ? uint64_t(light) * 1000 : down;
        if (!first || us <= first) return;
        if (down && us > down) { lightUs += down - first; deepUs += us - down; } else lightUs += us - first;
    }
    void rests(uint64_t now) { if (!from) from = now ? now : 1; }
    void heard(unsigned state) { ++asked; ++said[state & 7]; }
};
} // namespace surface6

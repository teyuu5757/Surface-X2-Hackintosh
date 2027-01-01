// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// How much light the panel (Samsung ATNA30DW05-0, SDC423A) gives at which level of DPCD 0x722. Up to 27.3-0.4.3 the light was taken to be in
// proportion to the level, and all levels but the highest were much darker than the system had asked for: 140 nits gave some 50.
//
// Measured on 2026-12-31 with the light sensor of a MacBook Pro (Mac16,7) held against the screen, a white picture, automatic brightness and True
// Tone off, at 17 levels from 97 to 3540 and six times at the highest, most of them with a black picture before each: share = 0.235 x + 0.765
// x^2.32, where x is the level's share. The measurements are 9 % from it on average, and the highest level itself read 446 to 512 lux in one
// sweep. Only shares were measured: that the highest level is 600 nits is the panel's own word (EDID) and that of reviews in Windows.
#pragma once
#include <stdint.h>

namespace surface6 {
struct PanelLight {
    static constexpr unsigned parts = 16;
    static constexpr uint32_t full = 65536;
    // The share of the light at each sixteenth of the highest level.
    static constexpr uint32_t knots[parts + 1] = {0, 1043, 2328, 3919, 5861, 8187, 10926, 14104, 17741, 21859, 26475, 31607, 37271, 43483, 50255, 57602, full};

    static constexpr uint32_t share(uint32_t level, uint32_t most)
    {
        if (!most) return 0;
        if (level >= most) return full;
        const uint64_t at = uint64_t(level) * parts * 65536 / most;
        const uint32_t low = knots[at >> 16], high = knots[(at >> 16) + 1];
        return low + uint32_t(((high - low) * (at & 65535) + 32768) >> 16);
    }
    static constexpr uint32_t level(uint32_t share, uint32_t most)
    {
        if (share >= full) return most;
        unsigned i = 0;
        while (knots[i + 1] <= share) ++i;
        const uint32_t step = knots[i + 1] - knots[i];
        const uint64_t at = uint64_t(i) * 65536 + (uint64_t(share - knots[i]) * 65536 + step / 2) / step;
        return uint32_t((at * most + parts * 32768ull) / (parts * 65536ull));
    }
};
} // namespace surface6

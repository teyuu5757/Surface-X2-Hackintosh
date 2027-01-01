// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.1.12. The audio processor's shares of the system cache (LLCC). To save power it works out of the cache alone at times ("island"), and
// ends itself when nobody has set that share up: "Island SCID 12 is not configured" (27.3-0.1.11, when the microphones were opened while the
// light sensor ran). Linux sets up the shares of all parts at its start; here only the audio processor's own three, and only those that nobody
// has set up yet. The places and values are those of Linux's llcc-qcom.c for "qcom,glymur-llcc", read as a specification, which mahua.dtsi (this
// chip) leaves as it is.
#pragma once
#include <stdint.h>

namespace surface8 {
// BOARD: get and set for the places Cache (the first bank) and CacheAll (what is written there goes to all banks).
template<class Board> struct CacheShare {
    struct Share { unsigned number, kib, priority; uint32_t reserved, bonus; };
    static constexpr Share shares[3] = {{12, 5632, 7, 0x7ff, 0}, {6, 1024, 1, 0, 0xfff}, {22, 1024, 1, 0, 0xfff}};      // island, sound, its hardware
    static constexpr uint32_t info = 0x64000, status = 0x6400c, share = 0x41000, algorithm = 0x42000;
    uint32_t version = 0, banks = 0, before[3]{}, after[3]{};

    static constexpr uint32_t size(const Share &s, unsigned banks) { return s.kib * 1024 / banks >> 6; }       // in lines of 64 bytes
    // True when all three are set up.
    bool run(Board &b)
    {
        version = b.get(Board::Cache, info);
        banks = b.get(Board::Cache, status) >> 28;
        if (version >> 24 != 6 || !banks || banks > 12) return false;
        bool good = true;
        for (unsigned i = 0; i < 3; ++i) {
            const Share &s = shares[i];
            const uint32_t at = share + 64 * s.number, bit = 1u << s.number;
            before[i] = b.get(Board::Cache, at + 0x14);
            if (!before[i]) {
                b.set(Board::CacheAll, at, s.reserved);
                b.set(Board::CacheAll, at + 8, s.bonus);
                b.set(Board::CacheAll, at + 0x10, 1u << 8 | s.priority << 12);
                b.set(Board::CacheAll, at + 0x14, size(s, banks));
                // Off for it: what is written goes by, stale lines, three rules of who has to leave first. On: it may take the place of others.
                static constexpr uint32_t off[9] = {0x80, 0x88, 0x08, 0x10, 0x18, 0x20, 0x28, 0x30, 0x38};
                for (uint32_t o : off) b.set(Board::CacheAll, algorithm + o, b.get(Board::CacheAll, algorithm + o) & ~bit);
                b.set(Board::CacheAll, algorithm + 0x40, b.get(Board::CacheAll, algorithm + 0x40) | bit);
            }
            after[i] = b.get(Board::Cache, at + 0x14);
            good &= after[i] != 0;
        }
        return good;
    }
};
} // namespace surface8

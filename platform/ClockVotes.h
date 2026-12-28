// SPDX-License-Identifier: MIT
// rc28. The clock votes that several serial engines share: GCC's page at
// 0x162000 has one register for the engines of a wrapper, so the SAM's UART, the
// Bluetooth UART and touch all change the same words. Until rc27 each did it for
// itself, and only the order in which they started kept them apart: Bluetooth
// and touch have four bits in common (0x7800, the core clocks of QUP1), and
// whoever ended put back the value that it had once read.
// Here every bit has the firmware's value from before the first user, and gets
// it back with the last one. Guoguang's X1EPlatformShared.h (eaa3489) shares
// locks between its drivers in the same way. The caller serializes.
#pragma once
#include <stdint.h>

namespace surface6 {
struct ClockVotes {
    enum Owner : unsigned { Serial, Bluetooth, Touch, Owners };
    static constexpr unsigned words = 3;
    // GPLL0 first: it feeds the others. Released in the opposite order.
    static constexpr unsigned offset[words] = {0x040, 0x018, 0x020};
    static constexpr uint32_t wants[Owners][words] = {
        {1, 0x3c000000, 0x10},  // QUP2 SE6, the SAM
        {1, 0x207800, 0},       // QUP1 SE6, Bluetooth
        {0, 0xf800, 0},         // QUP1 SE0, touch
    };
    uint32_t before[words]{};
    bool held[Owners]{};

    uint32_t others(unsigned owner, unsigned i) const
    {
        uint32_t bits = 0;
        for (unsigned o = 0; o < Owners; ++o) if (o != owner && held[o]) bits |= wants[o][i];
        return bits;
    }
    // Nothing is written unless all words can be read.
    template<class Registers> bool take(Registers &r, unsigned owner)
    {
        if (owner >= Owners || held[owner]) return false;
        uint32_t now[words];
        for (unsigned i = 0; i < words; ++i) {
            now[i] = r.get(offset[i]);
            if (now[i] == UINT32_MAX) return false;
        }
        for (unsigned i = 0; i < words; ++i) {
            const uint32_t bits = wants[owner][i], fresh = bits & ~others(owner, i);
            if (!bits) continue;
            before[i] = (before[i] & ~fresh) | (now[i] & fresh);
            r.set(offset[i], now[i] | bits);
        }
        held[owner] = true;
        return true;
    }
    template<class Registers> void drop(Registers &r, unsigned owner)
    {
        if (owner >= Owners || !held[owner]) return;
        for (unsigned i = words; i-- > 0;) {
            const uint32_t alone = wants[owner][i] & ~others(owner, i);
            if (alone) r.set(offset[i], (r.get(offset[i]) & ~alone) | (before[i] & alone));
        }
        held[owner] = false;
    }
};
} // namespace surface6

// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The country whose rules for channels and power apply here, as the access points around announce it (IEEE 802.11, Country element, 7).
//
// The card asks for it only once for each interface that it makes, with the first scan. Since 27.3-0.0.2 that scan is one of a single channel
// and leaves the question out, for the answer takes 7 s and the first scan decides when the system joins its network. After the join there is
// no other: `country=0` in every journal since, and the card keeps to the rules for an unknown country. The answer is in what that first scan
// has heard anyway. From there it takes the way of the firmware's own answer (surface_mhi.py).
#pragma once
#include <stdint.h>
namespace surface6 {
struct WifiCountry {
    struct Vote { uint8_t code[2]; unsigned networks; };
    static constexpr unsigned kinds = 8;
    Vote votes[kinds]{};
    unsigned networks = 0;          // that name a country

    static bool letter(uint8_t c) { return c >= 'A' && c <= 'Z'; }
    void add(const uint8_t *ie, unsigned bytes)
    {
        for (unsigned at = 0; bytes - at >= 2 && ie[at + 1] <= bytes - at - 2; at += 2u + ie[at + 1]) {
            // Two letters, what they stand for, and at least one range of channels.
            if (ie[at] != 7 || ie[at + 1] < 6) continue;
            const uint8_t *code = ie + at + 2;
            // XX and ZZ are no countries.
            if (!letter(code[0]) || !letter(code[1]) || (code[0] == code[1] && (code[0] == 'X' || code[0] == 'Z'))) return;
            for (auto &v : votes) {
                if (v.networks && (v.code[0] != code[0] || v.code[1] != code[1])) continue;
                v.code[0] = code[0]; v.code[1] = code[1];
                ++v.networks; ++networks;
                return;
            }
            return;
        }
    }
    // More than half of those that name one. Returns their number, 0 without an answer.
    unsigned answer(char (&out)[3]) const
    {
        for (const auto &v : votes) {
            if (2 * v.networks <= networks) continue;
            out[0] = char(v.code[0]); out[1] = char(v.code[1]); out[2] = 0;
            return v.networks;
        }
        return 0;
    }
};
} // namespace surface6

// SPDX-License-Identifier: BSD-2-Clause-Patent
// What a network says about itself: which kind of Wi-Fi it is and how wide its channel is, for the system's own displays (System Information, the menu with
// the option key). It has no part in the connection.
//
// Until 27.3-0.10.15 this was in X1EApple80211.cpp and knew neither Wi-Fi 7 nor how access points announce 160 MHz today: the width 2 of the VHT Operation
// element is deprecated, and they send 1 with a second centre eight channels from the first (IEEE 802.11-2020, table 9-275; Linux, ieee80211_chandef_vht_oper).
// A link of 2882 Mb/s was shown as 802.11ax with 80 MHz.
#pragma once
#include <stdint.h>

namespace surface6 {
struct WifiLink {
    // Apple80211's bits. 0x200 is what CoreWiFi of macOS 27.2.1 takes for faster than 0x100 (CWFFastestPHYMode, measured on a Mac).
    enum Width : uint32_t { W20 = 0x2, W40 = 0x4, W80 = 0x400, W160 = 0x800 };
    enum Kind : uint32_t { A = 0x2, G = 0x8, N = 0x10, Ac = 0x80, Ax = 0x100, Be = 0x200 };
    uint32_t kind, width;

    // IE: the elements of its beacon, LENGTH bytes. MHZ: its channel.
    static WifiLink of(const uint8_t *ie, unsigned length, uint32_t mhz)
    {
        bool n = false, ac = false, ax = false, be = false;
        unsigned wide = 0;                  // 20 MHz times two to the power of this
        const auto atLeast = [&wide](unsigned w) { if (w > wide) wide = w > 3 ? 3 : w; };       // no bit is known for 320 MHz
        for (unsigned at = 0; at + 2 <= length && at + 2 + ie[at + 1] <= length; at += 2u + ie[at + 1]) {
            const unsigned id = ie[at], size = ie[at + 1];
            const uint8_t *d = ie + at + 2;
            if (id == 45 && size >= 26) n = true;
            // HT Operation: the second channel's place (1 above, 3 below), and whether it may be used.
            else if (id == 61 && size >= 2) { if ((d[1] & 4) && (d[1] & 3)) atLeast(1); }
            else if (id == 191 && size >= 12) ac = true;
            // VHT Operation: 0 is 40 at most; 1 is 80, or more if there is a second centre; 2 and 3 are the old words for 160 and 80 + 80.
            else if (id == 192 && size >= 3) { if (d[0]) atLeast(d[0] > 1 || d[2] ? 3 : 2); }
            else if (id != 255 || !size) continue;
            else if (d[0] == 35) ax = true;
            else if (d[0] == 36 && size >= 7) {
                // HE Operation: the width in the 6 GHz band, behind two parts that may be missing.
                ax = true;
                const unsigned more = 7u + (d[2] & 0x40 ? 3 : 0) + (d[2] & 0x80 ? 1 : 0);
                if ((d[3] & 2) && more + 5 <= size) atLeast(d[more + 1] & 3);
            }
            else if (d[0] == 108) be = true;
            // EHT Operation: 0 to 4 for 20 to 320 MHz, if it says anything about it.
            else if (d[0] == 106 && size >= 6) { be = true; if ((d[1] & 1) && size >= 9) atLeast(d[6] & 7); }
        }
        static constexpr uint32_t widths[] = {W20, W40, W80, W160};
        const uint32_t kind = be ? Be : ax ? Ax : ac ? Ac : n ? N : mhz >= 5925 ? Ax : mhz >= 4900 ? A : G;
        return {kind, widths[wide]};
    }
};
} // namespace surface6

inline void parse_bss_phy_and_width(const uint8_t *ie, uint16_t ie_len, uint32_t mhz, uint32_t &phy_mode, uint32_t &width_flag)
{
    const auto l = surface6::WifiLink::of(ie, ie_len, mhz);
    phy_mode = l.kind;
    width_flag = l.width;
}

// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.0.2. When airportd is told that the radio's driver is there, and what
// the journal says of a boot's way to its network.
//
// airportd keeps a flag for each interface: set if the interface was there when
// airportd came, clear if it appeared later, until the driver's event 55 says
// "available". While it is clear every automatic join ends with error 37. The
// event was sent once, before en0 had its name, so airportd missed it whenever
// it came before en0: 33 of 58 boots, none of which joined a network. airportd
// does nothing more for an event that it already knows, so it is repeated.
#pragma once
#include <stdint.h>
namespace surface6 {
struct WifiNotice {
    static constexpr unsigned often = 1000, rarely = 5000, soon = 20000, late = 180000;   // ms
    uint64_t since = 0, next = 0;
    // UP: the system has switched en0 on, so it has its name. JOINING: it has
    // chosen a network, and with that it knows of the driver.
    bool due(uint64_t now, bool up, bool joining)
    {
        if (!up) { since = 0; return false; }
        if (!since) since = next = now ? now : 1;
        if (joining || now < next || now - since > late) return false;
        next = now + (now - since < soon ? often : rarely);
        return true;
    }
};

// Milliseconds and counts only. No names, addresses or channels.
struct WifiTimes {
    unsigned up, posts, error;              // en0 switched on; events 55, and the last failure
    unsigned join, link;                    // the first request to join, and the first link
    unsigned mac;                           // 1: the address is the one of every boot
    unsigned scans, channels, air, airMost; // on the air: how many, channels and time of the last, the longest
    unsigned asked, wait, waitMost;         // from the system's request to its end
    unsigned country, spared;               // scans for the country's code begun, and left out
    unsigned named, votes, networks, told;  // the code from the access points (WifiCountry.h): how often told to the card, by how many of
                                            // how many, and what the card said at last; no letters
    unsigned known, later;                  // the card has a country; notices of a scan's results after they were fetched
    unsigned begun, requested;              // when the scan and the request under way began, 0: none
    static void most(unsigned &v, unsigned x) { if (x > v) v = x; }
    void request(unsigned now) { if (!requested) requested = now ? now : 1; ++asked; }
    void answered(unsigned now)
    {
        if (!requested) return;
        wait = now - requested; most(waitMost, wait); requested = 0;
    }
    void air0(unsigned now, unsigned n) { begun = now ? now : 1; channels = n; }
    void air1(unsigned now)
    {
        if (!begun) return;
        ++scans; air = now - begun; most(airMost, air); begun = 0;
    }
};

// "=" and twelve hexadecimal digits, the form in which the radio's component
// takes an address (nw_board_mac). 0 if ADDRESS cannot be a station's.
inline unsigned wifiAddressText(const uint8_t *address, char (&out)[14])
{
    unsigned any = 0;
    for (unsigned i = 0; i < 6; ++i) any |= address[i];
    if (!any || (address[0] & 1)) return 0;
    out[0] = '=';
    for (unsigned i = 0; i < 12; ++i) out[1 + i] = "0123456789abcdef"[(address[i / 2] >> (i & 1 ? 0 : 4)) & 15];
    out[13] = 0;
    return 13;
}
} // namespace surface6

// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// WifiNotice.h against airportd as its code has it (_initInterface and
// _bsd_80211_event_callback): an interface that appears after airportd is
// unavailable until an event says otherwise, and nothing else changes that.
#include "../../drivers/wifi/WifiNotice.h"
#include <cassert>
#include <cstring>
using namespace surface6;

struct Boot { unsigned named, airportd, ready; };   // ms: en0 has its name; airportd runs; it listens for en0's events
// When a join may begin, 0: never. OLD: one event when the radio came on.
static unsigned joins(const Boot &b, bool old)
{
    WifiNotice notice;
    bool available = b.named <= b.airportd;
    const unsigned listens = b.airportd > b.named ? b.airportd : b.named + b.ready;
    unsigned posts = 0;
    for (unsigned now = 9000; now < 400000; now += 20) {
        const bool joining = available && now >= listens;
        const bool event = old ? now == 13000 : notice.due(now, now >= b.named, joining);
        posts += event;
        if (event && now >= listens) available = true;
        if (available && now >= listens) { assert(posts < 40); return now; }
    }
    return 0;
}
int main()
{
    // Two starts of the Surface (2026-12-28): 36.1 s and 40.1 s; airportd first, and en0 first.
    const Boot late{40050, 36150, 200}, early{37500, 40000, 0}, slow{36900, 36150, 7100};
    assert(!joins(late, true) && joins(early, true) && !joins(slow, true));
    assert(joins(late, false) && joins(late, false) <= 41300);
    assert(joins(early, false) == joins(early, true));
    assert(joins(slow, false) && joins(slow, false) <= 45100);
    // It ends: nobody has a network here. And begins anew when en0 is switched on again.
    WifiNotice n;
    unsigned posts = 0;
    for (unsigned now = 0; now < 3600000; now += 20) posts += n.due(now, true, false);
    assert(posts > 40 && posts < 60);
    assert(!n.due(3600000, false, false) && n.due(3600020, true, false));
    assert(!n.due(3601100, true, true) && n.due(3601120, true, false));

    WifiTimes t{};
    t.request(1000); t.request(1200); t.answered(8240); t.answered(9000);
    assert(t.asked == 2 && t.wait == 7240 && t.waitMost == 7240 && !t.requested);
    t.air1(5); assert(!t.scans);
    t.air0(1010, 3); t.air1(1300); t.air0(2000, 40); t.air1(2100);
    assert(t.scans == 2 && t.channels == 40 && t.air == 100 && t.airMost == 290);

    char text[14];
    const uint8_t mac[6] = {0x02, 0x1b, 0xc0, 0xff, 0x00, 0x9a};
    assert(wifiAddressText(mac, text) == 13 && !strcmp(text, "=021bc0ff009a"));
    const uint8_t none[6] = {}, group[6] = {1, 2, 3, 4, 5, 6};
    assert(!wifiAddressText(none, text) && !wifiAddressText(group, text));
}

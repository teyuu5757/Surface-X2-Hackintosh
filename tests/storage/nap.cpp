// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// How long the disk had nothing to do, and how much of that it is taken to have rested (drivers/storage/DiskNap.h).
#include "../../drivers/storage/DiskNap.h"
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <initializer_list>
using surface6::DiskNap;

int main()
{
    DiskNap n{};
    uint64_t now = 5000000;
    const auto pause = [&](uint64_t ms, unsigned light, unsigned deep) { n.rests(now); n.rests(now + 1000 * ms / 2); now += 1000 * ms; n.works(now, light, deep); n.works(now + 5, light, deep); };
    pause(40, 100, 1000); pause(99, 100, 1000);
    assert(n.pauses[0] == 2 && !n.lightUs && !n.deepUs);
    pause(600, 100, 1000);                                      // half a second lightly
    assert(n.pauses[1] == 1 && n.lightUs == 500000 && !n.deepUs);
    pause(5000, 100, 1000);                                     // 0.9 s lightly, and four deeply
    assert(n.pauses[2] == 1 && n.lightUs == 1400000 && n.deepUs == 4000000);
    pause(20000, 100, 0);                                       // lightly alone
    assert(n.pauses[3] == 1 && n.lightUs == 21300000 && n.deepUs == 4000000);
    pause(20000, 0, 0);                                         // not at all
    pause(3000, 0, 1000);                                       // a disk with a deep rest alone
    assert(n.lightUs == 21300000 && n.deepUs == 6000000);
    for (unsigned s : {4u, 4u, 3u, 0u, 9u}) n.heard(s);
    assert(n.asked == 5 && n.said[4] == 2 && n.said[3] == 1 && n.said[0] == 1 && n.said[1] == 1);
    // Somebody at the machine: for ten seconds after the last touch, also over the clock's round, and a touch may be a moment younger than the look.
    assert(!DiskNap::person(0, 5) && DiskNap::person(1000, 1000) && DiskNap::person(1010, 1000) && DiskNap::person(1000, 10999) && !DiskNap::person(1000, 11000) && !DiskNap::person(1000, 900000));
    assert(DiskNap::person(0xfffffff0u, 20) && !DiskNap::person(0xfffffff0u, 20000));
    DiskNap d{};
    assert(!d.isDeep(5000000, 1000)); d.rests(5000000); assert(!d.isDeep(5900000, 1000) && d.isDeep(6000000, 1000) && !d.isDeep(6000000, 0) && !d.isDeep(4000000, 1000));
    puts("PASS the disk's pauses");
}

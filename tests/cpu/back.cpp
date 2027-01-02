// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// drivers/cpu/BackWork.h: the time that threads in the background had of a core, as its own words say it, and as the driver reads it from elsewhere in the middle of a change.
#undef NDEBUG
#include <atomic>
#include <cassert>
#include <cstdio>
#include <thread>
#include "../../drivers/cpu/BackWork.h"

int main()
{
    static surface6::BackWork b;
    constexpr auto Front = surface6::BackWork::Front, Behind = surface6::BackWork::Behind, Utility = surface6::BackWork::Utility;
    constexpr unsigned round = 2;
    assert(!b.time(3, round, Behind, 1000));                        // nobody has said anything
    b.changed(3, round, Behind, 1000);
    assert(b.time(3, round, Behind, 1000) == 0 && b.time(3, round, Behind, 1400) == 400 && b.time(3, round, Behind, 900) == 0);     // it goes on; a clock that is a little behind is no harm
    b.changed(3, round, Behind, 1500);                        // the end of a time slice: the same thread goes on, and nothing begins anew
    assert(b.time(3, round, Behind, 1600) == 600);
    b.changed(3, round, Front, 2000);
    assert(b.time(3, round, Behind, 5000) == 1000);
    b.changed(3, round, Front, 2500);                       // from one to another in front, or to none
    b.changed(3, round, Behind, 3000); b.changed(3, round, Front, 3100);
    assert(b.time(3, round, Behind, 5000) == 1100 && !b.time(4, round, Behind, 5000));
    // The other kind has an account of its own, also right behind one in the background.
    b.changed(7, round, Behind, 1000); b.changed(7, round, Utility, 1300); b.changed(7, round, Behind, 1800); b.changed(7, round, Front, 1900);
    assert(b.time(7, round, Behind, 5000) == 400 && b.time(7, round, Utility, 5000) == 500);
    b.changed(7, round, Utility, 6000); assert(b.time(7, round, Utility, 6100) == 600 && b.time(7, round, Behind, 6100) == 400 && b.time(7, round + 2, Utility, 6100) == 500);
    // Another round: what was going on at the end of the last one is not known, so the time in between is not counted.
    b.changed(3, round, Behind, 6000);
    assert(b.time(3, round + 2, Behind, 9000) == 1100);
    b.changed(3, round + 2, Front, 9500); assert(b.time(3, round + 2, Behind, 9900) == 1100);
    b.changed(3, round + 2, Behind, 10000); assert(b.time(3, round + 2, Behind, 10050) == 1150);
    b.changed(12, round, Behind, 1); b.changed(~0u, round, Behind, 1);
    // A core that changes all the time and a driver that reads meanwhile: what it reads never goes back and is never more than the time there was.
    static std::atomic<uint64_t> clock{20000};
    static std::atomic<bool> over{false};
    const uint64_t begin = clock;
    std::thread core([] { for (unsigned k = 0; k < 400000; ++k) b.changed(5, 2, k & 1 ? Behind : Front, clock.fetch_add(3) + 3); over = true; });
    uint64_t last = 0, reads = 0;
    for (; !over || reads < 1000; ++reads) {
        const uint64_t now = clock, t = b.time(5, 2, Behind, now);
        assert(t + 3 >= last && t <= clock - begin + 3);    // the core may have gone on for long between the two looks at the clock, on a Mac that is busy
        last = t;
    }
    core.join();
    b.changed(5, 2, Front, clock);
    assert(b.time(5, 2, Behind, clock) == 3 * 199999);              // each time in the background took 3, and the last one has only just begun
    puts("work in the background: ok");
}

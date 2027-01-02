// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The rule for the refresh rate in the saver mode (userspace/rotation/Capper.h), with a system that takes its time, refuses, or is changed by hand.
#include "../../userspace/rotation/Capper.h"
#include <assert.h>
#include <stdio.h>

static Capper c;
static int shown, user;         // the mode now, and the one that the user has chosen
static uint64_t now;
static int asked;               // how often
static bool refuses;
static void look(int cap)
{
    const int before = c.before, what = capper_step(&c, cap, shown, now);
    if (!what) return;
    ++asked;
    if (!refuses) shown = what == kCapLower ? 90 : before;
    capper_seen(&c, shown, refuses);
}
static void run(int cap, unsigned seconds) { for (unsigned i = 0; i < 10 * seconds; ++i) { now += 100; look(cap); } }
static void begin(int hz) { c = (Capper){0}; shown = user = hz; asked = 0; refuses = false; run(0, 2); assert(!asked && shown == hz); }

int main(void)
{
    // In, and out again, as often as one likes.
    begin(120);
    for (int i = 1; i < 6; ++i) { run(90, 30); assert(shown == 90 && asked == 2 * i - 1); run(0, 30); assert(shown == 120 && asked == 2 * i); }
    // In and out at once.
    begin(120); look(90); look(0); look(90); look(0); run(0, 20); assert(shown == 120);
    // Whoever has 60 Hz keeps it; and an external display's rate is no matter.
    begin(60); run(90, 30); run(0, 30); assert(shown == 60 && !asked);
    // By hand while there is a limit: 120 stays, and 60; afterwards, too. The next time it is taken down again.
    begin(120); run(90, 5); shown = 120; run(90, 60); assert(shown == 120 && asked == 1); run(0, 30); assert(shown == 120 && asked == 1); run(90, 5); assert(shown == 90 && asked == 2);
    shown = 60; run(90, 30); run(0, 30); assert(shown == 60 && asked == 2);
    // 90 by hand, before or while there is a limit: nobody takes it away.
    begin(90); run(90, 30); run(0, 30); assert(shown == 90 && !asked);
    begin(60); look(90); shown = 120; run(90, 5); assert(shown == 120 && !asked);
    begin(120); run(90, 5); shown = 60; look(90); shown = 90; run(90, 5); run(0, 5); assert(shown == 90 && asked == 1);
    begin(120); refuses = true; look(90); shown = 60; look(90); shown = 120; run(90, 10); assert(asked == 1);
    begin(120); refuses = true; look(90); run(90, 12); refuses = false; shown = 90; run(90, 5); run(0, 5); assert(shown == 90 && asked == 3);
    begin(120); refuses = true; look(90); refuses = false; shown = 90; look(90); run(0, 5); assert(shown == 90 && asked == 1);
    begin(120); look(90); shown = 120; run(90, 10); assert(shown == 120 && asked == 1);
    // A change arrives after the limit has already changed again, in either direction.
    begin(120); assert(capper_step(&c, 90, shown, now) == kCapLower); look(0); shown = 90; run(0, 5); assert(shown == 120 && asked == 1);
    begin(120); run(90, 5); assert(capper_step(&c, 0, shown, now) == kCapBack); look(90); shown = 120; run(90, 5); assert(shown == 90 && asked == 2);
    // A missing property is not a removal of the limit.
    begin(120); run(90, 5); for (int i = 0; i < 5; ++i) { look(-1); look(90); } run(0, 5); assert(shown == 120 && asked == 2);
    begin(120); run(90, 5); shown = 60; look(-1); shown = 120; look(90); assert(shown == 120 && asked == 1);
    // The agent finds a limit before the screen is ready, with no second notification.
    begin(120); shown = 0; look(90); assert(capper_due(&c) > now);
    shown = 120; now = capper_due(&c); look(90); assert(shown == 90);
    shown = 0; now += kCapSeenWithin; look(90); assert(capper_due(&c) > now);
    // The system does not: three times, and then not before the limit is another one.
    begin(120); refuses = true; run(90, 120); assert(shown == 120 && asked == 3); run(0, 60); assert(asked == 3); refuses = false; run(90, 5); assert(shown == 90);
    refuses = true; run(0, 120); assert(shown == 90 && asked == 7); refuses = false; run(90, 5); run(0, 5); assert(shown == 120);
    // The driver could not hold 90 Hz and takes the limit back (RateDriver.h): the old mode again.
    begin(120); look(90); assert(shown == 90); run(0, 5); assert(shown == 120 && asked == 2);
    // No display for a while.
    begin(120); shown = 0; run(90, 30); assert(!asked); shown = 120; run(90, 5); assert(shown == 90);
    // Nothing to wait for when all is as it should be.
    assert(!capper_due(&c));
    puts("PASS");
}

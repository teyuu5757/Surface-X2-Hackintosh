// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The look at the battery while the machine sleeps (drivers/battery/SleepLook.h): the kernel's loop asks every 50 ms, and here the battery, the charger and the SAM do what they like meanwhile.
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <initializer_list>
#include "../../drivers/battery/SleepLook.h"
using charge::SleepLook;

constexpr uint64_t hz = 19200000, poll = hz / 20;
static uint64_t now = 77;
static SleepLook::Reading says;
static unsigned asked;
static uint64_t costs;              // what one question takes

struct Night { SleepLook::Answer end; double seconds; unsigned asked; };
// Until it wakes, or for so many seconds. EACH is called at every look of the kernel, with the seconds that have gone.
template<class Each> static Night night(SleepLook &s, double seconds, unsigned every, unsigned limit, Each each)
{
    const uint64_t from = now;
    asked = 0;
    for (;;) {
        const double gone = double(now - from) / hz;
        if (gone > seconds) return {SleepLook::Stay, gone, asked};
        each(gone);
        const auto got = s.look([] { return now; }, hz, every, limit, [] { ++asked; now += costs; return says; });
        if (got) return {got, double(now - from) / hz, asked};
        now += poll;
    }
}

int main()
{
    const auto nothing = [](double) {};
    for (const uint64_t cost : {hz / 500, hz / 2}) for (const uint64_t start : {uint64_t(0), uint64_t(1) << 45}) {
        now = start;
        costs = cost;
        SleepLook s;
        // A night on the battery: the first look after two seconds, then one every five minutes, and nobody is woken.
        says = {true, false, 60};
        Night n = night(s, 8 * 3600, 300, 5, nothing);
        assert(!n.end && n.asked >= 95 && n.asked <= 97 && s.sleeps == 1 && s.looks == n.asked && !s.misses && !s.said);
        // With a charger, however empty it is; the same for one percent more than the limit, and if nobody is to be woken for it.
        now += 30 * hz;
        says = {true, true, 0};
        assert(!night(s, 3600, 300, 5, nothing).end && s.sleeps == 2);
        now += 30 * hz;
        says = {true, false, 6};
        assert(!night(s, 3600, 300, 5, nothing).end);
        now += 30 * hz;
        says = {true, false, 1};
        assert(!night(s, 3600, 300, 0, nothing).end);
        // Nearly empty from the beginning: after two seconds, by three answers.
        now += 30 * hz;
        n = night(s, 3600, 300, 5, nothing);
        assert(n.end == SleepLook::Low && n.asked == 3 && n.seconds > 1.9 && n.seconds < 4 && s.said == SleepLook::Low && s.found.percent == 1);
        // It runs down by one percent in six minutes: found before another one is gone.
        now += 30 * hz;
        assert(!s.look([] { return now; }, hz, 300, 5, [] { return says; }) && s.said == SleepLook::Stay);      // the next sleep knows nothing of it
        now += 30 * hz;
        n = night(s, 100000, 300, 5, [](double gone) { says = {true, false, 30 - unsigned(gone / 360)}; });
        assert(n.end == SleepLook::Low && s.found.percent == 5 && n.seconds > 25 * 360 && n.seconds < 25 * 360 + 310);
        // A charger that is put in between two of the three answers.
        now += 30 * hz;
        n = night(s, 290, 300, 5, [](double) { says = {true, asked == 2, 5}; });
        assert(!n.end && asked == 3);
        // And one that is taken out at night.
        now += 30 * hz;
        n = night(s, 3600, 300, 5, [](double gone) { says = {true, gone < 1000, 4}; });
        assert(n.end == SleepLook::Low && n.seconds > 1000 && n.seconds < 1310);
        // The SAM has nothing to say, or the driver's thread was cut off in the middle of a question: some misses do not matter, seven minutes without an answer wake the system, and not before.
        now += 30 * hz;
        says = {};
        const unsigned missed = s.misses;
        n = night(s, 3600, 300, 5, nothing);
        assert(n.end == SleepLook::Blind && n.seconds > 419 && n.seconds < 427 && n.asked > 50 && s.misses == missed + n.asked && s.said == SleepLook::Blind);
        now += 30 * hz;
        n = night(s, 7200, 300, 5, [](double gone) { says = {gone < 2050 || gone > 2200, false, 50}; });
        assert(!n.end);
        // For a trial: every ten seconds.
        now += 30 * hz;
        says = {true, false, 50};
        n = night(s, 61, 10, 5, nothing);
        assert(!n.end && n.asked >= 6 && n.asked <= 7);
        now += 30 * hz;
        n = night(s, 100, 10, 100, nothing);
        assert(n.end == SleepLook::Low && n.seconds < 4);
    }
    puts("PASS the battery in a sleep: a look every five minutes, woken for an empty one and for a silent SAM, and for nothing else");
}

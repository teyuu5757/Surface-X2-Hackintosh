// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// platform/InputSign.h: the word is always written, and the processors' driver is woken only while it has lowered something, twenty times a second at the most; so is the disk's while
// the disk may be in its deep rest.
#undef NDEBUG
#include "../../platform/InputSign.h"
#include <cassert>
#include <cstdio>
volatile uint32_t surface_clock_wanted;
static unsigned woken, disks;
static const int disk = 0;
void thread_wakeup(void *event) { if (event == &disk) { ++disks; return; } assert(event == const_cast<uint32_t *>(&surface_clock_wanted) && surface_clock_wanted >> 30 & 1); ++woken; }
using namespace surface6;
int main()
{
    static Shared s{};
    InputSign::give(nullptr, 5);
    InputSign::give(&s, 1000); assert(s.inputAt == 1000 && !woken && !surface_clock_wanted);
    s.calm = 1;
    InputSign::give(&s, 1049); assert(s.inputAt == 1000 && !woken);
    surface_clock_wanted = 5;
    InputSign::give(&s, 1050); assert(s.inputAt == 1050 && woken == 1 && surface_clock_wanted == (5u | 1u << 30));
    for (unsigned t = 2000; t < 3000; t += 8) InputSign::give(&s, t);
    assert(woken > 15 && woken <= 21);
    InputSign::give(&s, 0); assert(s.inputAt);                  // the clock has gone round: never the word for "nobody yet"
    s.calm = 0; s.diskSleeps = &disk;
    const unsigned had = woken;
    for (unsigned t = 50000; t < 51000; t += 8) InputSign::give(&s, t);
    assert(woken == had && disks > 15 && disks <= 21);
    s.diskSleeps = nullptr; InputSign::give(&s, 60000); assert(disks <= 21 && s.inputAt == 60000);
    puts("input sign: ok");
}

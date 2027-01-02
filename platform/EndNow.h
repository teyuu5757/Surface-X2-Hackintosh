// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Switches the machine off in good order, without a program of the system: for a battery that is nearly empty. It is the kernel's own part of
// every shutdown (bsd/kern/kern_shutdown.c): all programs are asked to end and get three seconds, everything is written and every volume
// unmounted, and then come the drivers' notices and SurfaceOff.cpp as always. What the system does before that when somebody chooses "Shut
// Down" is left out: no program can ask whether something is to be saved.
//
// It must be a thread of its own. The driver of the SAM has to go on, since it tells the SAM at the very end (SurfaceSAM::ending).
// tests/system/run_internal.py off WORK empty: the same call in the emulator, in a whole system.
#pragma once
#include <IOKit/IOLib.h>
#include <kern/thread.h>
#include <sys/reboot.h>

extern "C" int reboot_kernel(int how, char *message);

namespace surface6 {
// HOW: RB_HALT for off, RB_AUTOBOOT to start again (a version on trial that nobody has confirmed, SurfaceOff.cpp). SECONDS: how long to wait first, three at the least for the journal. Since 27.3-1.1.21 a program
// of the system is asked before an empty battery ends it (SurfaceSAM::end), and gets this time; SOONER: it has none to do it. Once for each driver.
struct EndWish { int how; unsigned seconds; const bool *sooner; };
inline bool endNow(int how = RB_HALT, unsigned seconds = 3, const bool *sooner = nullptr)
{
    static EndWish wish;
    wish = {how, seconds, sooner};
    thread_t t;
    if (kernel_thread_start([](void *what, wait_result_t) {
            const auto [how, seconds, sooner] = *static_cast<const EndWish *>(what);
            static char empty[] = "the battery is empty", trial[] = "nobody has confirmed this version";
            for (unsigned i = 0; i < seconds && (i < 3 || !sooner || !__atomic_load_n(sooner, __ATOMIC_ACQUIRE)); ++i) IOSleep(1000);
            (void)reboot_kernel(how, how == RB_HALT ? empty : trial);       // comes back only when the system is ending already
            thread_terminate(current_thread());
        }, &wish, &t) != KERN_SUCCESS) return false;
    thread_deallocate(t);
    return true;
}
} // namespace surface6

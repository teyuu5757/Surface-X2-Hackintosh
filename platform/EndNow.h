// SPDX-License-Identifier: MIT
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
inline bool endNow()
{
    thread_t t;
    if (kernel_thread_start([](void *, wait_result_t) {
            IOSleep(3000);      // for the journal
            static char why[] = "the battery is empty";
            (void)reboot_kernel(RB_HALT, why);      // comes back only when the system is ending already
            thread_terminate(current_thread());
        }, nullptr, &t) != KERN_SUCCESS) return false;
    thread_deallocate(t);
    return true;
}
} // namespace surface6

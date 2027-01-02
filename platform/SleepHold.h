// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-1.1.21. Why the machine must not sleep now. The system has a way for drivers to say so, and nothing of it is ours: with this kind of hold the display may go out, and the processors go on
// (IOPMrootDomain::createPMAssertion, kIOPMDriverAssertionCPUBit). "pmset -g assertions" names each one that is held, under "Kernel Assertions". The moment the last one is gone the system goes to sleep, if that
// was wanted meanwhile.
//
// Two are there from the start on: nobody looks after the battery in a sleep yet (SurfaceSAM.cpp lets go of it, ../drivers/battery/SleepLook.h), and a version on trial that nobody has confirmed yet
// (SurfaceOff.cpp). Both are made by SurfaceOff.cpp, which is always there: what never comes up never lets go either, and then the machine does not sleep.
#pragma once
#include <IOKit/IOService.h>
#include <IOKit/pwr_mgt/IOPM.h>
#include <IOKit/pwr_mgt/RootDomain.h>

namespace surface6 {
struct SleepHold {
    // WHY: text that stays. 0: there is none, and nobody can let go of it.
    static uint64_t make(IOService *owner, bool on, const char *why)
    {
        auto *root = IOService::getPMRootDomain();
        return root ? root->createPMAssertion(kIOPMDriverAssertionCPUBit, on ? kIOPMDriverAssertionLevelOn : kIOPMDriverAssertionLevelOff, owner, why) : 0;
    }
    static bool set(uint64_t which, bool on)
    {
        auto *root = IOService::getPMRootDomain();
        return root && which && root->setPMAssertionLevel(which, on ? kIOPMDriverAssertionLevelOn : kIOPMDriverAssertionLevelOff) == kIOReturnSuccess;
    }
};
} // namespace surface6

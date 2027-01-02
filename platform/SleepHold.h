// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-1.1.21. Why the machine must not sleep now. The system has a way for drivers to say so, and nothing of it is ours (IOPMrootDomain::createPMAssertion): the display may go out, and the system does not go
// to sleep by itself (kIOPMDriverAssertionPreventSystemIdleSleepBit) nor by somebody's wish (kIOPMDriverAssertionCPUBit: the processors go on behind a dark display). "pmset -g assertions" names each one that is
// held, under "Kernel Assertions". With the last one gone the system sleeps as on any Mac.
//
// Two are there from the start on: nobody looks after the battery in a sleep yet (SurfaceSAM.cpp lets go of it, ../drivers/battery/SleepLook.h), and a version on trial that nobody has confirmed yet
// (SurfaceOff.cpp). Both are made by SurfaceOff.cpp, which is always there: what never comes up never lets go either, and then the machine does not sleep. The third is an external disk that is in use.
#pragma once
#include <IOKit/IOService.h>
#include <IOKit/pwr_mgt/IOPM.h>
#include <IOKit/pwr_mgt/RootDomain.h>

namespace surface6 {
struct SleepHold {
    static constexpr auto both = kIOPMDriverAssertionCPUBit | kIOPMDriverAssertionPreventSystemIdleSleepBit;
    // WHY: text that stays. 0: there is none, and nobody can let go of it.
    static uint64_t make(IOService *owner, bool on, const char *why)
    {
        auto *root = IOService::getPMRootDomain();
        return root ? root->createPMAssertion(both, on ? kIOPMDriverAssertionLevelOn : kIOPMDriverAssertionLevelOff, owner, why) : 0;
    }
    static bool set(uint64_t which, bool on)
    {
        auto *root = IOService::getPMRootDomain();
        return root && which && root->setPMAssertionLevel(which, on ? kIOPMDriverAssertionLevelOn : kIOPMDriverAssertionLevelOff) == kIOReturnSuccess;
    }
    // Whether anybody holds the processors, a driver of the system's too.
    static bool held()
    {
        auto *root = IOService::getPMRootDomain();
        return !root || root->getPMAssertionLevel(kIOPMDriverAssertionCPUBit) == kIOPMDriverAssertionLevelOn;
    }
    // Whether somebody uses a disk outside the machine, on USB or Thunderbolt: a volume of it is mounted, or a program has opened the disk itself. What such a disk does when the machine sleeps with something
    // not yet written is not known: no sleep has been tried with one, and until that has been done with a disk that nobody misses there is none (the user's rule: nothing may get lost). The system's own words
    // are read: IOMedia's "Open", and "External" of the disk that it belongs to, in IOKit's tree above it; the volumes of a container have both, too. Some thirty entries.
    static bool diskInUse()
    {
        auto *match = IOService::serviceMatching("IOMedia");
        auto *all = match ? IOService::getMatchingServices(match) : nullptr;
        OSSafeReleaseNULL(match);
        bool used = false;
        for (OSObject *one; all && !used && (one = all->getNextObject());) {
            auto *media = OSDynamicCast(IOService, one);
            OSObject *open = media ? media->copyProperty("Open") : nullptr;
            OSObject *how = open == kOSBooleanTrue ? media->copyProperty("Protocol Characteristics", gIOServicePlane) : nullptr;
            auto *dictionary = OSDynamicCast(OSDictionary, how);
            auto *where = dictionary ? OSDynamicCast(OSString, dictionary->getObject("Physical Interconnect Location")) : nullptr;
            used = where && (where->isEqualTo("External") || where->isEqualTo("Internal/External"));
            OSSafeReleaseNULL(open);
            OSSafeReleaseNULL(how);
        }
        OSSafeReleaseNULL(all);
        return used;
    }
};
} // namespace surface6

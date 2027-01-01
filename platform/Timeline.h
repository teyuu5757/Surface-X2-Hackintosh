// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// rc28. When the parts of the system got ready, in milliseconds of uptime. Each
// driver notes its own points, the first time only, as a number at the resource
// service, where the SAM's worker reads them for its journal. No driver waits
// for another to do so.
#pragma once
#include <IOKit/IOService.h>
#include <kern/clock.h>

namespace surface6 {
inline uint64_t uptimeUs()
{
    uint64_t t, ns;
    clock_get_uptime(&t);
    absolutetime_to_nanoseconds(t, &ns);
    return ns / 1000;
}
// It begins again after 49.7 days: for differences only. A moment to come, or a time that is kept in 64 bits, is for uptimeUs() (tests/platform/test_clocks.py).
inline unsigned uptimeMs() { return unsigned(uptimeUs() / 1000); }
// NAME: "SurfaceAt" and one of the fields of the journal's timeline line.
inline void milestone(const char *name)
{
    auto *r = IOService::getResourceService();
    if (!r) return;
    OSObject *known = r->copyProperty(name);
    if (!known) r->setProperty(name, uptimeMs(), 32);
    OSSafeReleaseNULL(known);
}
} // namespace surface6

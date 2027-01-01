// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// rc28. What the drivers of this machine have in common, kept by one small
// driver that starts before all of them (SurfacePlatform.cpp): what the loader
// handed over, and the clocks that several devices share. A driver finds it by
// name and calls it as IOKit services call each other.
#pragma once
#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <libkern/c++/OSNumber.h>
#include "ClockVotes.h"
#include "LogStore.h"
#include "Shared.h"
#include "handoff/WifiRam.h"

namespace surface6 {
struct PlatformClient {
    static constexpr const char *mapCall = "SurfacePlatformMap", *clockCall = "SurfacePlatformClocks",
                          *logCall = "SurfacePlatformLog", *drainCall = "SurfacePlatformLines",
                          *shareCall = "SurfacePlatformShared";
    IOService *service = nullptr;

    // Never from start(): it may wait.
    bool find(unsigned seconds)
    {
        if (service) return true;
        auto *match = IOService::serviceMatching("SurfacePlatform");
        if (!match) return false;
        service = seconds ? IOService::waitForMatchingService(match, uint64_t(seconds) * 1000000000ULL)
                          : IOService::copyMatchingService(match);
        match->release();
        return service != nullptr;
    }
    bool map(M6Ram *out) const { return copyMap(service, out); }
    static bool copyMap(IOService *from, M6Ram *out)
    {
        unsigned size = sizeof(*out);
        return from && from->callPlatformFunction(mapCall, false, out, &size, nullptr, nullptr) == kIOReturnSuccess;
    }
    bool take(ClockVotes::Owner owner) const { return clocks(owner, true); }
    void drop(ClockVotes::Owner owner) const { clocks(owner, false); }
    // rc31. One line for the journal of the tablet (diagnostics/SurfaceJournal.cpp),
    // from any thread that may block. It never waits for a disk.
    void line(const char *format, ...) const __attribute__((noinline, format(printf, 2, 3)))
    {
        char text[512];
        va_list ap;
        va_start(ap, format);
        int n = vsnprintf(text, sizeof(text), format, ap);
        va_end(ap);
        if (!service || n <= 0 || unsigned(n) >= sizeof(text)) return;
        unsigned bytes = unsigned(n);
        service->callPlatformFunction(logCall, false, text, &bytes, nullptr, nullptr);
    }
    // Whole lines into OUT. Returns their bytes; DROPPED counts since the start.
    unsigned drain(char *out, unsigned room, unsigned &dropped) const
    {
        return service && service->callPlatformFunction(drainCall, false, out, &room, &dropped, nullptr) ==
               kIOReturnSuccess ? room : 0;
    }
    // 27.3-0.0.4: stays valid, since the platform's driver never leaves. Null without one.
    Shared *shared() const
    {
        Shared *at = nullptr;
        return service && service->callPlatformFunction(shareCall, false, &at, nullptr, nullptr, nullptr) ==
               kIOReturnSuccess ? at : nullptr;
    }
    void close() { OSSafeReleaseNULL(service); }
private:
    bool clocks(unsigned owner, bool on) const
    {
        return service && service->callPlatformFunction(clockCall, false, reinterpret_cast<void *>(uintptr_t(owner)),
            reinterpret_cast<void *>(uintptr_t(on)), nullptr, nullptr) == kIOReturnSuccess;
    }
};

// A number that a driver has left at the resource service, 0 if none.
inline uint64_t numberResource(const char *key)
{
    auto *r = IOService::getResourceService();
    OSObject *v = r ? r->copyProperty(key) : nullptr;
    auto *n = OSDynamicCast(OSNumber, v);
    const uint64_t value = n ? n->unsigned64BitValue() : 0;
    OSSafeReleaseNULL(v);
    return value;
}
} // namespace surface6

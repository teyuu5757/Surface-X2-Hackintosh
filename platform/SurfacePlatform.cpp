// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// rc28, Surface 2076 only. The first driver of this machine to start. It reads
// what the loader left in memory before a driver that owns those pages starts,
// and is the only one to change the clock votes that devices share. It starts no
// device, and nothing that the boot disk needs depends on it.
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <IOKit/IOPlatformExpert.h>
#include <kern/clock.h>
#include <mach/kmod.h>
#include <pexpert/pexpert.h>
#define SURFACE_PLATFORM 1
#include "Platform.h"
#include "Timeline.h"
#include "Window.h"
#define M61_KERNEL
#include "acpi/TabletAcpi.h"
#undef M61_KERNEL
#include "handoff/ProbeKernel.h"

class SurfacePlatform : public IOService {
    OSDeclareDefaultStructors(SurfacePlatform)
public:
    bool start(IOService *provider) override;
    void free() override;
    using IOService::callPlatformFunction;
    IOReturn callPlatformFunction(const OSSymbol *name, bool wait, void *a, void *b, void *c, void *d) override;
private:
    void read();
    IOLock *lock;
    M6Ram *map;                     // sealed by the loader, never changed here
    surface6::Window gcc;
    surface6::ClockVotes votes;
    IOLock *logLock;
    surface6::LogStore log;
    surface6::Shared shared;            // zero from OSObject's allocation
};
OSDefineMetaClassAndStructors(SurfacePlatform, IOService)

// The conditions are those under which the loader fills the pages.
void SurfacePlatform::read()
{
    using P = surface6::ProbeMemory;
    const unsigned board = P::arg("m6-board"), pci = P::arg("m6-pci"), fabric = P::arg("m6-map"),
                   window = P::arg("m6-win"), net = P::arg("m6-net"), session = P::arg("m66-id");
    if (!session || (board & ~0x0101ffffu) || !M6Has(board, M6_PCI) || (fabric & 31) != 31 || (pci & 0xffff) != 0x3804 ||
        (net & 0x300040) != 0x100000 || (net & 15) < 6) return;
    auto *p = IONewZero(P, 1);      // two records of 1 KiB: not on this stack
    if (!p) return;
    M66Word *v = p->pair[1].v;
    v[M66_session] = session;
    v[M66_efi_crc] = P::arg("m66-crc");
    if (p->handoff(window) && p->pair[0].v[M66_session]) {
        map = p->ram;
        p->ram = nullptr;
    }
    p->releaseMaps();
    IODelete(p, P, 1);
}

bool SurfacePlatform::start(IOService *provider)
{
    unsigned enabled = 0, mode = 0;
    if (!IOService::start(provider) ||
        !PE_parse_boot_argn("surface-m61", &enabled, sizeof(enabled)) || enabled != 1 ||
        !PE_parse_boot_argn("surface-m5", &mode, sizeof(mode)) || mode != 6) return false;
    lock = IOLockAlloc();
    logLock = IOLockAlloc();
    if (!lock || !logLock) return false;
    log.text = static_cast<char *>(IOMallocData(surface6::LogStore::size));  // without it lines are counted, not kept
    surface6::milestone("SurfaceAtPlatform");
    read();
    setProperty("LoaderMap", map ? kOSBooleanTrue : kOSBooleanFalse);
    IOLog("Surface platform ready, loader map %s\n", map ? "read" : "absent");
    registerService();
    return true;
}

void SurfacePlatform::free()
{
    gcc.close();
    if (map) IOFreeData(map, sizeof(*map));
    if (log.text) IOFreeData(log.text, surface6::LogStore::size);
    if (lock) IOLockFree(lock);
    if (logLock) IOLockFree(logLock);
    IOService::free();
}

IOReturn SurfacePlatform::callPlatformFunction(const OSSymbol *name, bool wait, void *a, void *b, void *c, void *d)
{
    if (name && name->isEqualTo(surface6::PlatformClient::mapCall)) {
        if (!a || !b || c || d || *static_cast<unsigned *>(b) != sizeof(M6Ram)) return kIOReturnBadArgument;
        if (!map) return kIOReturnNotReady;
        memcpy(a, map, sizeof(*map));
        return kIOReturnSuccess;
    }
    if (name && name->isEqualTo(surface6::PlatformClient::clockCall)) {
        const auto owner = unsigned(reinterpret_cast<uintptr_t>(a));
        if (c || d || owner >= surface6::ClockVotes::Owners) return kIOReturnBadArgument;
        IOReturn result = kIOReturnNotReady;
        IOLockLock(lock);
        if (!gcc.data && !gcc.open(0x162000, 4096, true)) gcc.close();
        if (gcc.data) {
            result = kIOReturnSuccess;
            if (!b) votes.drop(gcc, owner);
            else if (!votes.take(gcc, owner)) result = kIOReturnBusy;
        }
        IOLockUnlock(lock);
        return result;
    }
    if (name && name->isEqualTo(surface6::PlatformClient::logCall)) {
        if (!a || !b || c || d) return kIOReturnBadArgument;
        IOLockLock(logLock);
        const bool kept = log.add(static_cast<const char *>(a), *static_cast<unsigned *>(b));
        IOLockUnlock(logLock);
        return kept ? kIOReturnSuccess : kIOReturnNoSpace;
    }
    if (name && name->isEqualTo(surface6::PlatformClient::drainCall)) {
        if (!a || !b || !c || d) return kIOReturnBadArgument;
        auto &room = *static_cast<unsigned *>(b);
        IOLockLock(logLock);
        room = log.take(static_cast<char *>(a), room);
        *static_cast<unsigned *>(c) = log.dropped;
        IOLockUnlock(logLock);
        return kIOReturnSuccess;
    }
    if (name && name->isEqualTo(surface6::PlatformClient::shareCall)) {
        if (!a || b || c || d) return kIOReturnBadArgument;
        *static_cast<surface6::Shared **>(a) = &shared;
        return kIOReturnSuccess;
    }
    return IOService::callPlatformFunction(name, wait, a, b, c, d);
}

extern "C" kern_return_t surface_platform_start(kmod_info_t *, void *) { return KERN_SUCCESS; }
extern "C" kern_return_t surface_platform_stop(kmod_info_t *, void *) { return KERN_FAILURE; }

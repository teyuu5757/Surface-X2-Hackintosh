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
#include "Evidence.h"
#include "MoreBoard.h"
#include "CacheSwitch.h"
#include "EnergySwitch.h"
#include "LinkSwitch.h"
#include "RailSwitch.h"
#include "DarkSwitch.h"
#include "HardBoard.h"
#include "SupplyStep.h"
#include "ModeSwitch.h"

class SurfacePlatform : public IOService {
    OSDeclareDefaultStructors(SurfacePlatform)
public:
    bool start(IOService *provider) override;
    void free() override;
    void more();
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
    surface6::CacheBoard cache;         // so is this
    surface6::EnergyBoard energy;       // and this
    surface6::LinkBoard links;          // and this
    IOLock *supplyLock;
    surface8::HardBoard *power;         // from the first question for the supply on
    surface6::SupplyStep step;
    unsigned noStep;
    unsigned supply(bool low);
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
    cache.guard = IOLockAlloc();
    energy.guard = IOLockAlloc();
    links.guard = IOLockAlloc();
    if (!lock || !logLock || !cache.guard || !energy.guard || !links.guard) return false;
    surface6::CacheSwitch::board = &cache;
    sysctl_register_oid(&surface6::sysctl__debug_surface_cache);
    surface6::ModeSwitch::shared = &shared;
    sysctl_register_oid(&surface6::sysctl__debug_surface_mode);
    surface6::DarkSwitch::shared = &shared;
    sysctl_register_oid(&surface6::sysctl__debug_surface_dark_calm);
    surface6::EnergySwitch::board = &energy;
    sysctl_register_oid(&surface6::sysctl__debug_surface_power);
    surface6::LinkSwitch::board = &links;
    sysctl_register_oid(&surface6::sysctl__debug_surface_links);
    surface6::RailSwitch::guard = IOLockAlloc();                    // without it that one question has no answer
    supplyLock = IOLockAlloc();                                     // nor this
    sysctl_register_oid(&surface6::sysctl__debug_surface_rails);
    log.text = static_cast<char *>(IOMallocData(surface6::LogStore::size));  // without it lines are counted, not kept
    surface6::milestone("SurfaceAtPlatform");
    read();
    setProperty("LoaderMap", map ? kOSBooleanTrue : kOSBooleanFalse);
    IOLog("Surface platform ready, loader map %s\n", map ? "read" : "absent");
    registerService();
    // 27.3-1.0.1. Nobody waits for it.
    if (map) (void)surface6::launch<SurfacePlatform, &SurfacePlatform::more>(this);
    return true;
}

// The memory beside the window (MoreMemory.h), as the start's tree names it for the kernel.
void SurfacePlatform::more()
{
    uint64_t word[4]{}, window[2]{};
    auto *chosen = IORegistryEntry::fromPath("/chosen", gIODTPlane);
    if (!chosen) return;
    const auto read = [&](const char *key, void *to, unsigned bytes) {
        auto *p = OSDynamicCast(OSData, chosen->getProperty(key));
        const bool fits = p && p->getLength() && p->getLength() <= bytes && !(p->getLength() % 8);
        if (fits) memcpy(to, p->getBytesNoCopy(), p->getLength());
        return fits;
    };
    const bool known = read("surface-memory-beside", word, sizeof(word)) && read("dram-base", window, 8) && read("dram-size", window + 1, 8);
    chosen->release();
    if (!known || !window[0] || !window[1]) return;
    const surface6::Beside::Piece pieces[2] = {{word[0], word[0] + word[1]}, {word[2], word[2] + word[3]}};
    surface6::haveMore(map, pieces, window[0] & ~uint64_t((2u << 20) - 1), window[0] + window[1],
        [&] { return surface6::Shared::read(shared.frames) != 0; },
        [&](const char *text) {
            surface6::PlatformClient me;
            me.service = this;
            me.line("Surface M64 memory %s\n", text);
        },
        [&](const char *text) {
            surface6::PlatformClient me;
            me.service = this;
            me.line("Surface M64 beside %s\n", text);
        });
}

void SurfacePlatform::free()
{
    gcc.close();
    if (map) IOFreeData(map, sizeof(*map));
    if (log.text) IOFreeData(log.text, surface6::LogStore::size);
    if (lock) IOLockFree(lock);
    if (logLock) IOLockFree(logLock);
    // This driver never leaves once it has started; where its start fails nobody knows of the cache yet.
    if (cache.guard && surface6::CacheSwitch::board != &cache) IOLockFree(cache.guard);
    if (energy.guard && surface6::EnergySwitch::board != &energy) IOLockFree(energy.guard);
    if (links.guard && surface6::LinkSwitch::board != &links) IOLockFree(links.guard);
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
    if (name && name->isEqualTo(surface6::PlatformClient::cacheCall)) {
        if (!a || b || c || d) return kIOReturnBadArgument;
        cache.ask(*static_cast<surface6::CacheAsk *>(a));
        return kIOReturnSuccess;
    }
    if (name && name->isEqualTo(surface6::PlatformClient::supplyCall)) {
        if (!a || !b || !c || d || !supplyLock) return kIOReturnBadArgument;
        IOLockLock(supplyLock);
        *static_cast<unsigned *>(b) = supply(*static_cast<bool *>(a));
        *static_cast<unsigned *>(c) = step.level;
        IOLockUnlock(supplyLock);
        return kIOReturnSuccess;
    }
    return IOService::callPlatformFunction(name, wait, a, b, c, d);
}

// The box for votes and the names' table are opened with the first question, which comes long after the start.
unsigned SurfacePlatform::supply(bool low)
{
    using B = surface8::HardBoard;
    using Step = surface6::SupplyStep;
    if (!power) {
        auto *b = IONew(B, 1);
        auto *copy = static_cast<uint8_t *>(IOMallocData(Step::databaseBytes));
        noStep = Step::NoBoard;
        if (b) {
            *b = {};
            if (copy && b->open(1u << B::Rsc | 1u << B::CmdDb, 16384)) {
                for (unsigned i = 0; i < Step::databaseBytes; i += 4) { const uint32_t w = b->get(B::CmdDb, i); __builtin_memcpy(copy + i, &w, 4); }
                noStep = step.find(copy);
                b->hide(B::CmdDb);
            }
        }
        if (copy) IOFreeData(copy, Step::databaseBytes);
        if (!b) return noStep;
        power = b;                      // for good, also without a step: then it is not looked for again
    }
    static_assert(Step::Answer == surface6::PlatformClient::unanswered, "the same word");
    return noStep ? noStep : step.set(*power, low);
}

extern "C" kern_return_t surface_platform_start(kmod_info_t *, void *) { return KERN_SUCCESS; }
extern "C" kern_return_t surface_platform_stop(kmod_info_t *, void *) { return KERN_FAILURE; }

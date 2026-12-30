// SPDX-License-Identifier: BSD-2-Clause-Patent
// Shared pictures (IOSurface) and shared events in the kernel, as the neural engine's requests name them.
//
// The functions of the system and the form of the list of events are upstream's findings on 26C60 (Guoguang, eb4b443, X1ECdspService.cpp: AneEvents,
// handleBufImport, handleSurfaceRW; BSD-2-Clause-Patent). Not as there: a picture is not taken out of the system's own table by its place in
// memory, but asked for by IOSurfaceRoot::lookupSurface as the program that names it, so that a program gets at nothing that it does not have.
#pragma once
#include <IOKit/IOSubMemoryDescriptor.h>
#include <kern/clock.h>
#include <sys/proc.h>
#include "NpuBoard.h"

class IOSurface;
class IOSurfaceRoot;
IOSurface *aneSurfaceLookup(IOSurfaceRoot *, uint32_t, task_t) __asm("__ZN13IOSurfaceRoot13lookupSurfaceEjP4task");
IOMemoryDescriptor *aneSurfaceMemory(const IOSurface *) __asm("__ZNK9IOSurface19getMemoryDescriptorEv");
uint64_t aneSurfaceBytes(const IOSurface *) __asm("__ZNK9IOSurface12getAllocSizeEv");
uint64_t aneSurfaceOffset(const IOSurface *) __asm("__ZNK9IOSurface13getBaseOffsetEv");
uint64_t aneSurfaceRow(const IOSurface *) __asm("__ZNK9IOSurface14getBytesPerRowEv");
uint64_t aneSurfaceHeight(const IOSurface *) __asm("__ZNK9IOSurface9getHeightEv");
uint32_t aneSurfacePlanes(const IOSurface *) __asm("__ZNK9IOSurface13getPlaneCountEv");
OSObject *aneEventRetain(task_t, uint32_t) __asm("__ZN20IOSurfaceSharedEvent14retainFromTaskEP4taskj");
uint64_t aneEventValue(const OSObject *) __asm("__ZNK20IOSurfaceSharedEvent17getCompletedValueEv");
void aneEventSignal(OSObject *, uint64_t) __asm("__ZN20IOSurfaceSharedEvent15signalCompletedEy");

namespace surface12 {
struct AneSurfaces {
    using Picture = IOSurface;
    static OSObject *object(Picture *p) { return reinterpret_cast<OSObject *>(p); }
    static void keep(Picture *p) { object(p)->retain(); }
    static void give(Picture *p) { object(p)->release(); }
    static IOSurfaceRoot *root()
    {
        static IOService *found;
        if (auto *r = __atomic_load_n(&found, __ATOMIC_ACQUIRE)) return reinterpret_cast<IOSurfaceRoot *>(r);
        OSDictionary *m = IOService::nameMatching("IOSurfaceRoot");
        IOService *r = m ? IOService::waitForMatchingService(m, 1000000000ULL) : nullptr, *none = nullptr;
        OSSafeReleaseNULL(m);
        if (r && !r->metaCast("IOSurfaceRoot")) { r->release(); r = nullptr; }
        if (r && !__atomic_compare_exchange_n(&found, &none, r, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) { r->release(); r = none; }
        return reinterpret_cast<IOSurfaceRoot *>(r);
    }
    // The picture that TASK knows by NUMBER, kept for the caller (lookupSurface keeps what it returns: seen in 26C60's own code); or none.
    static Picture *of(uint32_t number, task_t task)
    {
        IOSurfaceRoot *r = number ? root() : nullptr;
        return r ? aneSurfaceLookup(r, number, task) : nullptr;
    }
    // How much of the picture there is from its beginning on.
    static uint64_t room(const Picture *p)
    {
        const IOMemoryDescriptor *m = aneSurfaceMemory(p);
        const uint64_t all = m ? m->getLength() : 0, from = aneSurfaceOffset(p), bytes = aneSurfaceBytes(p);
        return from >= all ? 0 : bytes && bytes < all - from ? bytes : all - from;
    }
    // For the NPU: BYTES of it, or without a wish its rows, in whole pages.
    static NpuBoard::Pages pages(Picture *p, uint64_t bytes)
    {
        IOMemoryDescriptor *m = aneSurfaceMemory(p);
        const uint64_t all = m ? m->getLength() : 0, from = aneSurfaceOffset(p), there = from < all ? all - from : 0, row = aneSurfaceRow(p), rows = aneSurfaceHeight(p);
        if (!there || from & 4095) return {};
        if (!bytes || bytes > there) bytes = aneSurfacePlanes(p) <= 1 && row && rows && row <= there / rows ? row * rows : room(p);
        bytes = (bytes + 4095) & ~4095ull;
        if (!bytes || bytes > there || bytes > 1u << 30) return {};
        if (from || bytes < all) m = IOSubMemoryDescriptor::withSubRange(m, from, bytes, kIODirectionInOut); else m->retain();
        if (m && m->prepare(kIODirectionInOut) == kIOReturnSuccess) return {m, nullptr, bytes, false};
        OSSafeReleaseNULL(m);
        return {};
    }
    // BYTES from OFFSET on, to or from the calling program's memory, a part at a time: the kernel's addresses are few.
    static bool copy(Picture *p, uint64_t offset, uint64_t bytes, user_addr_t with, bool into)
    {
        constexpr uint64_t part = 8u << 20, page = 16384;
        IOMemoryDescriptor *m = aneSurfaceMemory(p);
        const uint64_t there = room(p);
        if (!m || offset > there || bytes > there - offset) return false;
        for (offset += aneSurfaceOffset(p); bytes;) {
            const uint64_t from = offset & ~(page - 1), n = bytes < part - (offset - from) ? bytes : part - (offset - from);
            IOMemoryMap *map = m->createMappingInTask(kernel_task, 0, kIOMapAnywhere, from, offset - from + n);
            if (!map) return false;
            auto *data = reinterpret_cast<uint8_t *>(map->getVirtualAddress() + (offset - from));
            // The graphics processor may have written it, or may be the next to read it.
            if (!into) NpuBoard::sync(data, n);
            const int rc = into ? copyin(with, data, size_t(n)) : copyout(data, with, size_t(n));
            if (into) NpuBoard::sync(data, n);
            map->release();
            if (rc) return false;
            offset += n;
            with += n;
            bytes -= n;
        }
        return true;
    }
};

// The events that a request waits for and those that it sets: two counts, then two lists of 64 entries of 48 bytes. The ones to be set are taken
// before the request goes out, for afterwards their names may mean something else.
struct AneEvents {
    static constexpr unsigned most = 64, bytes = 8 + 2 * most * 48;
    OSObject *event[most]{};
    uint64_t value[most]{};
    unsigned count = 0;
    ~AneEvents() { while (count) event[--count]->release(); }
    IOReturn take(uint64_t at, task_t task, unsigned ms)
    {
        uint32_t counts[2]{};
        if (!at) return kIOReturnSuccess;
        if (at > UINT64_MAX - bytes || copyin(at, counts, sizeof(counts))) return kIOReturnVMError;
        if (counts[0] > most || counts[1] > most) return kIOReturnBadArgument;
        const uint64_t from = NpuBoard::clock();
        for (unsigned i = 0; i < counts[0] + counts[1]; ++i) {
            const bool set = i >= counts[0];
            struct { uint32_t name, none; uint64_t value; } e{};
            if (copyin(at + 8 + (set ? most + i - counts[0] : i) * 48ull, &e, sizeof(e))) return kIOReturnVMError;
            OSObject *o = aneEventRetain(task, e.name);
            if (!o) return kIOReturnBadArgument;
            if (set) { event[count] = o; value[count++] = e.value; continue; }
            bool there;
            while (!(there = aneEventValue(o) >= e.value) && NpuBoard::clock() - from < ms * 1000ull) IOSleep(1);
            o->release();
            if (!there) return kIOReturnTimeout;
        }
        return kIOReturnSuccess;
    }
    void set() { for (unsigned i = 0; i < count; ++i) aneEventSignal(event[i], value[i]); }
};
} // namespace surface12

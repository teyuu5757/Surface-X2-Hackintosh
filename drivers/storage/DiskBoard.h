// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// What the driver of the internal disk (SurfaceNVMe.cpp) has under it on the Surface: the mapped registers, the memory for the disk and for
// the SMMU, the turn at the SMMU's queue and the notes on the volume. tests/storage/VirtBoard.h has the same for the emulator.
#pragma once
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOLib.h>
#include "../../platform/DataNote.h"
#include "../../platform/Evidence.h"
#include "../../platform/Timeline.h"
#include "../../platform/Version.h"
#include "../../platform/Window.h"
#define SURFACE_PLATFORM 1          // only the reading of the loader's map
#include "../../platform/handoff/ProbeKernel.h"
#include "NvmeDisk.h"

namespace {
constexpr const char *diskNote = "surface-disk-" SURFACE_VERSION ".txt";
// Memory in one piece, for the disk or for the SMMU, at a multiple of what MASK leaves out.
struct Piece {
    IOBufferMemoryDescriptor *memory = nullptr;
    void *data = nullptr;
    uint64_t at = 0;
    void allocate(unsigned bytes, uint64_t mask)
    {
        OSSafeReleaseNULL(memory);
        memory = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task,
            IOOptionBits(kIODirectionInOut) | IOOptionBits(kIOMemoryPhysicallyContiguous), bytes, mask);
        if (!memory) return;
        IOByteCount length = 0;
        at = memory->getPhysicalSegment(0, &length, kIOMemoryMapperNone);
        if (length >= bytes && !(at & ~mask)) data = memory->getBytesNoCopy();
    }
};
struct DiskBoard {
    surface6::Window area[unsigned(surface6::DiskArea::Count)];
    surface6::ProbeMemory loader;
    Piece disk, smmu, lent;
    void *buffer = nullptr, *tables = nullptr;
    uint64_t bufferAt = 0, tablesAt = 0;
    unsigned big = 0, small = 0;        // how many lanes of each kind the buffer is for
    bool noted = true;          // each step has a note on the volume before it
    IOMemoryMap *writable[2]{};
    surface6::SmmuTurn *turns = nullptr;

    using A = surface6::DiskArea;
    bool open(A a, uint64_t at = 0)
    {
        const auto &m = surface6::NvmeMap::area[unsigned(a)];
        return area[unsigned(a)].open(a == A::Registers ? at : m.at, m.size, m.write);
    }
    uint32_t get(A a, unsigned at) const { return area[unsigned(a)].get(at); }
    uint64_t get64(A a, unsigned at) const { return *reinterpret_cast<volatile uint64_t *>(area[unsigned(a)].data + at); }
    void set(A a, unsigned at, uint32_t v) { area[unsigned(a)].set(at, v); }
    // The other half of the word has bits that end when they are written.
    void set16(A a, unsigned at, unsigned v)
    {
        *reinterpret_cast<volatile uint16_t *>(area[unsigned(a)].data + at) = uint16_t(v);
        __asm__ volatile("dsb sy" ::: "memory");
    }
    const volatile uint64_t *table(uint64_t at, unsigned size, unsigned slot) { return surface6::ProbeMemory::view(&loader, at, size, slot); }
    // The queue of the SMMU's commands and one word of its directory. Only ordinary memory that the firmware has given up, by the loader's map.
    volatile uint64_t *command(uint64_t at, unsigned n)
    {
        IOMemoryMap *&map = writable[writable[0] ? 1 : 0];
        const M6Access may = M6CheckRam(loader.ram, at, n, loader.kernel, loader.span, 1);
        if (map || may.reason || may.nc || !M6Private::controlRam(loader.ram, at, n)) return nullptr;
        auto *d = IOMemoryDescriptor::withPhysicalAddress(at, n, kIODirectionInOut);
        if (!d) return nullptr;
        map = d->createMappingInTask(kernel_task, 0, kIOMapAnywhere | kIOMapCopybackCache);
        d->release();
        return map && map->getLength() >= n ? reinterpret_cast<volatile uint64_t *>(map->getVirtualAddress()) : nullptr;
    }
    bool ours(uint64_t at) const { return at && turns && at == turns->branch[surface6::SmmuTurn::Card]; }
    // The queue of the SMMU to itself. Without the shared word nobody would know of whom to wait for.
    bool turn()
    {
        for (unsigned i = 0; turns && i < 2000; ++i) {
            if (turns->take()) return true;
            IOSleep(1);
        }
        return false;
    }
    void given(bool made)
    {
        const unsigned size = 2u << (get64(A::Smmu, 0x90) & 31);
        turns->give(surface6::SmmuTurn::Disk, made ? tablesAt : 0, get(A::Smmu, 0x98) & (size - 1));
        over();
    }
    // Nobody has to wait for the disk any more.
    void over() { if (turns) __atomic_store_n(&turns->expected, 0u, __ATOMIC_RELEASE); }
    bool quiet() const { return !(get(A::Disk, 4) & 4); }
    void sync(unsigned at, unsigned n) const { clean(static_cast<uint8_t *>(buffer) + at, n); }
    void clean(volatile void *p, unsigned n) const
    {
        const uintptr_t from = reinterpret_cast<uintptr_t>(p);
        __asm__ volatile("dsb sy" ::: "memory");
        for (uintptr_t line = from & ~uintptr_t(63); line < from + n; line += 64) __asm__ volatile("dc civac, %0" :: "r"(line) : "memory");
        __asm__ volatile("dsb sy" ::: "memory");
    }
    bool step(unsigned n) const
    {
        if (!noted) return true;
        const char text[] = {'s', 't', 'e', 'p', ' ', char('0' + n / 10 % 10), char('0' + n % 10), 0};
        return !surface6::DataNote::write(diskNote, text);
    }
    static void pause(unsigned us) { us < 1000 ? IODelay(us) : IOSleep(us / 1000); }
    static uint64_t now() { return surface6::uptimeUs(); }
    // About a microsecond, without leaving the processor.
    static void spin()
    {
        const uint64_t begin = now();
        do __asm__ volatile("yield"); while (now() - begin < 1);
    }
    // The buffer's pages share one table of the last level: it does not cross a multiple of 2 MiB, for it begins at a multiple of a power of two
    // that it fits in. In a memory without so large a piece it is a smaller one, with fewer lanes; the last is that of 27.3-0.2.4.
    void allocate()
    {
        static constexpr struct { unsigned big, small; uint64_t mask; } sizes[] = {{12, 30, 0x000000ffffe00000ULL}, {5, 22, 0x000000fffff00000ULL}, {1, 6, 0x000000fffffc0000ULL}};
        for (const auto &s : sizes) {
            using Disk = surface6::NvmeDisk<DiskBoard, surface6::NvmeMap>;
            static_assert(Disk::fits(12, 30) && Disk::bytesFor(12, 30) <= 0x200000 && Disk::fits(5, 22) && Disk::bytesFor(5, 22) <= 0x100000 &&
                          Disk::fits(1, 6) && Disk::bytesFor(1, 6) <= 0x40000, "each within its power of two");
            disk.allocate(Disk::bytesFor(s.big, s.small), s.mask);
            big = s.big;
            small = s.small;
            if (disk.data) break;
        }
        smmu.allocate(surface6::NvmeStream<DiskBoard>::bytes, 0x000000ffffffc000ULL);
        if (!disk.data || !smmu.data) return;
        buffer = disk.data; bufferAt = disk.at;
        tables = smmu.data; tablesAt = smmu.at;
    }
    // Memory for the disk itself (NvmeDisk.h, LEND). It is never given back. What the processor's cache holds of it has to leave before the disk writes there.
    uint64_t lend(unsigned size)
    {
        uint64_t power = 0x200000;
        while (power < size) power *= 2;            // so it lies within one GiB
        lent.allocate(size, 0x000000ffffffffffULL & ~(power - 1));
        if (!lent.data) { OSSafeReleaseNULL(lent.memory); return 0; }
        clean(lent.data, size);
        return lent.at;
    }
    // KEEP: the SMMU goes by these tables from now on, for as long as the system runs.
    void close(bool keep)
    {
        for (auto &a : area) a.close();
        for (auto &m : writable) OSSafeReleaseNULL(m);
        loader.releaseMaps();
        if (keep) return;
        OSSafeReleaseNULL(disk.memory);
        OSSafeReleaseNULL(smmu.memory);
    }
};
using Reader = surface6::NvmeDisk<DiskBoard, surface6::NvmeMap>;
using DiskLog = surface6::PlatformClient;
// Only on the machine that the loader knows.
inline bool diskWanted() { return surface6::Evidence::wanted(); }
// The loader's word about the disk, from its map of the memory. Null without one.
inline const M6Disk *diskFound(DiskBoard &board, const surface6::Evidence &evidence, const DiskLog &log)
{
    return log.service && board.loader.handoff(evidence.window, log.service) ? &board.loader.ram->disk : nullptr;
}
} // namespace

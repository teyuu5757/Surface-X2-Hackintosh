// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// drivers/storage/DiskBoard.h for the emulator: QEMU's machine "virt" with its configuration space at 0x3f000000, a PCIe port at 00:01.0 and
// an NVMe disk behind it, as EDK2 has set them up. The whole of macOS runs on it (tests/system/run_internal.py), and SurfaceNVMe.cpp and
// NvmeDisk.h are the ones of the Surface. Made up here: the power, the clocks and the numbers of the Surface's port. Not here at all: the
// SMMU (tests/storage/nvme_qemu.cpp has it) and the notes before each step.
#pragma once
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <stdarg.h>
#include "../../platform/DataNote.h"
#include "../../platform/Evidence.h"
#include "../../platform/Timeline.h"
#include "../../platform/Version.h"
#include "../../drivers/storage/NvmeDisk.h"
#if M5_PORT != 2
#error "only for the emulator"
#endif

namespace {
constexpr const char *diskNote = "surface-disk-" SURFACE_VERSION ".txt";
struct VirtMap {
    static constexpr unsigned segment = 5, rid = 0x100, who = 0x100;
    static constexpr uint64_t ecam = 0x7a0000000ULL;
    static constexpr bool fenced = false;
    static uint64_t bar(unsigned lo, unsigned hi) { return (lo & 7) == 4 && !hi && lo >= 0x10000000 && lo < 0x3f000000 ? lo & ~15u : 0; }
};
inline bool diskWanted() { return true; }
struct DiskLog {
    IOService *service = nullptr;
    surface6::Shared none{};
    bool find(unsigned) { return true; }
    decltype(none) *shared() { return nullptr; }
    void line(const char *format, ...) const __attribute__((format(printf, 2, 3)))
    {
        va_list ap;
        va_start(ap, format);
        IOLogv(format, ap);
        va_end(ap);
    }
};
struct DiskBoard {
    using A = surface6::DiskArea;
    static constexpr uint64_t space = 0x3f000000;
    IOMemoryMap *map[unsigned(A::Count)]{};
    IOBufferMemoryDescriptor *memory = nullptr;
    void *buffer = nullptr, *tables = nullptr;
    uint64_t bufferAt = 0, tablesAt = 0;
    unsigned big = 12, small = 30;
    bool noted = false;
    surface6::SmmuTurn *turns = nullptr;
    M6Disk found{};

    volatile uint8_t *base(A a) const { return map[unsigned(a)] ? reinterpret_cast<volatile uint8_t *>(map[unsigned(a)]->getVirtualAddress()) : nullptr; }
    bool open(A a, uint64_t at = 0)
    {
        if (a != A::Port && a != A::Disk && a != A::Registers) return true;
        auto *d = IOMemoryDescriptor::withPhysicalAddress(a == A::Port ? space + 0x8000 : a == A::Disk ? space + 0x100000 : at, 8192, kIODirectionInOut);
        if (!d) return false;
        map[unsigned(a)] = d->createMappingInTask(kernel_task, 0, kIOMapAnywhere | kIOMapInhibitCache);
        d->release();
        return base(a);
    }
    uint32_t raw(A a, unsigned at) const { return *reinterpret_cast<volatile uint32_t *>(base(a) + at); }
    uint32_t get(A a, unsigned at) const
    {
        switch (a) {
        case A::Clocks: return at == 4 ? 0x80000000 : at == 8 ? 0x10000 : 0;
        case A::Bus: case A::Votes: return 0;
        case A::Parf: return at == 0x1b0 ? 0x100 : at & 4 ? 7 : 0xa0000000;
        case A::Port: {
            if (!at) return 0x012017cb;
            // QEMU does not say that the link is up.
            unsigned express = raw(a, 0x34) & 255;
            for (unsigned i = 0; i < 16 && express && (raw(a, express) & 255) != 16; ++i) express = raw(a, express) >> 8 & 255;
            return raw(a, at) | (express && at == express + 16 ? 0x20110000 : 0);
        }
        default: return raw(a, at);
        }
    }
    uint64_t get64(A, unsigned) const { return 0; }
    void set(A a, unsigned at, uint32_t v) { __asm__ volatile("dsb sy" ::: "memory"); *reinterpret_cast<volatile uint32_t *>(base(a) + at) = v; }
    void set16(A a, unsigned at, unsigned v) { *reinterpret_cast<volatile uint16_t *>(base(a) + at) = uint16_t(v); __asm__ volatile("dsb sy" ::: "memory"); }
    const volatile uint64_t *table(uint64_t, unsigned, unsigned) { return nullptr; }
    volatile uint64_t *command(uint64_t, unsigned) { return nullptr; }
    bool ours(uint64_t) const { return false; }
    bool turn() { return true; }
    void given(bool) {}
    void over() {}
    bool quiet() const { return true; }
    void sync(unsigned at, unsigned n) const { clean(static_cast<uint8_t *>(buffer) + at, n); }
    void clean(volatile void *, unsigned) const { __asm__ volatile("dsb sy" ::: "memory"); }
    bool step(unsigned) const { return true; }
    static void pause(unsigned us) { us < 1000 ? IODelay(us) : IOSleep(us / 1000); }
    static uint64_t now() { return surface6::uptimeUs(); }
    static void spin() { IODelay(3); }      // the emulated processors share those of the Mac
    uint64_t lend(unsigned) { return 0; }       // the emulator's disk does not wish for any
    void allocate()
    {
        memory = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task, IOOptionBits(kIODirectionInOut) | IOOptionBits(kIOMemoryPhysicallyContiguous),
            surface6::NvmeDisk<DiskBoard, VirtMap>::bytes, 0x0000ffffffe00000ULL);
        IOByteCount length = 0;
        if (!memory) return;
        bufferAt = memory->getPhysicalSegment(0, &length, kIOMemoryMapperNone);
        buffer = memory->getBytesNoCopy();
    }
    void close(bool) { for (auto &m : map) OSSafeReleaseNULL(m); }
};
using Reader = surface6::NvmeDisk<DiskBoard, VirtMap>;
// What the loader would have said.
inline const M6Disk *diskFound(DiskBoard &board, const surface6::Evidence &, const DiskLog &)
{
    using A = surface6::DiskArea;
    if (!board.open(A::Disk)) return nullptr;
    const auto r = [&board](unsigned at) { return board.raw(A::Disk, at); };
    if (r(0) != UINT32_MAX && r(8) >> 8 == 0x010802)
        board.found = {1, VirtMap::segment, VirtMap::rid, r(0), 0x010802, r(4) & 0xffff, r(0x10), r(0x14), 0x012017cb, 7, 0x10100, 0};
    OSSafeReleaseNULL(board.map[unsigned(A::Disk)]);
    return &board.found;
}
} // namespace

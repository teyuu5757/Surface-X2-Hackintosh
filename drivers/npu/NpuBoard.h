// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// What the NPU's parts stand on in the kernel, beside platform/HardBoard.h: locks that threads can sleep at, memory that a program has lent, and the
// caches.
#pragma once
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <kern/thread.h>
#include "../../platform/DataFile.h"
#include "../../platform/HardBoard.h"

inline void *operator new(size_t, void *p) noexcept { return p; }
namespace surface12 {
struct NpuBoard : surface8::HardBoard {
    static constexpr uint32_t workBytes = 256 * 1024;
    uint8_t scratch[workBytes];
    uint8_t *work() { return scratch; }
    surface6::DataFile image[2];
    int read(unsigned i, uint64_t at, void *to, size_t n) const { return image[i].read(at, to, n); }
    uint64_t size(unsigned i) const { return image[i].bytes; }

    struct Gate {
        IOLock *l = IOLockAlloc();
        void lock() { IOLockLock(l); }
        void unlock() { IOLockUnlock(l); }
        bool wait(void *event, unsigned us, bool firm)
        {
            uint64_t due;
            clock_interval_to_deadline(us, kMicrosecondScale, &due);
            return IOLockSleepDeadline(l, event, due, firm ? THREAD_UNINT : THREAD_ABORTSAFE) != THREAD_INTERRUPTED;
        }
        void wake(void *event) { IOLockWakeup(l, event, false); }
        void free() { if (l) IOLockFree(l); l = nullptr; }
    };
    static int32_t thread() { const int32_t n = int32_t(thread_tid(current_thread()) & 0x7fffffff); return n ? n : 1; }
    // Without sleep: IODelay gives the processor away on this machine.
    static void spin(unsigned us)
    {
        uint64_t ticks;
        nanoseconds_to_absolutetime(us * 1000ull, &ticks);
        for (const uint64_t due = mach_absolute_time() + ticks; mach_absolute_time() < due;) __asm__ volatile("isb");
    }
    // Out of the caches, and forgotten there. Needs no more than the right to read.
    static void sync(const void *data, uint64_t bytes)
    {
        const uintptr_t from = reinterpret_cast<uintptr_t>(data) & ~uintptr_t(63), end = reinterpret_cast<uintptr_t>(data) + bytes;
        for (uintptr_t a = from; a < end; a += 64) __asm__ volatile("dc civac, %0" :: "r"(a) : "memory");
        __asm__ volatile("dsb sy" ::: "memory");
    }

    struct Held { uint8_t *data; uint64_t at; uint32_t bytes; IOBufferMemoryDescriptor *memory; };
    static Held grab(uint32_t bytes)
    {
        auto *m = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task, IOOptionBits(kIODirectionInOut) | IOOptionBits(kIOMemoryPhysicallyContiguous), bytes, 0xfffffff000ULL & ~uint64_t(16383));
        IOByteCount run = 0;
        if (!m) return {};
        const uint64_t at = m->prepare() == kIOReturnSuccess ? m->getPhysicalSegment(0, &run, kIOMemoryMapperNone) : 0;
        if (!at || run < bytes) { if (at) (void)m->complete(); m->release(); return {}; }
        auto *data = static_cast<uint8_t *>(m->getBytesNoCopy());
        bzero(data, bytes);
        sync(data, bytes);
        return {data, at, bytes, m};
    }
    static void drop(Held &h) { if (h.memory) { (void)h.memory->complete(); h.memory->release(); } h = {}; }

    struct Pages {
        IOMemoryDescriptor *memory;
        uint8_t *data;
        uint64_t bytes;
        bool fixed;
        bool valid() const { return memory; }
        uint64_t at(uint64_t offset, uint64_t &run) const { IOByteCount n = 0; const uint64_t a = memory->getPhysicalSegment(offset, &n, kIOMemoryMapperNone); run = n; return a; }
        // Memory of a program is seen by the kernel only for this moment, a part at a time.
        bool sync(uint64_t offset, uint64_t length) const
        {
            if (offset > bytes || length > bytes - offset) return false;
            if (data) { NpuBoard::sync(data + offset, length); return true; }
            constexpr uint64_t part = 8u << 20, page = 16384;
            while (length) {
                const uint64_t from = offset & ~(page - 1), n = length < part - (offset - from) ? length : part - (offset - from);
                IOMemoryMap *m = memory->createMappingInTask(kernel_task, 0, kIOMapAnywhere | kIOMapReadOnly, from, offset - from + n);
                if (!m) return false;
                NpuBoard::sync(reinterpret_cast<const void *>(m->getVirtualAddress() + (offset - from)), n);
                m->release();
                offset += n;
                length -= n;
            }
            return true;
        }
        void drop() { if (memory) { (void)memory->complete(); memory->release(); } *this = {}; }
        // A program's own: AT and BYTES in whole pages of 4 KiB. What it may not write itself the NPU may not write for it.
        static Pages of(task_t task, uint64_t at, uint64_t bytes)
        {
            for (unsigned fixed = 0; fixed < 2; ++fixed) {
                auto *m = IOMemoryDescriptor::withAddressRange(at, bytes, fixed ? kIODirectionOut : kIODirectionInOut, task);
                if (m && m->prepare() == kIOReturnSuccess) return {m, nullptr, bytes, fixed != 0};
                OSSafeReleaseNULL(m);
            }
            return {};
        }
    };
    // The kernel's own, with zeros. SEEN: it reads and writes there itself. Its addresses are few (27.3-0.3.5), so what only the NPU uses gets none.
    static Pages pages(uint64_t bytes, bool seen)
    {
        auto *m = IOBufferMemoryDescriptor::inTaskWithOptions(seen ? kernel_task : TASK_NULL,
            IOOptionBits(kIODirectionInOut) | (seen ? IOOptionBits(kIOMemoryKernelUserShared) : IOOptionBits(kIOMemoryPageable)), bytes, 16384);
        if (!m) return {};
        if (m->prepare() != kIOReturnSuccess) { m->release(); return {}; }
        auto *data = seen ? static_cast<uint8_t *>(m->getBytesNoCopy()) : nullptr;
        if (data) bzero(data, bytes);
        return {m, data, bytes, false};
    }
};

// Files of the owner's folder, for the NPU's own wishes.
struct NpuFiles {
    static constexpr unsigned count = 8;
    surface6::DataFile file[count];
    int open(const char *name)
    {
        for (unsigned i = 0; i < count; ++i) if (!file[i].file) return file[i].open(name) ? -1 : int(i);
        return -1;
    }
    uint64_t size(int i) const { return file[i].bytes; }
    int read(int i, uint64_t at, void *to, uint32_t n) const { return file[i].read(at, to, n); }
    void close(int i) { file[i].close(); }
};
} // namespace surface12

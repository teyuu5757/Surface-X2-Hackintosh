// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The least stack that a kernel thread has had left. Kernel threads of this
// kernel have 16 KB (KERNEL_STACK_SIZE of the DEVELOPMENT configuration), the
// platform keeps no panic log, and no host test runs under that limit. So the
// unused stack below a caller is filled once, and a later scan finds how far
// the calls in between reached. Interrupt and preemption frames count: they
// need that room as well.
#pragma once
#include <stdint.h>

namespace m7 {
struct StackGauge {
    static constexpr uint64_t fill=0x5aa5c33c96690ff0ull;
    static constexpr unsigned size=16384, floor=128, skip=64;
    uint64_t *first=nullptr,*end=nullptr;
    uintptr_t bottom=0;
    unsigned entry=0;       // left when armed
    // SP: the stack pointer of the function that this is inlined into. LEFT:
    // bytes below SP that belong to the stack, never more than there are.
    // Only plain stores: a call here would run on the memory being filled.
    __attribute__((always_inline)) bool arm(uintptr_t sp,uintptr_t left) {
        first=end=nullptr;bottom=0;entry=0;
        if (left<2048 || left>=size || (sp&15) || sp<size) return false;
        bottom=sp-left;
        entry=unsigned(left);
        first=reinterpret_cast<uint64_t *>((bottom+floor+7)&~uintptr_t(7));
        end=reinterpret_cast<uint64_t *>(sp-skip);
        for (volatile uint64_t *p=first;p<end;p++) *p=fill;
        return true;
    }
    // Bytes above the bottom that were never written, 0 if not armed. At most
    // FLOOR+7 too low, and too low by what a frame reserved without writing.
    unsigned low() const {
        if (!first) return 0;
        const uint64_t *p=first;
        while (p<end && *p==fill) p++;
        return unsigned(uintptr_t(p)-bottom);
    }
    // The smaller of two results, where 0 is none.
    static unsigned least(unsigned a,unsigned b) {return !a ? b:!b ? a:a<b ? a:b;}
};

#ifdef KERNEL
extern "C" vm_offset_t OSKernelStackRemaining(void);
// OSKernelStackRemaining() measures from a frame below this one, so LEFT is
// short by those frames and the fill starts that much above the real bottom.
__attribute__((noinline)) inline bool armStack(StackGauge &g) {
    const uintptr_t left=OSKernelStackRemaining();
    uintptr_t sp;
    __asm__ volatile("mov %0, sp" : "=r"(sp));
    return g.arm(sp,left);
}
#else
inline bool armStack(StackGauge &) {return false;}
#endif
} // namespace m7

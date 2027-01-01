// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// What LineWake.h needs of the kernel: a wait of the calling thread, and one line of the interrupt controller. ID: a GIC_SPI of the device tree, and 32.
//
// The kernel's part takes a line once, and has nothing to give it back; to switch it is one word of the distributor (Arm IHI 0069, GICD_ISENABLER and
// GICD_ICENABLER), whose place is that of the machine's MADT (kernel/surface_adt.py). GpuDriver.h does the same for the GPU's.
#pragma once
#include "Window.h"
#include <IOKit/IOLib.h>
#include <kern/clock.h>
#include <kern/thread.h>

extern "C" IOReturn armcpu_spi_attach(uint32_t line, bool edge, void (*handler)(void *), void *context, uint32_t *readback, uint64_t *router);

namespace surface6 {
template<unsigned Id> struct WakeLine {
    static constexpr unsigned word = 4 * (Id / 32), bit = 1u << (Id % 32);
    Window gic{};
    uint32_t event = 0, code = 0, readback = 0;
    void arm(unsigned ms) { assert_wait_timeout(reinterpret_cast<event_t>(&event), THREAD_UNINT, ms, NSEC_PER_MSEC); }
    void cancel() { clear_wait(current_thread(), THREAD_AWAKENED); }
    bool block() { return thread_block(THREAD_CONTINUE_NULL) == THREAD_TIMED_OUT; }
    void wake() { thread_wakeup(reinterpret_cast<event_t>(&event)); }
    void let(bool on)
    {
        if (!gic.data) return;
        gic.set((on ? 0x100 : 0x180) + word, bit);
        __asm__ volatile("dsb sy" ::: "memory");
    }
    // The line is on when this returns true. CODE: 1 no place, 2 not so many lines, 3 it is not on or not a level, else the kernel's own word.
    bool take(void (*handler)(void *), void *context)
    {
        if (!gic.open(0x17000000, 4096, true)) { code = 1; return false; }
        if (((gic.get(4) & 31) + 1) * 32 <= Id) { code = 2; return false; }
        uint64_t router = 0;
        code = unsigned(armcpu_spi_attach(Id, false, handler, context, &readback, &router));
        if (!code && (readback & 6) != 2) { let(false); code = 3; }
        return !code;
    }
};
} // namespace surface6

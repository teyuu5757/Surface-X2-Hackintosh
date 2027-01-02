// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The registers of the two serial engines, for Uart.h: the SAM's and Bluetooth's.
#pragma once
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOLib.h>
#include <kern/clock.h>
#include "Uart.h"
#include "../LineWake.h"
#include "../Platform.h"
#include "../Timeline.h"
#include "../WakeLine.h"
#include "SerialPace.h"

namespace sam {
struct SerialClock {
    static void nap(unsigned us) { IODelay(us); }
    static void doze() { IOSleep(1); }
    static void spin(unsigned us)
    {
        const uint64_t from = surface6::uptimeUs();
        do __asm__ volatile("yield"); while (surface6::uptimeUs() - from < us);
    }
    static uint64_t ms() { return surface6::uptimeMs(); }
};
using SamPace = SerialPace<surface6::LineWake<surface6::WakeLine<32 + 461>>, SerialClock>;

template<bool Bluetooth = false>
struct Registers {
    IOMemoryMap *maps[Regions];
    const surface6::PlatformClient *platform;
    SamPace *pace;                                  // the SAM's alone
    static constexpr auto owner = Bluetooth ? surface6::ClockVotes::Bluetooth : surface6::ClockVotes::Serial;
    bool take() { return platform && platform->take(owner); }
    void drop() { platform->drop(owner); }
    bool map()
    {
        for (unsigned i = 0; i < Regions; ++i) {
            const auto &w = Bluetooth ? btWindows[i] : windows[i];
            auto *md = IOMemoryDescriptor::withPhysicalAddress(w.address, w.bytes, kIODirectionInOut);
            if (!md) return false;
            maps[i] = md->createMappingInTask(kernel_task, 0, kIOMapAnywhere | kIOMapInhibitCache);
            md->release();
            if (!maps[i] || !maps[i]->getVirtualAddress()) return false;
        }
        return true;
    }
    void unmap()
    {
        for (auto &m : maps) OSSafeReleaseNULL(m);
    }
    uint32_t get(Region r, unsigned off)
    {
        return *reinterpret_cast<volatile uint32_t *>(maps[r]->getVirtualAddress() + off);
    }
    void set(Region r, unsigned off, uint32_t value)
    {
        *reinterpret_cast<volatile uint32_t *>(maps[r]->getVirtualAddress() + off) = value;
        __asm__ volatile("dsb oshst" ::: "memory");
    }
    uint64_t us()
    {
        uint64_t ticks, ns;
        clock_get_uptime(&ticks);
        absolutetime_to_nanoseconds(ticks, &ns);
        return ns / 1000;
    }
    void delay() { if (pace) pace->brief(1); else IODelay(1); }
    // More words than the engine has room for is no answer at all.
    bool there() { const uint32_t words = get(Serial, 0x804) & 0x1ffffff; return words && words <= 64; }
    void wait(uint64_t elapsed)
    {
        if (pace) return pace->wait(elapsed);
        if (elapsed < 3000) IODelay(3);
        else IOSleep(1);
    }
};

// 27.3-1.1.21. The same registers while the machine sleeps (drivers/battery/SleepLook.h), or as if it did: from one processor with its interrupts off. So nothing here puts a thread to sleep, takes a lock or a
// clock's vote: what the driver has opened stays as it is, and each wait is one on the clock.
struct StillRegisters {
    Registers<> &of;
    uint32_t get(Region r, unsigned off) { return of.get(r, off); }
    void set(Region r, unsigned off, uint32_t value) { of.set(r, off, value); }
    static uint64_t us() { return surface6::uptimeUs(); }
    static void delay() { SerialClock::spin(1); }
    static void wait(uint64_t) { SerialClock::spin(3); }
};
} // namespace sam

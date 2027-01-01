// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The registers of the two serial engines, for Uart.h: the SAM's and Bluetooth's.
#pragma once
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOLib.h>
#include <kern/clock.h>
#include "Uart.h"
#include "../Platform.h"

namespace sam {
template<bool Bluetooth = false>
struct Registers {
    IOMemoryMap *maps[Regions];
    const surface6::PlatformClient *platform;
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
    void delay() { IODelay(1); }
    void wait(uint64_t elapsed)
    {
        if (elapsed < 3000) IODelay(3);
        else IOSleep(1);
    }
};
} // namespace sam

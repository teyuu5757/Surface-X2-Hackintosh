// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
#pragma once
#include <IOKit/IODeviceMemory.h>

namespace surface6 {
// Fixed SoC windows only. Firmware input never supplies a physical address.
struct Window {
    IOMemoryMap *map = nullptr;
    volatile uint8_t *data = nullptr;
    bool open(uint64_t address, unsigned size, bool write = false)
    {
        if (map) return false;
        auto *m = IOMemoryDescriptor::withPhysicalAddress(address, size,
            write ? kIODirectionInOut : kIODirectionIn);
        if (!m) return false;
        map = m->createMappingInTask(kernel_task, 0, kIOMapAnywhere | kIOMapInhibitCache |
                                       (write ? 0 : kIOMapReadOnly));
        m->release();
        if (!map || map->getLength() < size) return false;
        data = reinterpret_cast<volatile uint8_t *>(map->getVirtualAddress());
        return data != nullptr;
    }
    uint32_t get(unsigned offset) const
    {
        return *reinterpret_cast<volatile uint32_t *>(data + offset);
    }
    void set(unsigned offset, uint32_t value)
    {
        *reinterpret_cast<volatile uint32_t *>(data + offset) = value;
        __asm__ volatile("dsb oshst" ::: "memory");
    }
    void close() { OSSafeReleaseNULL(map); data = nullptr; }
};
} // namespace surface6

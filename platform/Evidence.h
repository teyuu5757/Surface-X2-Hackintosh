// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// rc31. What the loader found in this machine's tables, from the boot arguments.
// Each driver of the tablet reads it for itself (until rc30 the SAM's did for all).
#pragma once
#include <IOKit/IOService.h>
#include <kern/thread.h>
#include <pexpert/pexpert.h>
#include "Platform.h"
#define M61_KERNEL
#include "acpi/SamAcpi.h"
#include "acpi/TabletAcpi.h"
#undef M61_KERNEL

namespace surface6 {
struct Evidence {
    unsigned acpi, board, pci, fabric, net, window, dma, memory, skip;
    M61Serial serial;

    static unsigned arg(const char *name)
    {
        unsigned v = 0;
        return PE_parse_boot_argn(name, &v, sizeof(v)) ? v : 0;
    }
    // The tablet's drivers are for one boot profile of one machine.
    static bool wanted() { return arg("surface-m61") == 1 && arg("surface-m5") == 6; }
    __attribute__((noinline)) void read()
    {
        *this = {};
        bool complete = PE_parse_boot_argn("m61-acpi", &acpi, sizeof(acpi));
        // Read every field even if an earlier argument was missing.
        complete &= PE_parse_boot_argn("m61-raw", &serial.raw, sizeof(serial.raw));
        complete &= PE_parse_boot_argn("m61-fmt", &serial.format, sizeof(serial.format));
        complete &= PE_parse_boot_argn("m61-fifo", &serial.fifo, sizeof(serial.fifo));
        complete &= PE_parse_boot_argn("m61-meta", &serial.meta, sizeof(serial.meta));
        complete &= PE_parse_boot_argn("m61-sub", &serial.subr, sizeof(serial.subr));
        complete &= PE_parse_boot_argn("m61-proof", &serial.proof, sizeof(serial.proof));
        complete &= PE_parse_boot_argn("m61-bad", &serial.reject, sizeof(serial.reject));
        acpi = M61Validate(acpi, &serial, complete);
        if (!PE_parse_boot_argn("m6-board", &board, sizeof(board)) ||
            !PE_parse_boot_argn("m6-pci", &pci, sizeof(pci)) || !(acpi & M61_DSDT) || (board & ~0x0101ffffu))
            board = pci = 0;
        fabric = arg("m6-map");
        if (fabric > 255) fabric = 0;
        net = pci & 2048 ? arg("m6-net") : 0;
        window = arg("m6-win");
        dma = arg("m6-dma"); memory = arg("m6-desc"); skip = arg("m6-skip");
    }
};

// A driver's own thread. RUN is a member; the service stays until it returns.
template<class T, void (T::*Run)()> bool launch(T *self)
{
    thread_t t;
    self->retain();
    if (kernel_thread_start([](void *arg, wait_result_t) {
            auto *s = static_cast<T *>(arg);
            (s->*Run)();
            s->release();
            thread_terminate(current_thread());
        }, self, &t) != KERN_SUCCESS) {
        self->release();
        return false;
    }
    thread_deallocate(t);
    return true;
}

// The level of a pin that firmware drives: 0 or 1, 2 if it is no plain output.
template<class W> unsigned pinLevel(const W &pins, unsigned at)
{
    const unsigned config = pins.get(at), value = pins.get(at + 4);
    if (config == UINT32_MAX || value == UINT32_MAX || (config & 0x3c)) return 2;
    return (value & (config & 0x200 ? 2u : 1u)) != 0;
}
} // namespace surface6

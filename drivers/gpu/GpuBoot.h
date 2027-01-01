// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// High half of the EFI journal board word. Never contains an address.
#pragma once
#include "../../platform/acpi/AdrenoProbe.h"
#include "../../platform/Version.h"
// Bind the service to the EFI build of the same version (../../platform/Version.h).
#define M7_DISPLAY_OWNED 1
#define M7_TAG ((0x2700u + SURFACE_REVISION - 1u) << 16)
#define M7_DSDT 1u
#define M7_APERTURE 2u
#define M7_IRQ 4u
#define M7_IORT 8u
#define M7_CMDDB 16u
#define M7_DUPLICATE 32u
#define M7_SURFACE_EL2 64u
#define M7_ROUTE (0x23u << 8)
#define M7_MATCH (M7_TAG | M7_DSDT | M7_APERTURE | M7_IORT | M7_CMDDB | M7_ROUTE | M7_SURFACE_EL2)
#define M7_REQUIRED (M7_MATCH | M7_IRQ)

// The Surface 2076 passed the same ACPI inventory on all four field boots.
// Require this exact board, including absence of duplicate devices.
static inline unsigned M7Platform(unsigned board, unsigned el)
{
    return board == 0x100ffu && el == 2 ? M7_SURFACE_EL2 : 0u;
}

#ifndef M7_KERNEL
static inline unsigned M7BootTable(unsigned flags, const unsigned char *p, unsigned n, int dsdt)
{
    unsigned bit = dsdt ? M7_DSDT : M7_IORT;
    if (flags & bit) return flags | M7_DUPLICATE;
    flags |= bit;
    if (!dsdt) return flags | (M7GpuStreams(p, n) << 8);
    M7GpuResources info;
    if (M7GpuDsdt(p, n, &info)) {
        flags |= M7_APERTURE;
        if (info.irqCount == 3 && info.irq[0] == 332 && info.irq[1] == 336 && info.irq[2] == 333)
            flags |= M7_IRQ;
    }
    return flags;
}
#endif

// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
#ifndef SURFACE_FACTS_H
#define SURFACE_FACTS_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { RUNS = 6, CPUS = 16, SEGMENTS = 8 };
typedef struct { uint64_t start, end; } Run;   // exclusive end
typedef struct {
    const uint8_t *data;
    size_t size, stride;
    Run largest[RUNS];
    uint64_t free_bytes, boot_bytes, runtime_bytes, acpi_bytes;
    unsigned count;
} Memory;
typedef struct { uint64_t base; unsigned group, first, last; } Segment;
typedef struct {
    unsigned index; // one-based position in the root table, zero if none
    char signature[5];
    const char *reason;
} Rejection;
typedef struct {
    unsigned entries, rejected, enabled, segments, its;
    Rejection first_rejected;
    bool root, xsdt, madt, pptt, iort, dsdt, mcfg, fadt, gtdt;
    unsigned arm_flags, phys_irq, virt_irq, gic_version;
    uint64_t mpidr[CPUS], cpu_gicr[CPUS], gicd, gicr, gicr_size;
    Segment pci[SEGMENTS];
} Acpi;

// The output structs must initially be zero. Parse only the firmware's snapshot.
bool memory_parse(Memory *m, const void *bytes, size_t size, size_t stride);
void acpi_parse(Acpi *a, const Memory *m, const void *rsdp);
#endif

// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Synthetic descriptors and ACPI tables. Contains no firmware dumps.
#include "facts.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static _Alignas(4096) uint8_t ram[4096];
static uint8_t descriptors[8][48];

static void put64(uint8_t *p, uint64_t value)
{
    for (int i = 0; i < 8; i++) p[i] = value >> (8*i);
}

static void put32(uint8_t *p, uint32_t value)
{
    for (int i = 0; i < 4; i++) p[i] = value >> (8*i);
}

static void desc(int i, int type, uint64_t base, uint64_t pages)
{
    put32(descriptors[i], type);
    put64(descriptors[i]+8, base);
    put64(descriptors[i]+24, pages);
}

static void check_memory(Memory *m)
{
    desc(0, 9, (uintptr_t)ram, 1);
    desc(1, 7, 0x100000000, 512);
    desc(2, 4, 0x300000, 4);
    desc(3, 6, 0x400000, 64);
    desc(4, 7, 0x100200000, 1024); // contiguous, still a separate descriptor
    desc(5, 11, 0x8000000, 32);   // MMIO, never read as RAM
    desc(6, 7, 0x400000000, 1);
    desc(7, 7, 0x600000000, 768);
    assert(memory_parse(m, descriptors, sizeof(descriptors), 48));
    assert(m->count == 8 && m->largest[0].start == 0x100200000);
    assert(m->largest[0].end == 0x100600000 && m->largest[1].start == 0x600000000);
    assert(m->largest[2].start == 0x100000000 && m->largest[3].start == 0x400000000);
    assert(m->free_bytes == 2305u * 4096 && m->boot_bytes == 4 * 4096);
    assert(m->acpi_bytes == 4096 && m->runtime_bytes == 64 * 4096);
    uint8_t bad[48] = {0};
    assert(!memory_parse(&(Memory){0}, bad, sizeof(bad), 0));
    assert(!memory_parse(&(Memory){0}, bad, sizeof(bad)-1, 48));
    assert(!memory_parse(&(Memory){0}, bad, sizeof(bad), 48));
    put64(bad+24, 1);
    put64(bad+8, 7);
    assert(!memory_parse(&(Memory){0}, bad, sizeof(bad), 48));
    put64(bad+8, UINT64_MAX - 4095);
    assert(!memory_parse(&(Memory){0}, bad, sizeof(bad), 48));
    put64(bad+8, 0);
    put64(bad+24, UINT64_MAX);
    assert(!memory_parse(&(Memory){0}, bad, sizeof(bad), 48));
}

static void fix(uint8_t *p, size_t n, unsigned offset)
{
    uint8_t sum = 0;
    for (size_t i = 0; i < n; i++) sum += p[i];
    p[offset] -= sum;
}

static void table(uint8_t *p, const char *name, unsigned size)
{
    memcpy(p, name, 4);
    put32(p+4, size);
    fix(p, size, 9);
}

static Acpi parse(const Memory *m)
{
    Acpi a = {0};
    acpi_parse(&a, m, ram);
    return a;
}

static void first_rejection(const Acpi *a, unsigned index, const char *sig, const char *reason)
{
    assert(a->first_rejected.index == index);
    assert(!strcmp(a->first_rejected.signature, sig));
    assert(a->first_rejected.reason && !strcmp(a->first_rejected.reason, reason));
}

static void check_rejections(const Memory *m, uint8_t *root, uint8_t *madt, uint8_t *mcfg)
{
    // A complete four-table root has no rejection. Extend with a fifth entry
    // and make sure later errors never mask the first, even for a bad pointer.
    table(root, "XSDT", 68);
    Acpi a = parse(m);
    assert(a.root && a.entries == 4 && !a.rejected);
    assert(!a.first_rejected.index && !a.first_rejected.reason);
    put64(root+68, 0);
    table(root, "XSDT", 92);
    a = parse(m);
    first_rejection(&a, 5, "", "null pointer");
    assert(a.rejected == 3);
    put64(root+68, (uintptr_t)madt);
    table(root, "XSDT", 76);
    a = parse(m);
    first_rejection(&a, 5, "APIC", "duplicate");
    assert(a.rejected == 1 && a.enabled == 12);
    put64(root+68, (uintptr_t)mcfg);
    fix(root, 76, 9);
    a = parse(m);
    first_rejection(&a, 5, "MCFG", "duplicate");
    assert(a.rejected == 1 && a.segments == 1);
    uint8_t *child = ram + sizeof(ram) - 36;
    put64(root+68, (uintptr_t)child);
    fix(root, 76, 9);
    memcpy(child, "A\033\n_", 4);
    put32(child+4, 35);
    a = parse(m);
    first_rejection(&a, 5, "A??_", "length");
    memcpy(child, "SSDT", 4);
    put32(child+4, 1024*1024+1);
    a = parse(m);
    first_rejection(&a, 5, "SSDT", "length");
    put32(child+4, 37);
    a = parse(m);
    first_rejection(&a, 5, "SSDT", "body range");
    put32(child+4, 36);
    a = parse(m);
    assert(a.entries == 5 && !a.rejected); // valid span, unparsed signature
    put64(root+68, (uintptr_t)(child+1));
    fix(root, 76, 9);
    a = parse(m);
    first_rejection(&a, 5, "", "header range");
    put64(root+68, 0x8000000);
    table(root, "XSDT", 92);
}

static void check_acpi(const Memory *m)
{
    uint8_t *root = ram + 64, *madt = ram + 256, *fadt = ram + 1536;
    uint8_t *gtdt = ram + 2048, *mcfg = ram + 2304;
    memcpy(ram, "RSD PTR ", 8);
    ram[15] = 2;
    put32(ram+20, 36);
    put64(ram+24, (uintptr_t)root);
    fix(ram, 20, 8);
    fix(ram, 36, 32);
    put64(root+36, (uintptr_t)madt);
    put64(root+44, (uintptr_t)fadt);
    put64(root+52, (uintptr_t)gtdt);
    put64(root+60, (uintptr_t)mcfg);
    put64(root+68, 0x8000000);
    put64(root+76, (uintptr_t)(ram + sizeof(ram) - 8));
    put64(root+84, UINT64_MAX-10);
    table(root, "XSDT", 92);
    fadt[129] = 3;
    put64(fadt+140, 0x8000000); // report pointer presence only
    table(fadt, "FACP", 276);
    put32(gtdt+56, 30);
    put32(gtdt+64, 27);
    table(gtdt, "GTDT", 104);
    put64(mcfg+44, 0x4000000000);
    mcfg[52] = 3;
    mcfg[55] = 255;
    table(mcfg, "MCFG", 60);
    uint8_t *p = madt+44;
    for (unsigned i = 0; i < 13; i++, p += 80) {
        p[0] = 11; p[1] = 80; p[12] = i != 12;
        put64(p+60, 0x17080000 + i * 0x40000);
        put64(p+68, ((i/6)<<16) | ((i%6)<<8));
    }
    p[0] = 12; p[1] = 24; p[20] = 3;
    put64(p+8, 0x8000000);
    p += 24; p[0] = 14; p[1] = 16;
    put64(p+4, 0x8100000); put32(p+12, 0x480000);
    p += 16; p[0] = 15; p[1] = 20;
    unsigned n = (unsigned)(p+20-madt);
    table(madt, "APIC", n);
    Acpi a = parse(m);
    assert(a.root && a.xsdt && a.entries == 7 && a.rejected == 3);
    first_rejection(&a, 5, "", "header range"); // MMIO
    assert(a.madt && a.enabled == 12 && a.mpidr[5] == 0x500 && a.mpidr[11] == 0x10500);
    assert(a.gicd == 0x8000000 && a.gic_version == 3 && a.its == 1);
    assert(a.gicr == 0x8100000 && a.gicr_size == 0x480000);
    assert(a.fadt && a.arm_flags == 3 && a.dsdt && a.gtdt && a.phys_irq == 30 && a.virt_irq == 27);
    assert(a.segments == 1 && a.pci[0].base == 0x4000000000 && a.pci[0].last == 255);
    check_rejections(m, root, madt, mcfg);
    // The Surface describes eight ECAM segments and per-CPU GICR addresses.
    for (unsigned i = 0; i < 8; i++) {
        uint8_t *s = mcfg+44+16*i;
        put64(s, 0x400000000ULL + i * 0x10000000);
        s[8] = i;
        s[11] = i < 4 ? 255 : 1;
    }
    table(mcfg, "MCFG", 44+8*16);
    (p-16)[0] = 0x80; // unknown record instead of global GICR range
    fix(madt, n, 9);
    a = parse(m);
    assert(a.segments == 8 && a.segments <= SEGMENTS);
    assert(a.pci[a.segments-1].group == 7 && a.pci[a.segments-1].base == 0x470000000ULL);
    assert(a.gicr_size == 0 && a.cpu_gicr[0] == 0x17080000 && a.cpu_gicr[11] == 0x17340000);
    assert(a.cpu_gicr[12] == 0); // disabled CPU
    table(mcfg, "MCFG", 44+9*16);
    a = parse(m);
    assert(a.segments == 9 && a.pci[SEGMENTS-1].group == 7);
    madt[9]++;
    a = parse(m);
    assert(!a.madt && a.rejected == 4 && a.mcfg);
    first_rejection(&a, 1, "APIC", "checksum");
    p[1] = 0;
    fix(madt, n, 9);
    a = parse(m);
    assert(!a.madt && a.enabled == 0 && a.rejected == 4 && a.gtdt);
    first_rejection(&a, 1, "APIC", "layout");
    p[1] = 21;
    fix(madt, n, 9);
    assert(!parse(m).madt);
    table(fadt, "FACP", 130);
    assert(!parse(m).fadt);
    put32(root+4, 0xffffffff);
    assert(!parse(m).root);
    table(root, "XSDT", 92);
    ram[32]++;
    assert(!parse(m).root);
    ram[32]--;
    ram[8]++;
    assert(!parse(m).root);
    ram[8]--;
    desc(0, 11, (uintptr_t)ram, 1);
    assert(!parse(m).root);
}

int main(void)
{
    Memory m = {0};
    check_memory(&m);
    check_acpi(&m);
    puts("PASS: UEFI memory and ACPI topology, bounds, checksums and malformed records");
}

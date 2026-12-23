// SPDX-License-Identifier: MIT
// UEFI 2.11 memory descriptors and ACPI 6.6 section 5.2. No AML evaluation,
// device access, or dereferencing of addresses *described* by ACPI devices.
#include "facts.h"

static uint32_t u32(const uint8_t *p)
{
    return p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint64_t u64(const uint8_t *p)
{
    return u32(p) | ((uint64_t)u32(p + 4) << 32);
}

static void remember(Memory *m, Run r)
{
    for (unsigned i = 0; i < RUNS; i++) {
        Run old = m->largest[i];
        if (r.end - r.start > old.end - old.start) {
            m->largest[i] = r;
            r = old;
        }
    }
}

bool memory_parse(Memory *m, const void *bytes, size_t size, size_t stride)
{
    if (!bytes || !size || stride < 40 || size % stride || size / stride > 8192)
        return false;
    const uint8_t *data = bytes;
    for (size_t i = 0; i < size; i += stride) {
        const uint8_t *d = data + i;
        uint64_t base = u64(d + 8), pages = u64(d + 24);
        if (!pages || (base & 4095) || pages > ((UINT64_MAX - base) >> 12))
            return false;
        uint64_t length = pages << 12;
        uint64_t *sum;
        switch (u32(d)) {
        case 3: case 4: sum = &m->boot_bytes; break;
        case 5: case 6: sum = &m->runtime_bytes; break;
        case 7:
            sum = &m->free_bytes;
            // Report descriptors separately, never infer a safe allocation by
            // joining neighbouring ranges with different attributes.
            remember(m, (Run){base, base + length});
            break;
        case 9: case 10: sum = &m->acpi_bytes; break;
        default: continue;
        }
        if (UINT64_MAX - *sum < length)
            return false;
        *sum += length;
    }
    m->data = data;
    m->size = size;
    m->stride = stride;
    m->count = (unsigned)(size / stride);
    return true;
}

// Require the entire table to fit one RAM-backed firmware descriptor.
// Failure is reported, never followed by a scan of physical memory.
static bool readable(const Memory *m, const uint8_t *p, size_t n)
{
    uintptr_t addr = (uintptr_t)p;
    if (!addr || !m->data || !n || n > UINTPTR_MAX - addr)
        return false;
    for (size_t i = 0; i < m->size; i += m->stride) {
        const uint8_t *d = m->data + i;
        unsigned type = u32(d);
        if (type != 9 && type != 10 && type != 4 && type != 6)
            continue;
        uint64_t start = u64(d + 8);
        if (addr >= start && addr + n <= start + (u64(d + 24) << 12))
            return true;
    }
    return false;
}

static bool checksum(const uint8_t *p, size_t n)
{
    uint8_t sum = 0;
    for (size_t i = 0; i < n; i++)
        sum += p[i];
    return sum == 0;
}

static bool signature(const uint8_t *p, const char *s)
{
    while (*s)
        if (*p++ != (uint8_t)*s++)
            return false;
    return true;
}

static size_t length(const Memory *m, const uint8_t *p)
{
    if (!readable(m, p, 36))
        return 0;
    uint32_t n = u32(p + 4);
    if (n < 36 || n > 1024 * 1024 || !readable(m, p, n))
        return 0;
    return n;
}

static bool madt(Acpi *a, const uint8_t *p, size_t n)
{
    if (n < 44 || a->madt)
        return false;
    // Validate first so truncation cannot yield a plausible partial topology.
    for (size_t i = 44; i < n; ) {
        if (n - i < 2) return false;
        unsigned type = p[i], len = p[i + 1];
        if (len < 2 || len > n - i || (type == 11 && len < 76) ||
            (type == 12 && len < 21) || (type == 14 && len < 16) ||
            (type == 15 && len < 16))
            return false;
        i += len;
    }
    for (size_t i = 44; i < n; i += p[i + 1]) {
        const uint8_t *d = p + i;
        switch (*d) {
        case 11: // enabled GICC
            if (!(u32(d + 12) & 1)) break;
            if (a->enabled < CPUS) {
                a->cpu_gicr[a->enabled] = u64(d + 60);
                a->mpidr[a->enabled] = u64(d + 68);
            }
            a->enabled++;
            break;
        case 12: a->gicd = u64(d + 8); a->gic_version = d[20]; break;
        case 14:
            if (!a->gicr_size) {
                a->gicr = u64(d + 4);
                a->gicr_size = u32(d + 12);
            }
            break;
        case 15: a->its++; break;
        }
    }
    a->madt = true;
    return true;
}

static bool record(Acpi *a, const Memory *m, const uint8_t *p)
{
    size_t n = length(m, p);
    if (!n) return false;
    if (!signature(p,"APIC") && !signature(p,"FACP") && !signature(p,"PPTT") &&
        !signature(p,"IORT") && !signature(p,"GTDT") && !signature(p,"MCFG"))
        return true;
    if (!checksum(p, n)) return false;
    if (signature(p,"APIC")) return madt(a, p, n);
    if (signature(p,"FACP")) {
        if (n < 131) return false;
        a->fadt = true;
        a->arm_flags = p[129] | ((unsigned)p[130] << 8);
        a->dsdt = u32(p + 40) || (n >= 148 && u64(p + 140));
    } else if (signature(p,"GTDT")) {
        if (n < 68) return false;
        a->gtdt = true;
        a->phys_irq = u32(p + 56);
        a->virt_irq = u32(p + 64);
    } else if (signature(p,"MCFG")) {
        if (n < 44 || (n - 44) % 16 || a->mcfg) return false;
        a->mcfg = true;
        for (size_t i = 44; i < n; i += 16) {
            if (a->segments < SEGMENTS) {
                Segment *s = a->pci + a->segments;
                s->base = u64(p + i);
                s->group = p[i+8] | ((unsigned)p[i+9] << 8);
                s->first = p[i+10];
                s->last = p[i+11];
            }
            a->segments++;
        }
    } else if (signature(p,"PPTT")) a->pptt = true;
    else if (signature(p,"IORT")) a->iort = true;
    return true;
}

void acpi_parse(Acpi *a, const Memory *m, const void *rsdp)
{
    const uint8_t *p = rsdp;
    if (!readable(m, p, 20) || !signature(p, "RSD PTR ") || !checksum(p, 20))
        return;
    uint64_t addr = u32(p + 16);
    if (p[15] >= 2) {
        if (!readable(m, p, 36)) return;
        uint32_t n = u32(p + 20);
        if (n < 36 || n > 4096 || !readable(m, p, n) || !checksum(p, n)) return;
        if (u64(p + 24)) {
            addr = u64(p + 24);
            a->xsdt = true;
        }
    }
    const uint8_t *root = (const uint8_t *)(uintptr_t)addr;
    size_t n = length(m, root), step = a->xsdt ? 8 : 4;
    if (!n || !signature(root, a->xsdt ? "XSDT" : "RSDT") ||
        (n-36) % step || (n-36)/step > 512 || !checksum(root, n))
        return;
    a->root = true;
    for (size_t i = 36; i < n; i += step) {
        uint64_t ptr = a->xsdt ? u64(root+i) : u32(root+i);
        a->entries++;
        if (!record(a, m, (const uint8_t *)(uintptr_t)ptr))
            a->rejected++;
    }
}

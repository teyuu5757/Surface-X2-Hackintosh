// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Standalone ARM64 UEFI application. Keep boot services active and return to
// the caller. No files, variables, device registers, or changes of video mode.
#include "uefi.h"
#include "facts.h"

static Guid gop_id = {0x9042a9de,0x23dc,0x4a38,{0x96,0xfb,0x7a,0xde,0xd0,0x80,0x51,0x6a}};
static const Guid acpi2 = {0x8868e871,0xe4f1,0x11d3,{0xbc,0x22,0x00,0x80,0xc7,0x3c,0x88,0x81}};
static const Guid acpi1 = {0xeb9d2d30,0x2d88,0x11d3,{0x9a,0x16,0x00,0x90,0x27,0x3f,0xc1,0x4d}};

static Output *out;
static uint16_t row[80];
static size_t used;
static _Alignas(8) uint8_t map[256 * 1024];
static Memory mem;
static Acpi acpi;
static uint32_t version;
static Status map_status;
static size_t map_size = sizeof(map);
static GraphicsMode *gop;
static bool console_gop, has_rsdp;

static void put(char c)
{
    if (used < 76) row[used++] = (uint16_t)c;
}

static void add(const char *s)
{
    while (*s) put(*s++);
}

static void line(const char *s)
{
    add(s);
    row[used++] = '\r';
    row[used++] = '\n';
    row[used] = 0;
    out->print(out, row);
    used = 0;
}

static void number(uint64_t n, unsigned base)
{
    char digits[20];
    size_t i = 0;
    do {
        digits[i++] = "0123456789ABCDEF"[n % base];
        n /= base;
    } while (n);
    while (i) put(digits[--i]);
}

static void dec(uint64_t n) { number(n, 10); }
static void hex(uint64_t n) { add("0x"); number(n, 16); }
static void seen(bool found) { add(found ? "yes" : "-"); }

static bool same(const Guid *a, const Guid *b)
{
    for (size_t i = 0; i < sizeof(Guid); i++)
        if (((const uint8_t *)a)[i] != ((const uint8_t *)b)[i]) return false;
    return true;
}

static void inspect(System *st)
{
    BootServices *bs = st->boot;
    void *interface = NULL;
    if (st->out_handle && !bs->handle_protocol(st->out_handle, &gop_id, &interface))
        console_gop = true;
    else if (bs->locate(&gop_id, NULL, &interface))
        interface = NULL;
    if (interface) gop = ((Graphics *)interface)->mode;

    const void *rsdp = NULL;
    for (size_t i = 0; st->config && i < st->count && i < 4096; i++) {
        Config *c = st->config + i;
        if (same(&c->id, &acpi2)) { rsdp = c->table; break; }
        if (same(&c->id, &acpi1)) rsdp = c->table;
    }
    has_rsdp = rsdp != NULL;
    size_t key = 0, stride = 0;
    map_status = bs->get_map(&map_size, map, &key, &stride, &version);
    if (!map_status && map_size <= sizeof(map) && version == 1 &&
        memory_parse(&mem, map, map_size, stride))
        acpi_parse(&acpi, &mem, rsdp);
}

static void graphics_page(void)
{
    if (!gop || !gop->info || gop->info_size < sizeof(GraphicsInfo)) {
        line("GOP mode unavailable");
        return;
    }
    GraphicsInfo *i = gop->info;
    add(console_gop ? "GOP console" : "GOP first handle (panel unconfirmed)");
    add("  mode "); dec(gop->current); line("");
    dec(i->width); put('x'); dec(i->height); add("  stride "); dec(i->stride);
    add(" px  format ");
    switch (i->format) {
    case 0: line("RGBX8"); break;
    case 1: line("BGRX8"); break;
    case 2:
        line("BitMask");
        add("R/G/B/X "); hex(i->r); put('/'); hex(i->g); put('/'); hex(i->b);
        put('/'); hex(i->reserved); line("");
        break;
    case 3: line("BltOnly (no linear framebuffer)"); return;
    default: dec(i->format); line(" (unknown)"); return;
    }
    add("FB base "); hex(gop->base); add("  bytes "); dec(gop->bytes); line("");
    // Even valid geometry cannot guarantee access after ExitBootServices.
    bool fits = i->format < 2 && i->width && i->height && i->stride >= i->width &&
                gop->base && gop->bytes <= UINT64_MAX - gop->base &&
                (uint64_t)i->stride * i->height <= gop->bytes / 4;
    line(fits ? "32-bit geometry fits (access untested)" : "Linear layout unconfirmed");
}

#define READ_SYS(reg, val) __asm__ volatile("mrs %0, " #reg : "=r"(val))

static void cpu_page(void)
{
    uint64_t el, midr, mpidr, freq, mmfr;
    READ_SYS(CurrentEL, el);
    READ_SYS(MIDR_EL1, midr);
    READ_SYS(MPIDR_EL1, mpidr);
    READ_SYS(CNTFRQ_EL0, freq);
    READ_SYS(ID_AA64MMFR0_EL1, mmfr);
    add("CurrentEL = EL"); dec(el >> 2); add("  boot MPIDR "); hex(mpidr); line("");
    add("Affinity "); hex(mpidr & 0xff00ffffffULL); add("  MIDR "); hex(midr); line("");
    add("CNTFRQ_EL0 "); dec(freq); line(" Hz");
    add("ID_AA64MMFR0_EL1 "); hex(mmfr); line("");
#ifdef SURFACE_VHE_PROBE
    uint64_t mmfr1, pfr0;
    READ_SYS(ID_AA64MMFR1_EL1, mmfr1);
    READ_SYS(ID_AA64PFR0_EL1, pfr0);
    add("ID_AA64MMFR1_EL1 "); hex(mmfr1);
    add("  VH="); dec((mmfr1 >> 8) & 15);
    add("  GIC="); dec((pfr0 >> 24) & 15); line("");
    if (el == 8) {
        uint64_t hcr;
        READ_SYS(HCR_EL2, hcr);
        add("HCR_EL2 "); hex(hcr);
        add("  E2H="); dec((hcr >> 34) & 1);
        add(" TGE="); dec((hcr >> 27) & 1);
        add(" VM="); dec(hcr & 1); line("");
    } else {
        line("HCR_EL2 unavailable outside EL2");
    }
#endif
    static const unsigned bits[] = {32,36,40,42,44,48,52,56};
    add("PA bits ");
    if ((mmfr & 15) < sizeof(bits)/sizeof(*bits)) dec(bits[mmfr & 15]);
    else add("unknown");
    add("  TGran4 "); hex((mmfr >> 28) & 15);
    add("  TGran16 "); hex((mmfr >> 20) & 15); line("");
    line("");
    graphics_page();
}

static void memory_page(void)
{
    if (!mem.data) {
        add("Memory map unavailable  status "); hex(map_status);
        add("  bytes "); dec(map_size); line("");
        add("Descriptor version "); dec(version); line("");
        return;
    }
    add("Descriptors "); dec(mem.count); add("  stride "); dec(mem.stride);
    add("  version "); dec(version); line("");
    add("MiB (floor)  Conventional "); dec(mem.free_bytes >> 20);
    add("  Boot "); dec(mem.boot_bytes >> 20); line("");
    add("             Runtime "); dec(mem.runtime_bytes >> 20);
    add("  ACPI "); dec(mem.acpi_bytes >> 20); line("");
    line("");
    line("Largest conventional descriptors  [start, end)  KiB");
    for (unsigned i = 0; i < RUNS && mem.largest[i].end; i++) {
        Run r = mem.largest[i];
        dec(i + 1); add("  "); hex(r.start); add(" - "); hex(r.end);
        add("   "); dec((r.end - r.start) >> 10); line("");
    }
    line("Snapshot only. No allocation tested.");
}

static bool show_root(void)
{
    if (!acpi.root) {
        line(!has_rsdp ? "ACPI RSDP not advertised" :
             !mem.data ? "ACPI skipped (memory map unavailable)" :
                         "ACPI root outside accepted RAM or invalid");
        return false;
    }
    add(acpi.xsdt ? "XSDT" : "RSDT"); add("  entries "); dec(acpi.entries);
    add("  rejected "); dec(acpi.rejected);
    if (acpi.rejected) {
        const Rejection *r = &acpi.first_rejected;
        add("  first #"); dec(r->index); put(' ');
        add(r->signature[0] ? r->signature : "----"); put(' ');
        add(r->reason);
    }
    line("");
    return true;
}

static void interrupt_page(void)
{
    if (!show_root()) return;
    if (!acpi.madt) { line("MADT unavailable"); return; }
    add("GICD "); hex(acpi.gicd); add("  version "); dec(acpi.gic_version);
    add("  ITS count "); dec(acpi.its); line("");
    if (acpi.gicr_size) {
        add("First GICR range "); hex(acpi.gicr); add(" + "); hex(acpi.gicr_size); line("");
    } else line("No separate GICR range in MADT");
    add("Enabled GICC MPIDRs  count "); dec(acpi.enabled);
    if (acpi.enabled > CPUS) add("  (truncated)");
    line("   GICR per CPU (- = unspecified)");
    for (unsigned i = 0; i < acpi.enabled && i < CPUS; i++) {
        dec(i); while (used < 5) put(' ');
        hex(acpi.mpidr[i]); while (used < 27) put(' ');
        if (acpi.cpu_gicr[i]) hex(acpi.cpu_gicr[i]);
        else put('-');
        line("");
    }
}

static void platform_page(void)
{
    if (!show_root()) return;
    if (acpi.fadt) {
        add("FADT ARM flags "); hex(acpi.arm_flags);
        line(!(acpi.arm_flags & 1) ? "  PSCI not advertised" :
             acpi.arm_flags & 2 ? "  PSCI HVC" : "  PSCI SMC");
    } else line("FADT ARM flags unavailable");
    if (acpi.gtdt) {
        add("GTDT GSIV  physical NS "); dec(acpi.phys_irq);
        add("  virtual "); dec(acpi.virt_irq); line("");
    } else line("GTDT unavailable");
    add("DSDT pointer "); seen(acpi.dsdt); add("  IORT "); seen(acpi.iort);
    add("  PPTT "); seen(acpi.pptt); line("  (- = unconfirmed)");
    line("");
    if (!acpi.mcfg) { line("MCFG unavailable"); return; }
    add("MCFG segments "); dec(acpi.segments);
    line(acpi.segments > SEGMENTS ? "  (truncated)" : "");
    for (unsigned i = 0; i < acpi.segments && i < SEGMENTS; i++) {
        Segment s = acpi.pci[i];
        add("Group "); dec(s.group); add("  bus "); dec(s.first);
        put('-'); dec(s.last); add("  ECAM "); hex(s.base); line("");
    }
}

static const struct { const char *name; void (*show)(void); } pages[] = {
    {"CPU + current display", cpu_page}, {"UEFI memory", memory_page},
    {"ACPI interrupts + CPUs", interrupt_page}, {"ACPI platform", platform_page}
};
enum { PAGES = sizeof(pages) / sizeof(*pages), PAGE_TICKS = 150 };

static void draw(unsigned page)
{
    out->clear(out);
    out->color(out, 11);
#ifdef SURFACE_VHE_PROBE
    add("Surface Probe M1 v1.3   ");
#else
    add("Surface Probe M1 v1.2   ");
#endif
    dec(page+1); put('/'); dec(PAGES);
    add("   "); line(pages[page].name);
    out->color(out, 15);
    line("");
    pages[page].show();
    line("");
    out->color(out, 14);
    line("N next   P previous   Q/Esc return   Auto 15s/page, exit ~120s");
    out->color(out, 7);
}

Status efi_main(void *image, System *st)
{
    (void)image;
    if (!st || !st->boot || !st->out || !st->out->state || !st->boot->stall)
        return 0x8000000000000003ULL; // EFI_UNSUPPORTED
    out = st->out;
    size_t original = (uint32_t)out->state->attribute;
    inspect(st);
    unsigned page = 0, age = 0;
    draw(page);
    for (unsigned tick = 0; tick < 2 * PAGES * PAGE_TICKS; tick++) {
        if (st->boot->stall(100000)) break;
        int step = 0;
        Key k;
        if (st->in && !st->in->read(st->in, &k)) {
            if (k.scan == 23 || k.unicode == 27 || k.unicode == 'Q' || k.unicode == 'q') break;
            if (k.scan == 1 || k.scan == 4 || k.unicode == 'P' || k.unicode == 'p') step = -1;
            if (k.scan == 2 || k.scan == 3 || k.unicode == 'N' || k.unicode == 'n' ||
                k.unicode == ' ' || k.unicode == '\r') step = 1;
        }
        if (++age >= PAGE_TICKS && !step) step = 1;
        if (step && tick + 1 < 2 * PAGES * PAGE_TICKS) {
            page = (page + PAGES + step) % PAGES;
            draw(page);
            age = 0;
        }
    }
    out->color(out, original);
    line("Returning to firmware");
    return 0;
}

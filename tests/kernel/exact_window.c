// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Exact windows (kernel/patches/surface-desktop/0040) on a model of the kernel's page tables: the kernel's own lines, taken out of the patch by test_pages.py into
// pmap.inc and ml.inc. KERNEL_PAGE: 4096 or 16384. What counts: besides the pieces that were asked for no address has a place, neither while a window is open nor after.
#include <assert.h>
#include <setjmp.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef uint64_t vm_map_address_t, pmap_paddr_t, pt_entry_t, vm_map_size_t; typedef uintptr_t vm_offset_t; typedef uint32_t ppnum_t; typedef int kern_return_t, pt_attr_t;
enum { KERN_SUCCESS, KERN_INVALID_ARGUMENT = 4, KERN_PROTECTION_FAILURE = 2, KERN_RESOURCE_SHORTAGE = 6, KERN_MEMORY_PRESENT = 23 };
#define PAGE_SIZE ((uint64_t)KERNEL_PAGE)
#define PAGE_MASK (PAGE_SIZE - 1)
#define round_page(x) (((x) + PAGE_MASK) & ~PAGE_MASK)
#define atop(x) ((x) / PAGE_SIZE)
#define ARM_PGBYTES 4096ull
#define ARM_PGMASK 4095ull
#define PT_ENTRY_NULL ((pt_entry_t *)0)
#define ARM_PTE_EMPTY 0ull
#define ARM_PTE_TYPE_VALID 3ull
#define ARM_PTE_AF (1ull << 10)
#define ARM_PTE_PNX (1ull << 53)
#define ARM_PTE_NX (1ull << 54)
#define ARM_PTE_AP(x) ((uint64_t)(x) << 6)
enum { AP_RWNA = 0, AP_RONA = 2, VM_WIMG_DEFAULT = 2, VM_WIMG_WCOMB = 6, KMA_KOBJECT = 0x100, KMA_VAONLY = 0x20, VM_KERN_MEMORY_IOKIT = 21, DSB_SY = 15 };
#define pa_to_pte(pa) (pa)
#define wimg_to_pte(wimg, pa) ((uint64_t)((wimg) == VM_WIMG_WCOMB ? 3 : 1) << 2)
#define pmap_get_pt_attr(p) ((const pt_attr_t *)0)
#define pt_attr_leaf_level(a) ((void)(a), 3)
#define LCK_GRP_DECLARE(n, s) int n
#define LCK_MTX_DECLARE(n, g) int n
enum { SPAN = 1024, BASE = 0 };                                          // entries of the model, 4 MB of addresses, two tables
static const vm_map_address_t place = 0xfffffe0010000000ull;
static const uint64_t gPhysBase = 0x8c0000000ull, gPhysSize = 0x40000000ull, adopted = 0x90000000ull;     // one page beside the window that the VM has
static pt_entry_t pte[SPAN], known[SPAN];                                 // what the tables say, and what some processor may still remember
static bool expanded[2], unsaid; static int kernel_pmap, kernel_map, pages, locked, expandFails, allocFails; static vm_map_address_t next; static jmp_buf out; static uint8_t taken[SPAN];
static pt_entry_t *pmap_pte(int p, vm_map_address_t va) { (void)p; assert(!(va & 4095) && va >= place && va < place + SPAN * 4096ull); const unsigned i = (unsigned)((va - place) / 4096); unsaid = true; return expanded[i / 512] ? &pte[i] : 0; }
static kern_return_t pmap_expand(int p, vm_map_address_t va, int o, int l) { (void)p; (void)o; (void)l; assert(!(va & PAGE_MASK)); if (expandFails) return KERN_RESOURCE_SHORTAGE; expanded[(va - place) / 4096 / 512] = true; return KERN_SUCCESS; }
static bool pmap_valid_page(ppnum_t n) { return n == atop(adopted); }
static void look(void) { for (unsigned i = 0; i < SPAN; ++i) if (pte[i]) known[i] = pte[i]; }
static void FLUSH_PTE_STRONG(void) { look(); unsaid = false; }
static void flush_mmu_tlb_region(vm_map_address_t va, uint64_t n) { assert(!unsaid && !(n & 4095)); for (uint64_t i = (va - place) / 4096; i < (va - place + n) / 4096; ++i) known[i] = pte[i]; }
#define __builtin_arm_dsb(x) ((void)(x))
static kern_return_t kmem_alloc(int m, vm_offset_t *va, uint64_t n, int flags, int tag)
{
    (void)m; assert(locked && flags == (KMA_KOBJECT | KMA_VAONLY) && tag == VM_KERN_MEMORY_IOKIT && n && !(n & PAGE_MASK)); if (allocFails) return KERN_RESOURCE_SHORTAGE;
    for (unsigned i = (unsigned)((next - place) / 4096), tries = 0; tries < 2 * SPAN; ++tries, i = (i + (unsigned)(PAGE_SIZE / 4096)) % SPAN) {
        bool room = i + n / 4096 <= SPAN; for (unsigned k = 0; room && k < n / 4096; ++k) room = !taken[i + k];
        if (!room) continue;
        memset(taken + i, 1, n / 4096); *va = place + i * 4096ull; next = place + ((i + n / 4096) % SPAN) * 4096ull; pages += (int)(n / 4096); return KERN_SUCCESS;
    }
    return KERN_RESOURCE_SHORTAGE;
}
static void kmem_free(int m, vm_offset_t va, uint64_t n) { (void)m; assert(locked); for (unsigned i = (unsigned)((va - place) / 4096), k = 0; k < n / 4096; ++k) { assert(taken[i + k] && !pte[i + k] && !known[i + k]); taken[i + k] = 0; --pages; } }
static void lck_mtx_lock(int *l) { (void)l; assert(!locked); locked = 1; }
static void lck_mtx_unlock(int *l) { (void)l; assert(locked); locked = 0; }
static _Noreturn void panic(const char *f, ...) { (void)f; locked = 0; longjmp(out, 1); }
#include "pmap.inc"
#include "ml.inc"
static unsigned places(void) { unsigned n = 0; for (unsigned i = 0; i < SPAN; ++i) n += !!pte[i]; return n; }
// The window at VA shows exactly these pieces, in this way, and its pages nothing else.
static void shows(vm_offset_t va, uint64_t pa, unsigned count, bool write, bool combined)
{
    assert(va && !(va & PAGE_MASK)); const unsigned i = (unsigned)((va - place) / 4096), all = (unsigned)(round_page(count * 4096ull) / 4096);
    for (unsigned k = 0; k < all; ++k) {
        if (k >= count) { assert(!pte[i + k] && !known[i + k]); continue; }
        assert((pte[i + k] & 0xfffffffff000ull) == pa + k * 4096ull && (pte[i + k] & 3) == 3 && pte[i + k] & ARM_PTE_AF && pte[i + k] & ARM_PTE_NX && pte[i + k] & ARM_PTE_PNX);
        assert((pte[i + k] >> 6 & 3) == (write ? AP_RWNA : AP_RONA) && (pte[i + k] >> 2 & 7) == (combined ? 3u : 1u));
    }
}
int main(void)
{
    next = place; const uint64_t at = 0x81003000ull; unsigned opened = 0;
    for (unsigned count = 1; count <= EXACT_MOST; ++count) for (unsigned way = 0; way < 4; ++way) for (unsigned start = 0; start < 4; ++start) {
        const uint64_t pa = at + start * 4096ull; const vm_offset_t va = ml_exact_window_open(pa, count * 4096, way & 1, way & 2);
        shows(va, pa, count, way & 1, way & 2); assert(places() == count); ++opened;
        ml_exact_window_close(va); assert(!places() && !pages && !locked);
    }
    // What is refused, and nothing stays behind: lengths, places off 4 KB, the kernel's window and an adopted page, also when only the last piece touches them.
    const struct { uint64_t pa; uint32_t bytes; } no[] = {{at, 0}, {at, 100}, {at, 4096 + 8}, {at, (EXACT_MOST + 1) * 4096}, {at + 8, 4096}, {gPhysBase, 4096}, {gPhysBase + gPhysSize - 4096, 4096},
        {gPhysBase - 4096, 8192}, {adopted, 4096}, {adopted - 4096, 8192}, {adopted + PAGE_SIZE - 4096, 4096}, {adopted - 3 * 4096, 16384}};
    for (unsigned i = 0; i < sizeof no / sizeof *no; ++i) assert(!ml_exact_window_open(no[i].pa, no[i].bytes, false, false) && !places() && !pages && !locked);
    vm_offset_t a = ml_exact_window_open(gPhysBase - 4096, 4096, true, false), b = ml_exact_window_open(adopted + PAGE_SIZE, 4096, false, false), c, d; shows(a, gPhysBase - 4096, 1, true, false); shows(b, adopted + PAGE_SIZE, 1, false, false);
    ml_exact_window_close(a); ml_exact_window_close(b);
    // One piece in two ways at once: no. In the same way, or beside each other: yes.
    a = ml_exact_window_open(at, 8192, true, false); assert(a && !ml_exact_window_open(at + 4096, 4096, false, true) && !ml_exact_window_open(at - 4096, 8192, false, true));
    b = ml_exact_window_open(at + 4096, 4096, false, false); c = ml_exact_window_open(at + 8192, 4096, false, true); d = ml_exact_window_open(at - 4096, 4096, false, true); shows(b, at + 4096, 1, false, false); shows(c, at + 8192, 1, false, true); shows(d, at - 4096, 1, false, true);
    ml_exact_window_close(a); shows(b, at + 4096, 1, false, false); ml_exact_window_close(b); ml_exact_window_close(c); ml_exact_window_close(d); assert(!places() && !pages);
    // No room for one more, no addresses, no table.
    vm_offset_t many[EXACT_WINDOWS]; for (unsigned i = 0; i < EXACT_WINDOWS; ++i) assert((many[i] = ml_exact_window_open(at + i * 8192ull, 4096, false, false))); assert(!ml_exact_window_open(at, 4096, false, false));
    for (unsigned i = 0; i < EXACT_WINDOWS; ++i) ml_exact_window_close(many[(i * 7 + 3) % EXACT_WINDOWS]);
    assert(!places() && !pages); allocFails = 1; assert(!ml_exact_window_open(at, 4096, false, false) && !locked); allocFails = 0; memset(expanded, 0, sizeof expanded); expandFails = 1; assert(!ml_exact_window_open(at, 4096, false, false) && !pages && !locked); expandFails = 0;
    assert((a = ml_exact_window_open(at, 4096, false, false))); if (!setjmp(out)) { ml_exact_window_close(a + PAGE_SIZE); assert(!"a window that is none was closed"); } ml_exact_window_close(a);
    printf("exact windows, pages of %u: %u opened and closed, ok\n", KERNEL_PAGE, opened); return 0;
}

// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.1.7. What the loader leaves for the end: page tables with the memory that the firmware keeps for itself after the start
// (EFI_MEMORY_RUNTIME), each at its own address, and where its ResetSystem is. platform/SurfaceOff.cpp has the firmware switch the machine off
// with them. Linux does it the same way on every arm64 machine with these services (drivers/firmware/efi/reboot.c, arm-runtime.c, read as
// specifications), and falls back on PSCI, which was the only way here until 27.3-0.1.6. UEFI 2.11, 2.3.6 and 8.5.1.
//
// Plain C for the loader, the driver and tests/platform/poweroff.cpp. Tables of 4 KiB with four levels, as the firmware itself has them.
#pragma once
#ifndef __cplusplus
#define X2_STATIC_ASSERT(c, name) typedef char name[(c) ? 1 : -1]
#else
#define X2_STATIC_ASSERT(c, name) static_assert(c, #name)
#endif

#define X2_OFF_MAGIC   0x46464f32u     // "2OFF"
#define X2_OFF_PAGE    4096ULL
#define X2_OFF_BLOCK   (512 * X2_OFF_PAGE)
#define X2_OFF_PAGES   64u             // the record and the tables
#define X2_OFF_LIMIT   (1ULL << 48)
// Stages: Ready by the loader. The driver: Hooked at the start, Called before it goes to the firmware, Back when that has not switched off.
enum { X2OffReady = 1, X2OffHooked = 2, X2OffCalled = 3, X2OffBack = 4 };

typedef struct {
    unsigned int magic, bytes;          // all the pages
    unsigned long long self, root, reset;       // physical addresses
    unsigned int regions, used, stage, zero;
    unsigned long long check;           // of what is before the stage
} X2OffRecord;
X2_STATIC_ASSERT(sizeof(X2OffRecord) == 56, X2OffRecordSize);

static inline unsigned long long X2OffCheck(const X2OffRecord *r)
{
    unsigned long long v = r->magic;
    v = v * 1099511628211ULL ^ r->bytes;
    v = v * 1099511628211ULL ^ r->self;
    v = v * 1099511628211ULL ^ r->root;
    v = v * 1099511628211ULL ^ r->reset;
    v = v * 1099511628211ULL ^ r->regions;
    return v * 1099511628211ULL ^ r->used;
}

// AREA is where the pages are for the caller, SELF where they are for the processor. Cleared here.
static inline int X2OffBegin(void *area, unsigned long long self, unsigned long long reset)
{
    unsigned long long *w = (unsigned long long *)area;
    X2OffRecord *r = (X2OffRecord *)area;
    unsigned int i;
    if (!self || (self & (X2_OFF_PAGE - 1)) || self >= X2_OFF_LIMIT || !reset || (reset & 3)) return 0;
    for (i = 0; i < X2_OFF_PAGES * 512; ++i) w[i] = 0;
    r->magic = X2_OFF_MAGIC;
    r->bytes = (unsigned int)(X2_OFF_PAGES * X2_OFF_PAGE);
    r->self = self;
    r->root = self + X2_OFF_PAGE;
    r->reset = reset;
    r->used = 2;
    return 1;
}

// One region at its own address. Attributes for the kernel's MAIR (the driver looks whether it has them): 0 memory with all caches, 3 device.
// All of it can be written and memory can be run: the firmware's code and data are not told apart in every map. 0 when it does not fit.
static inline int X2OffMap(void *area, unsigned long long at, unsigned long long pages, int device)
{
    X2OffRecord *r = (X2OffRecord *)area;
    const unsigned long long self = r->self;
    // Present, a page or a block; accessed; not global; not for user programs. Memory is shared with the other processors.
    const unsigned long long bits = 1ULL << 0 | 1ULL << 10 | 1ULL << 11 | 1ULL << 54 | (device ? 3ULL << 2 | 1ULL << 53 : 3ULL << 8);
    unsigned long long end;
    if ((at & (X2_OFF_PAGE - 1)) || !pages || pages > X2_OFF_LIMIT / X2_OFF_PAGE || at >= X2_OFF_LIMIT) return 0;
    end = at + pages * X2_OFF_PAGE;
    if (end > X2_OFF_LIMIT) return 0;
    while (at < end) {
        unsigned long long *table = (unsigned long long *)((char *)area + X2_OFF_PAGE);
        unsigned int shift, last = !(at & (X2_OFF_BLOCK - 1)) && end - at >= X2_OFF_BLOCK ? 21 : 12;
        unsigned long long *entry;
        for (shift = 39; shift > last; shift -= 9) {
            entry = table + (at >> shift & 511);
            if (!*entry) {
                if (r->used >= X2_OFF_PAGES) return 0;
                *entry = (self + r->used++ * X2_OFF_PAGE) | 3;
            } else if ((*entry & 3) != 3) return 0;     // a block of another region
            table = (unsigned long long *)((char *)area + ((*entry & 0xfffffffff000ULL) - self));
        }
        entry = table + (at >> last & 511);
        if (*entry) return 0;                           // two regions at one place
        *entry = at | bits | (last == 12 ? 2 : 0);
        at += 1ULL << last;
    }
    ++r->regions;
    return 1;
}

static inline void X2OffSeal(void *area)
{
    X2OffRecord *r = (X2OffRecord *)area;
    r->check = X2OffCheck(r);
    r->stage = X2OffReady;
}

static inline int X2OffValid(const X2OffRecord *r, unsigned long long self)
{
    return r->magic == X2_OFF_MAGIC && r->bytes == X2_OFF_PAGES * X2_OFF_PAGE && r->self == self && r->root == self + X2_OFF_PAGE &&
           r->regions && r->used <= X2_OFF_PAGES && r->stage == X2OffReady && r->check == X2OffCheck(r);
}

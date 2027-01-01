// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// shared_region_pager_match() as it is after patch 0041 (match.inc, by test_program_start.py) on a list of pagers: the same pager is found as by comparing everything, and the
// description is only read when it is another one in memory.
#undef NDEBUG
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint64_t vm_object_offset_t, mach_vm_address_t, mach_vm_offset_t, mach_vm_size_t;
typedef struct object { struct object *vo_copy; } *vm_object_t;
typedef void *memory_object_t;
typedef char *vm_shared_region_slide_info_entry_t;
typedef struct info { uint32_t si_slide; bool si_ptrauth; mach_vm_offset_t si_start, si_end; vm_object_t si_slide_object; mach_vm_size_t si_slide_info_size; vm_shared_region_slide_info_entry_t si_slide_info_entry; } *vm_shared_region_slide_info_t;
typedef struct pager { struct pager *next; vm_object_t srp_backing_object; vm_object_offset_t srp_backing_offset; uint64_t srp_jop_key; vm_shared_region_slide_info_t srp_slide_info; int srp_ref_count; } *shared_region_pager_t;
static shared_region_pager_t shared_region_pager_queue; static int shared_region_pager_lock, locked; static uint64_t compared; static unsigned set_up;
#define queue_iterate(head, elt, type, field) for (elt = *(head); elt; elt = elt->next)
static void lck_mtx_lock(int *l) { assert(l == &shared_region_pager_lock && !locked++); }
static void lck_mtx_unlock(int *l) { assert(l == &shared_region_pager_lock && locked-- == 1); }
static void os_ref_retain_locked_raw(int *n, void *g) { assert(locked && !g); ++*n; }
static memory_object_t shared_region_pager_setup(vm_object_t o, vm_object_offset_t at, vm_shared_region_slide_info_t i, uint64_t key) { assert(!locked && o && i); (void)at; (void)key; ++set_up; return NULL; }
static int counted(const void *a, const void *b, size_t n) { compared += n; return memcmp(a, b, n); }
#define memcmp counted
#include "match.inc"
#undef memcmp
enum { Long = 300000 };
int main(void)
{
    struct object file = {0}, copy = {0}, other = {0}; file.vo_copy = &copy; other.vo_copy = &other; static char words[3][Long]; for (int i = 0; i < Long; ++i) words[0][i] = words[1][i] = words[2][i] = (char)(i * 7); words[2][Long - 1] ^= 1;
    struct info mine = {0x4000, true, 0x10000, 0x90000, &file, Long, words[0]}, alike = mine, changed = mine; alike.si_slide_info_entry = words[1]; changed.si_slide_info_entry = words[2];
    struct pager last = {NULL, &copy, 0x10000, 42, &mine, 1}, wrong[8]; struct info i[8];
    // In front of the right one: eight that differ in one thing each.
    for (int k = 0; k < 8; ++k) { i[k] = mine; wrong[k] = last; wrong[k].srp_slide_info = &i[k]; wrong[k].next = k ? &wrong[k - 1] : &last; }
    wrong[0].srp_backing_object = &other; wrong[1].srp_backing_offset = 0x20000; i[2].si_ptrauth = false; wrong[3].srp_jop_key = 43; i[4].si_slide = 0; i[5].si_end += 0x4000; i[6].si_slide_object = &other; i[7].si_slide_info_size -= 8;
    shared_region_pager_queue = &wrong[7];
    // The very same description, as at every start of a program: found, and not one byte of it read.
    assert(shared_region_pager_match(&file, 0x10000, &mine, 42) == &last && last.srp_ref_count == 2 && !compared && !set_up);
    // The same words elsewhere in memory, as in a second region: compared as before, and found.
    assert(shared_region_pager_match(&file, 0x10000, &alike, 42) == &last && last.srp_ref_count == 3 && compared == Long && !set_up);
    // One bit in the last byte differs: compared, not taken, and a new pager is made.
    assert(!shared_region_pager_match(&file, 0x10000, &changed, 42) && last.srp_ref_count == 3 && compared == 2 * Long && set_up == 1);
    assert(!shared_region_pager_match(&file, 0x10000, &mine, 44) && !shared_region_pager_match(&file, 0x30000, &mine, 42) && compared == 2 * Long && set_up == 3 && !locked);
    for (int k = 0; k < 8; ++k) assert(wrong[k].srp_ref_count == 1);
    puts("a pager is found as before, and its own description is not read"); return 0;
}

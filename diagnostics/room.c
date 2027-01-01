// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// room [MOST]: how much memory can a program still have before the system compresses or swaps for it? For comparing two kernels, above all pages of 4 and 16 KB, after the
// same time since the start and with the same programs open. What is called free says little: files fill it up, and the system takes it back when it is needed.
// Takes 128 MB at a time, writes to every page and waits a moment, until pages are compressed or swapped out, or MOST GB (24) are had. Then everything is given back.
// It is a coarse measure: the first page is compressed somewhere between the moment when nothing is free and 3 GB later (measured on the Surface with both sizes), and programs give back
// memory when it gets short, so a second run finds more. Compare what programs and kernel hold before the first run, and that over several starts.
// First what the memory is used for, in MB, and last the room. clang -O2 -o room diagnostics/room.c
#include <mach/mach.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/sysctl.h>
#include <unistd.h>
static vm_statistics64_data_t look(void) { vm_statistics64_data_t s = {0}; mach_msg_type_number_t n = HOST_VM_INFO64_COUNT; host_statistics64(mach_host_self(), HOST_VM_INFO64, (host_info64_t)&s, &n); return s; }
static unsigned long long mb(uint64_t pages) { return pages * vm_kernel_page_size >> 20; }
int main(int c, char **v)
{
    const int most = c > 1 ? atoi(v[1]) : 24; enum { PIECE = 128 << 20 }; static char *had[1024]; int n = 0;
    if (most < 1 || most > 128) { fputs("room [GB]\n", stderr); return 2; }
    struct timeval start = {0}; size_t size = sizeof start; sysctlbyname("kern.boottime", &start, &size, 0, 0); struct timeval t; gettimeofday(&t, 0);
    uint64_t usable = 0; size = sizeof usable; if (sysctlbyname("hw.memsize_usable", &usable, &size, 0, 0)) { size = sizeof usable; sysctlbyname("hw.memsize", &usable, &size, 0, 0); }
    const vm_statistics64_data_t a = look();
    printf("pages of %lu KB, %ld s after the start, %llu MB usable\n", (unsigned long)(vm_kernel_page_size >> 10), (long)(t.tv_sec - start.tv_sec), (unsigned long long)(usable >> 20));
    printf("free %llu  files %llu  programs %llu  wired %llu  compressed into %llu MB\n", mb(a.free_count), mb(a.external_page_count), mb(a.internal_page_count), mb(a.wire_count), mb(a.compressor_page_count));
    vm_statistics64_data_t b = a;
    while (n < most * 8 && b.compressions == a.compressions && b.swapouts == a.swapouts) {
        char *p = mmap(0, PIECE, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0); if (p == MAP_FAILED) break;
        for (size_t i = 0; i < PIECE; i += 4096) p[i] = (char)(i >> 12 | 1);
        had[n++] = p; usleep(20000); b = look();
    }
    printf("room %.2f GB, then %llu pages compressed, %llu swapped out\n", n / 8.0, b.compressions - a.compressions, b.swapouts - a.swapouts);
    while (n) munmap(had[--n], PIECE);
    return 0;
}

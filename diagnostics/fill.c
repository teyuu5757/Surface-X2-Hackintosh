// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.8.1. fill GB [easy]: takes that much memory with contents that cannot be compressed, and then compares all of it. With more than the machine has, the
// system has to swap. EASY: contents as programs have them, to about a quarter (mostly zeros, addresses, one value all over, and every sixteenth block as before), so
// that the system compresses and need not swap. Says how long each GB took, how much is free, how much is swapped, and how many pages were compressed and restored.
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/sysctl.h>
#include <unistd.h>
static double now(void) { static mach_timebase_info_data_t t; if (!t.denom) mach_timebase_info(&t); return (double)mach_absolute_time() * t.numer / t.denom / 1e9; }
static void say(const char *w, int g, double s) { struct xsw_usage x; size_t n = sizeof x; sysctlbyname("vm.swapusage", &x, &n, 0, 0); int f; n = sizeof f; sysctlbyname("kern.memorystatus_level", &f, &n, 0, 0); printf("%s %2d GB %5.2f s  free %d%%  swap %.0f MB\n", w, g, s, f, x.xsu_used / 1e6); fflush(stdout); }
static uint64_t word(uint64_t r, size_t i, int easy)
{
    const size_t block = i >> 11; // 16 KB
    switch (easy ? block % 16 : 0) { case 0: return r; case 1: case 2: case 3: return (block & 0xffffff) * 0x100000001ull; case 4: case 5: case 6: case 7: case 8: case 9: return r & 7 ? 0 : r >> 32; default: return 0x100000000ull + (r & 0xffff0); }
}
static void counts(void) { vm_statistics64_data_t s; mach_msg_type_number_t n = HOST_VM_INFO64_COUNT; if (!host_statistics64(mach_host_self(), HOST_VM_INFO64, (host_info64_t)&s, &n)) printf("compressed %llu restored %llu pages since the start, %u MB hold %llu MB\n", s.compressions, s.decompressions, (unsigned)(s.compressor_page_count * vm_kernel_page_size >> 20), (unsigned long long)(s.total_uncompressed_pages_in_compressor * vm_kernel_page_size >> 20)); fflush(stdout); }
int main(int c, char **v)
{
    const int easy = c == 3 && !strcmp(v[2], "easy");
    if (c != 2 && !easy) { fputs("fill GB [easy]\n", stderr); return 2; }
    int gb = atoi(v[1]); if (gb < 1 || gb > 64) return 2; uint64_t r = 88172645463325252ull ^ getpid(); char *p[64];
    for (int g = 0; g < gb; ++g) { double t = now(); p[g] = mmap(0, 1 << 30, 3, MAP_ANON | MAP_PRIVATE, -1, 0); uint64_t *q = (uint64_t *)p[g]; for (size_t i = 0; i < (1 << 30) / 8; ++i) { r ^= r << 13; r ^= r >> 7; r ^= r << 17; q[i] = word(r, i, easy); } say("fill", g + 1, now() - t); }
    counts();
    r = 88172645463325252ull ^ getpid();
    for (int g = 0; g < gb; ++g) { double t = now(); uint64_t *q = (uint64_t *)p[g]; for (size_t i = 0; i < (1 << 30) / 8; ++i) { r ^= r << 13; r ^= r >> 7; r ^= r << 17; if (q[i] != word(r, i, easy)) { printf("WRONG at %d GB + %zu\n", g, i * 8); return 1; } } say("read", g + 1, now() - t); }
    counts();
    return 0;
}

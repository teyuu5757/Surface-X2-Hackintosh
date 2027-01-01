// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.8.1. fill GB: takes that much memory with contents that cannot be compressed, and then compares all of it. With more than the machine has, the
// system has to swap. Says how long each GB took, how much is free and how much is swapped.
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
int main(int c, char **v)
{
    if (c != 2) { fputs("fill GB\n", stderr); return 2; }
    int gb = atoi(v[1]); uint64_t r = 88172645463325252ull ^ getpid(); char *p[64];
    for (int g = 0; g < gb; ++g) { double t = now(); p[g] = mmap(0, 1 << 30, 3, MAP_ANON | MAP_PRIVATE, -1, 0); uint64_t *q = (uint64_t *)p[g]; for (size_t i = 0; i < (1 << 30) / 8; ++i) { r ^= r << 13; r ^= r >> 7; r ^= r << 17; q[i] = r; } say("fill", g + 1, now() - t); }
    r = 88172645463325252ull ^ getpid();
    for (int g = 0; g < gb; ++g) { double t = now(); uint64_t *q = (uint64_t *)p[g]; for (size_t i = 0; i < (1 << 30) / 8; ++i) { r ^= r << 13; r ^= r >> 7; r ^= r << 17; if (q[i] != r) { printf("WRONG at %d GB + %zu\n", g, i * 8); return 1; } } say("read", g + 1, now() - t); }
    return 0;
}

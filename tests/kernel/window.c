// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
#include <assert.h>
#include <stdio.h>
#include "../../boot/SurfaceWindow.h"

int main(void) {
    const unsigned long long start = 0x8c0000000ULL, fb = 0xf9a20000, bytes = 22118400;
    const unsigned long long kva = 0xfffffff007004000ULL, pages = SURFACE_WINDOW / 4096;
    assert(SurfaceVideoFits(fb, 11520, 2880, 1920, bytes));
    assert(!SurfaceVideoFits(fb + 1, 11520, 2880, 1920, bytes));
    assert(!SurfaceVideoFits(fb, 11520, 2880, 1920, bytes - 1));
    assert(!SurfaceVideoFits(fb, 11520, 2881, 1920, bytes));
    assert(!SurfaceVideoFits(fb, 0, 1, 1, 0));
    assert(!SurfaceVideoFits(SURFACE_LIMIT - 4096, 11520, 2880, 1920, bytes));
    assert(SurfaceCandidate(start, pages + 4, kva, fb, bytes) == start + 0x4000);
    assert(SurfaceCandidate(start + 4096, pages + 515, kva, fb, bytes) == start + SURFACE_BLOCK + 0x4000);
    assert(!SurfaceCandidate(start, pages + 3, kva, fb, bytes));
    assert(!SurfaceCandidate(start + 4096, pages + 514, kva, fb, bytes));
    assert(!SurfaceCandidate(0, pages, kva, fb, bytes));
    assert(!SurfaceCandidate(start, pages * 2, kva + 1, fb, bytes));
    assert(!SurfaceCandidate(start, pages * 2, kva, start + pages, bytes));
    assert(!SurfaceCandidate(start, ~0ULL, kva, fb, bytes));
    assert(!SurfaceCandidate(SURFACE_LIMIT - SURFACE_WINDOW, pages + 4, kva, fb, bytes));
    puts("PASS Surface GOP and 4 GiB window boundaries");
}

// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Exercise the very same interval predicates as DarwinBoot, in both passes.
#include <assert.h>
#include <stdint.h>
#include "SurfaceRanges.h"

int main(void)
{
    const uint64_t ram = 0x8c0000000ULL, pages = (13ULL << 30) >> 12;
    const uint64_t video = 0x48000000, frame = 0x1800000, bias = 16384;
    SURFACE_RANGES r;
    for (unsigned gib = 4; gib <= 12; gib += 4) {
        const uint64_t size = (uint64_t)gib << 30;
        const uint64_t base = SurfaceCandidateForSize(ram, pages, 0x7004000, video, frame, size);
        assert(base == ram + bias);
        assert(SurfaceCandidateForSize(ram, (size + bias - 1) >> 12, bias, video, frame, size) == 0);
        assert(SurfaceCandidateForSize(ram, (size + bias) >> 12, bias, video, frame, size) == base);
        assert(SurfaceRangeBegin(&r, base, size, video, frame));
        assert(r.First == ram && r.End == base + size && !r.Owners);
        assert(SurfaceRangeAdd(&r, ram - 4096, 1, 0) && SurfaceRangeAdd(&r, r.End, 1, 0));
        assert(SurfaceRangeAdd(&r, ram, pages, 1) && r.Owners == 1);
        assert(!SurfaceRangeAdd(&r, ram, pages, 1)); // alias
        assert(!SurfaceRangeAdd(&r, ram, 1, 0)); // hidden prefix
        assert(!SurfaceRangeAdd(&r, base + size / 2, 1, 0));
        assert(!SurfaceRangeAdd(&r, r.End - 4096, 2, 0));
        assert(SurfaceRangeBegin(&r, base, size, video, frame));
        assert(!SurfaceRangeAdd(&r, ram, pages, 0)); // reserved/runtime
        assert(!SurfaceRangeAdd(&r, base, size >> 12, 1)); // missing prefix
        assert(!SurfaceRangeAdd(&r, ram, (size + bias) / 4096 - 1, 1));
        assert(SurfaceRangeAdd(&r, ram, (size + bias) / 4096, 1) && r.Owners == 1);
        assert(!SurfaceRangeBegin(&r, base, size, ram, bias));
        assert(!SurfaceRangeBegin(&r, base, size, base + size - 4096, frame));
        assert(!SurfaceCandidateForSize(ram, pages, bias, ram, frame, size));
        assert(!SurfaceRangeBegin(&r, SURFACE_LIMIT - size + 4096, size, video, frame));
    }
    // What macOS gets: it fits into the piece that the firmware leaves, with less than 2 MiB to spare, and into no smaller one.
    {
        const uint64_t offset = 0x7004000 & (SURFACE_BLOCK - 1), base = SurfaceCandidateForSize(ram, pages, 0x7004000, video, frame, SURFACE_LARGE);
        assert(base == ram + offset && base + SURFACE_LARGE <= ram + pages * 4096 && base + SURFACE_LARGE > ram + pages * 4096 - (2ULL << 20) && SURFACE_LARGE == 0x33fe00000ULL);
        assert(!SurfaceCandidateForSize(ram, (12ULL << 30) >> 12, 0x7004000, video, frame, SURFACE_LARGE));
        assert(SurfaceRangeBegin(&r, base, SURFACE_LARGE, video, frame) && SurfaceRangeAdd(&r, ram, pages, 1) && r.Owners == 1);
    }
    assert(!SurfaceRangeBegin(&r, ram, 0, video, frame));
    assert(!SurfaceRangeBegin(&r, ram, 16ULL << 30, video, frame));
    assert(!SurfaceRangeBegin(&r, ram + 1, SURFACE_WINDOW, video, frame));
    assert(!SurfaceRangeBegin(&r, 0, SURFACE_WINDOW, video, frame));
    assert(!SurfaceRangeBegin(&r, ram, SURFACE_WINDOW, video, UINT64_MAX));
    assert(!SurfaceCandidateForSize(ram, pages, bias, video, frame, 6ULL << 30));
    assert(SurfaceRangeBegin(&r, ram, SURFACE_WINDOW, video, frame));
    assert(!SurfaceRangeAdd(&r, ram, UINT64_MAX, 1));
    assert(!SurfaceRangeAdd(&r, UINT64_MAX - 4095, 1, 0));
    assert(!SurfaceRangeAdd(&r, ram + 1, pages, 1));
    assert(!SurfaceRangeAdd(&r, ram, 0, 1));
    assert(!r.Owners);
    assert(SurfaceCandidate(ram, pages, bias, video, frame) == ram + bias);
}

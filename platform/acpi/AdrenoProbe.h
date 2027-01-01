// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Surface 2076, M7.1. Static evidence only. No AML evaluation, MMIO or DMA.
// See docs/en/surface-m7.md for the scope of each match.
#pragma once
#if !defined(M61_HID) && !defined(M7_KERNEL)
#include "SamAcpi.h"
#endif
#ifndef M7_KERNEL

typedef struct {
    unsigned window, irqCount, irq[3];
} M7GpuResources;

static inline int M7GpuTable(const unsigned char *p, unsigned n, const char *name)
{
    if (!p || n < 36 || n > 1024 * 1024 || !M61Eq(p, 4, name) || M61U32(p + 4) != n)
        return 0;
    unsigned sum = 0;
    for (unsigned i = 0; i < n; ++i) sum += p[i];
    return !(sum & 255);
}

// The Surface firmware puts the display and GPU in different descriptors of
// GPU0.GBUF. An eDP match alone says nothing about the 3D aperture.
static inline int M7GpuBuffer(const unsigned char *p, unsigned at, unsigned end,
                              M7GpuResources *out)
{
    unsigned bytes, stop;
    if (!M61Package(p, end, &at, &stop) || !M61Integer(p, stop, &at, &bytes) ||
        bytes != stop - at) return 0;
    int afterGpu = 0;
    while (at < stop) {
        const unsigned char *d = p + at;
        if (d[0] == 0x79) return stop - at == 2 && out->window;
        if (!(d[0] & 0x80) || stop - at < 3) return 0;
        unsigned len = 3 + d[1] + (d[2] << 8);
        if (len > stop - at) return 0;
        if (d[0] == 0x86 && len == 12 && d[3] == 1 && M61U32(d + 4) == 0x03d00000) {
            if (out->window || M61U32(d + 8) != 0x100000) return 0;
            out->window = M61U32(d + 4);
            afterGpu = 1;
        } else if (afterGpu && d[0] == 0x89 && len == 9 && d[4] == 1) {
            // Preserve the raw GSIVs. Their order does not identify their roles.
            if (out->irqCount < 3) out->irq[out->irqCount++] = M61U32(d + 5);
        } else {
            afterGpu = 0;
        }
        at += len;
    }
    return 0;
}

static inline int M7GpuDsdt(const unsigned char *p, unsigned n, M7GpuResources *out)
{
    M7GpuResources found = {0, 0, {0, 0, 0}};
    *out = found;
    if (!M7GpuTable(p, n, "DSDT")) return 0;
    for (unsigned i = 36; i + 7 <= n; ++i) {
        if (p[i] != 0x5b || p[i + 1] != 0x82) continue;
        unsigned at = i + 2, end, next;
        if (!M61Package(p, n, &at, &end) || !M61Eq(p + at, end - at, "GPU0")) continue;
        at += 4;
        // Match the reference firmware's ordered names inside this DeviceOp.
        static const char hid[] = "\x08GHID\x0dQCOM0F36";
        if (found.window || end - at < sizeof(hid) || !M61Eq(p + at, end - at, hid) ||
            p[at + sizeof(hid) - 1]) return 0;
        at += sizeof(hid);
        if (!M61Eq(p + at, end - at, "\x08GDEP\x12")) return 0;
        at += 6;
        if (!M61Package(p, end, &at, &next) || !M61Eq(p + next, end - next, "\x08GBUF\x11") ||
            !M7GpuBuffer(p, next + 6, end, &found)) return 0;
    }
    if (!found.window) return 0;
    *out = found;
    return 1;
}

// Bits indicate individual point mappings. Require all three for a full match.
#define M7_GPU_STREAMS ((1u << 0) | (1u << 1) | (1u << 5))
// Expected point mappings from the public 2076 reference. Compare both ends
// rather than treating a display stream or a CPU address as a GPU DMA route.
static inline unsigned M7NamedStreams(const unsigned char *p, unsigned n, unsigned display)
{
    if (!M7GpuTable(p, n, "IORT") || n < 48) return 0;
    unsigned nodes = M61U32(p + 36), at = M61U32(p + 40);
    if (nodes > 4096 || at < 48 || at >= n) return 0;
    unsigned smmu = 0, gpu = 0;
    for (unsigned i = 0; i < nodes; ++i) {
        if (n - at < 16) return 0;
        const unsigned char *q = p + at;
        unsigned size = q[1] | (q[2] << 8), count = M61U32(q + 8), off = M61U32(q + 12);
        if (size < 16 || size > n - at ||
            (count && (off < 16 || off > size || count > (size - off) / 20))) return 0;
        if ((q[0] == 3 || q[0] == 4) && size >= 24 &&
            M61U32(q + 16) == (display ? 0x15000000u:0x03da0000u) && !M61U32(q + 20)) {
            if (smmu || q[0] != 3 || size < 76 || M61U32(q + 24) != (display ? 0x100000u:0x40000u) ||
                M61U32(q + 28) || M61U32(q + 32) != 3) return 0;
            smmu = at;
        }
        if (q[0] == 1 && count && off >= 39 &&
            M61Eq(q + 29, off - 29, "\\_SB.GPU0") && !q[38]) {
            if (gpu) return 0;
            gpu = at;
        }
        at += size;
    }
    if (!gpu || !smmu || at != n) return 0;
    static const unsigned inputs[] = {0x3030000, 0x3030080, 0x3030060, 0x30000, 0x30001};
    static const unsigned streams[] = {0, 1, 5, 0x1de0, 0x1de2};
    const unsigned *input=inputs+(display ? 3:0), *sid=streams+(display ? 3:0);
    unsigned seen = 0;
    at = M61U32(p + 40);
    for (unsigned i = 0; i < nodes; ++i) {
        const unsigned char *q = p + at;
        unsigned count = M61U32(q + 8), off = M61U32(q + 12);
        for (unsigned j = 0; j < count; ++j) {
            const unsigned char *m = q + off + j * 20;
            unsigned src = M61U32(m), span = M61U32(m + 4), dst = M61U32(m + 8);
            unsigned ref = M61U32(m + 12), flags = M61U32(m + 16);
            if (at != gpu && ref != smmu) continue;
            if (flags || span > ~src || span > ~dst) return 0;
            for (unsigned k = 0; k < (display ? 2u:3u); ++k) {
                if (!(at == gpu && input[k] >= src && input[k] - src <= span) &&
                    !(ref == smmu && sid[k] >= dst && sid[k] - dst <= span)) continue;
                unsigned bit = 1u << (display ? k:sid[k]);
                if (at != gpu || ref != smmu || span || src != input[k] || dst != sid[k] ||
                    (seen & bit)) return 0;
                seen |= bit;
            }
        }
        at += q[1] | (q[2] << 8);
    }
    return seen;
}

static inline unsigned M7GpuStreams(const unsigned char *p, unsigned n)
{
    return M7NamedStreams(p,n,0);
}

static inline unsigned M7DisplayStreams(const unsigned char *p, unsigned n)
{
    return M7NamedStreams(p,n,1);
}

#endif
// Mahua Gen8. The mask must come from a separate qualified slice read.
// This is the canonical driver ID, not a raw register or an MMIO address.
static inline unsigned M7GpuGeometry(unsigned family, unsigned mask, unsigned *gmemBytes)
{
    *gmemBytes = 0;
    if (family != 0x44060000 || !mask || (mask & ~7u)) return 0;
    unsigned slices = (mask & 1) + ((mask >> 1) & 1) + (mask >> 2);
    *gmemBytes = slices * (5376u * 1024u);
    return family | (slices << 4);
}

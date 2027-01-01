// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Shared by the opt-in DarwinBoot build and host tests. Inputs are bytes except
// for UEFI pages. The returned address is only a candidate for AllocatePages.
#ifndef SURFACE_WINDOW_H
#define SURFACE_WINDOW_H

// k27 starts with a single TTBR0 L0[0] mapping and TCR.IPS = 40 bits.
// Constrain the loader to the smaller identity range even on a 44-bit CPU.
#define SURFACE_LIMIT  (1ULL << 39)
#define SURFACE_WINDOW (4ULL << 30)
#define SURFACE_BLOCK  (2ULL << 20)
// For macOS: the largest free piece of memory that the firmware has is 13 GiB (measured, docs/zh-CN/surface-probe.md). Since 27.3-1.0.1 all of it but for
// 2 MiB, which the kernel's place in its block needs: 64 MiB were left for the firmware before, but it takes nothing for itself so high up (the piece is
// whole in every map that we have). The rest of the machine's memory comes later, from platform/MoreMemory.h.
#define SURFACE_LARGE  (13310ULL << 20)

static inline int
SurfaceVideoFits (unsigned long long Base, unsigned long long RowBytes,
                  unsigned long long Width, unsigned long long Height,
                  unsigned long long Bytes)
{
  return Base && !(Base & 4095) && Base < SURFACE_LIMIT &&
         Width >= 64 && Height >= 128 && RowBytes && !(RowBytes & 3) && Width <= RowBytes / 4 &&
         Bytes <= SURFACE_LIMIT - Base && Height <= Bytes / RowBytes;
}

static inline unsigned long long
SurfaceCandidateForSize (unsigned long long Start, unsigned long long Pages,
                  unsigned long long KernelBase, unsigned long long Video,
                  unsigned long long VideoBytes, unsigned long long Size)
{
  unsigned long long End, Candidate;
  if (Size != SURFACE_WINDOW && Size != (8ULL << 30) && Size != (12ULL << 30) && Size != SURFACE_LARGE) return 0;
  if ((Start & 4095) || Start >= SURFACE_LIMIT || !Pages ||
      Pages > (SURFACE_LIMIT - Start) / 4096 || (KernelBase & 4095) ||
      !Video || !VideoBytes || Video >= SURFACE_LIMIT || VideoBytes > SURFACE_LIMIT - Video) {
    return 0;
  }
  End = Start + Pages * 4096;
  if (Video < End && Start < Video + VideoBytes) { return 0; }
  if (Start < SURFACE_WINDOW) { Start = SURFACE_WINDOW; } // keep all low 4 GiB out
  Candidate = ((Start + SURFACE_BLOCK - 1) & ~(SURFACE_BLOCK - 1)) +
              (KernelBase & (SURFACE_BLOCK - 1));
  if (Candidate >= End || End - Candidate < Size) { return 0; }
  return Candidate;
}

static inline unsigned long long
SurfaceCandidate (unsigned long long Start, unsigned long long Pages,
                  unsigned long long KernelBase, unsigned long long Video,
                  unsigned long long VideoBytes)
{
  return SurfaceCandidateForSize (Start, Pages, KernelBase, Video, VideoBytes, SURFACE_WINDOW);
}
#endif

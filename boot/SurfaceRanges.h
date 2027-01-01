// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Half-open intervals. One eligible descriptor must cover both the requested
// window and the prefix mapped by the first 2 MiB block. Before allocation
// it must be conventional RAM. After allocation it must be loader code.
#ifndef SURFACE_RANGES_H
#define SURFACE_RANGES_H
#include "SurfaceWindow.h"

typedef struct {
  unsigned long long First, End;
  unsigned Owners;
} SURFACE_RANGES;

static inline int
SurfaceRangeBegin (SURFACE_RANGES *R, unsigned long long Base, unsigned long long Size,
                   unsigned long long Video, unsigned long long VideoBytes)
{
  if (Size != (4ULL << 30) && Size != (8ULL << 30) && Size != (12ULL << 30) && Size != SURFACE_LARGE) return 0;
  if (Base < SURFACE_WINDOW || (Base & 4095) || Base > SURFACE_LIMIT - Size ||
      !Video || !VideoBytes || Video >= SURFACE_LIMIT || VideoBytes > SURFACE_LIMIT - Video) return 0;
  R->First = Base & ~(SURFACE_BLOCK - 1);
  R->End = Base + Size;
  R->Owners = 0;
  return Video >= R->End || Video + VideoBytes <= R->First;
}

static inline int
SurfaceRangeAdd (SURFACE_RANGES *R, unsigned long long Start, unsigned long long Pages, int Owned)
{
  unsigned long long End;
  if (!Pages || (Start & 4095) || Pages > ((~0ULL - Start) >> 12)) return 0;
  End = Start + (Pages << 12);
  if (End <= R->First || Start >= R->End) return 1;
  if (!Owned || Start > R->First || End < R->End || R->Owners) return 0;
  R->Owners++;
  return 1;
}
#endif

// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.1.7. EFI. Before the kernel starts, the loader writes down how to get back to the firmware when the machine is to be switched off
// (platform/handoff/PowerOff.h). Without room, or with a map that does not fit, there is no x2-off= for the kernel and it goes on as before.
#include "PowerOff.h"

STATIC EFI_PHYSICAL_ADDRESS mSurfaceOff;
VOID EFIAPI DarwinFlush (UINT64 Memory, UINT64 Size);     // Entry.S

// The pages belong to nobody afterwards: a type that no system takes. The address goes to the kernel in its arguments.
STATIC VOID
SurfaceOffWord (CHAR8 *CommandLine, UINTN Size)
{
  UINTN At = AsciiStrLen (CommandLine);

  mSurfaceOff = 0;
  if (At + 28 >= Size) { return; }
  if (EFI_ERROR (gBS->AllocatePages (AllocateAnyPages, EfiReservedMemoryType, X2_OFF_PAGES, &mSurfaceOff))) { mSurfaceOff = 0; return; }
  ZeroMem ((VOID *)(UINTN)mSurfaceOff, X2_OFF_PAGES * EFI_PAGE_SIZE);
  AsciiSPrint (CommandLine + At, Size - At, " x2-off=0x%lx", mSurfaceOff);
}

// From the map that ExitBootServices gets. A record without its seal is no record.
STATIC VOID
SurfaceOffBuild (CONST VOID *Map, UINTN Size, UINTN Stride)
{
  VOID *Area = (VOID *)(UINTN)mSurfaceOff;
  UINTN Offset;

  if (mSurfaceOff == 0 || !X2OffBegin (Area, mSurfaceOff, (UINT64)(UINTN)gST->RuntimeServices->ResetSystem)) { return; }
  for (Offset = 0; Offset + Stride <= Size; Offset += Stride) {
    CONST EFI_MEMORY_DESCRIPTOR *D = (CONST EFI_MEMORY_DESCRIPTOR *)((CONST UINT8 *)Map + Offset);
    if (!(D->Attribute & EFI_MEMORY_RUNTIME)) { continue; }
    if (!X2OffMap (Area, D->PhysicalStart, D->NumberOfPages, !(D->Attribute & EFI_MEMORY_WB) || D->Type == EfiMemoryMappedIO ||
                                                             D->Type == EfiMemoryMappedIOPortSpace)) { return; }
  }
  // The driver leaves its last mark from there.
  if (X2OffMap (Area, mSurfaceOff, 1, FALSE)) { X2OffSeal (Area); }
}

STATIC VOID
SurfaceOffFlush (VOID)
{
  if (mSurfaceOff != 0) { DarwinFlush (mSurfaceOff, X2_OFF_PAGES * EFI_PAGE_SIZE); }
}

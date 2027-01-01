// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.1.6. EFI. Started from our own partition of the internal disk, the loader sees to it that the next start comes here as well, where
// the menu has macOS and Windows. It keeps one entry of the firmware (Boot####) for this partition and names it as the one for the next
// start alone (BootNext). BootOrder is only for the user: it is neither read nor written, and the entry is not in it. A start that does not
// get as far as this point has used BootNext up, and the one after it is Windows' again.
//
// The same as installer/deploy-esp.sh does from Linux with efibootmgr --create-only and --bootnext. UEFI 2.11, 3.1.3 and 3.3.
#include <Guid/GlobalVariable.h>
#include "OwnPartition.h"

#define SURFACE_START_FILE  L"\\EFI\\BOOT\\BOOTAA64.EFI"
#define SURFACE_START_NAME  L"Surface X2 Hackintosh"
#define SURFACE_KEPT        (EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS)

// For the arguments of the kernel (x2-own=): 1 << 28 tried, 1 << 27 the entry was there already, the firmware's answer in bits 16-23, the number
// of the entry in the rest. 0 when the loader did not come from our partition.
STATIC UINT32 mSurfaceOwnStart;

STATIC VOID
SurfaceOwnStart (EFI_HANDLE Device)
{
  HARDDRIVE_DEVICE_PATH Node;
  EFI_GUID Global = EFI_GLOBAL_VARIABLE;
  EFI_RUNTIME_SERVICES *Run = gST->RuntimeServices;
  EFI_STATUS Status = EFI_NOT_FOUND;
  UINT8 Option[256], Old[1024];
  CHAR16 Name[9];
  UINTN Size = 0, Had;
  UINT16 Number = MAX_UINT16, Free = MAX_UINT16;
  BOOLEAN Same = FALSE;

  if (!SurfaceOwnPartition (Device, &Node)) { return; }
  // Attributes, the length of the path, the name, the path: the partition, the file, the end.
  WriteUnaligned32 ((UINT32 *)Option, LOAD_OPTION_ACTIVE);
  WriteUnaligned16 ((UINT16 *)(Option + 4), (UINT16)(sizeof (Node) + 4 + sizeof (SURFACE_START_FILE) + 4));
  Size = 6;
  CopyMem (Option + Size, SURFACE_START_NAME, sizeof (SURFACE_START_NAME));
  Size += sizeof (SURFACE_START_NAME);
  CopyMem (Option + Size, &Node, sizeof (Node));
  Size += sizeof (Node);
  Option[Size++] = MEDIA_DEVICE_PATH;
  Option[Size++] = MEDIA_FILEPATH_DP;
  WriteUnaligned16 ((UINT16 *)(Option + Size), (UINT16)(4 + sizeof (SURFACE_START_FILE)));
  Size += 2;
  CopyMem (Option + Size, SURFACE_START_FILE, sizeof (SURFACE_START_FILE));
  Size += sizeof (SURFACE_START_FILE);
  Option[Size++] = END_DEVICE_PATH_TYPE;
  Option[Size++] = END_ENTIRE_DEVICE_PATH_SUBTYPE;
  Option[Size++] = 4;
  Option[Size++] = 0;

  // Ours is the one with our name. Nobody else's is touched.
  for (UINT16 N = 0; N < 256 && Number == MAX_UINT16; ++N) {
    UnicodeSPrint (Name, sizeof (Name), L"Boot%04X", N);
    Had = sizeof (Old);
    Status = Run->GetVariable (Name, &Global, NULL, &Had, Old);
    if (Status == EFI_NOT_FOUND) {
      if (Free == MAX_UINT16) { Free = N; }
    } else if (!EFI_ERROR (Status) && Had > 6 + sizeof (SURFACE_START_NAME) &&
               CompareMem (Old + 6, SURFACE_START_NAME, sizeof (SURFACE_START_NAME)) == 0) {
      Number = N;
      Same = Had == Size && CompareMem (Old, Option, Size) == 0;
    }
  }
  if (Number == MAX_UINT16) { Number = Free; }
  Status = Number == MAX_UINT16 ? EFI_OUT_OF_RESOURCES : EFI_SUCCESS;
  if (!EFI_ERROR (Status) && !Same) {
    UnicodeSPrint (Name, sizeof (Name), L"Boot%04X", Number);
    Status = Run->SetVariable (Name, &Global, SURFACE_KEPT, Size, Option);
  }
  if (!EFI_ERROR (Status)) { Status = Run->SetVariable (L"BootNext", &Global, SURFACE_KEPT, sizeof (Number), &Number); }
  mSurfaceOwnStart = BIT28 | (Same ? BIT27 : 0) | (UINT32)(Status & 0xff) << 16 | Number;
  Print (L"SURFACE-X2 own start Boot%04X kept=%u: %r\n", Number, (UINT32)Same, Status);
}

STATIC VOID
SurfaceOwnWord (CHAR8 *CommandLine, UINTN Size)
{
  UINTN At = AsciiStrLen (CommandLine);
  if (mSurfaceOwnStart != 0 && At + 24 < Size) { AsciiSPrint (CommandLine + At, Size - At, " x2-own=0x%x", mSurfaceOwnStart); }
}

// 27.3-0.7.0: the version on trial comes from a folder of its own (TrialStart.h), and its kernel restarts by itself unless somebody confirms it in
// time (platform/SurfaceOff.cpp). Without room for the word there is no trial, and the start ends here.
STATIC BOOLEAN
SurfaceTrialWord (CONST CHAR16 *Kernel, CHAR8 *CommandLine, UINTN Size)
{
  CONST CHAR16 Folder[] = L"\\EFI\\Trial\\";
  UINTN At = AsciiStrLen (CommandLine);

  if (StrnCmp (Kernel, Folder, ARRAY_SIZE (Folder) - 1) != 0) { return TRUE; }
  if (At + 20 >= Size) { return FALSE; }
  AsciiSPrint (CommandLine + At, Size - At, " x1e-boot-wdog=480");
  Print (L"SURFACE-X2 this version is on trial\n");
  return TRUE;
}

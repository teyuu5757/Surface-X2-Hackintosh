// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.7.0. EFI, in the menu's program. A new version is tried once before it becomes the one that always starts. Our partition of the internal
// disk then has two sets of start files: \EFI\UniXNU is the one that is known to work, \EFI\Trial the new one, and \EFI\Trial\token has 32
// letters that no other trial had. The first start with these letters takes the new set, after the firmware has written them down; every later
// one takes the old set, however the first one ended. When the new version has shown that it works, the partition is written anew with it alone
// (installer/internal/start.sh).
//
// So a new kernel that crashes, does not come up, or is not confirmed in time and restarts by itself (platform/SurfaceOff.cpp) is gone with the
// next start. The variable is this project's own; BootOrder and the entries of others are not touched.
#ifndef SURFACE_TRIAL_START_H_
#define SURFACE_TRIAL_START_H_
#include <Library/UefiRuntimeServicesTableLib.h>
#include "OwnPartition.h"

#define SURFACE_TRIAL_DIR     L"\\EFI\\Trial"
#define SURFACE_TRIAL_TOKEN   L"\\EFI\\Trial\\token"
#define SURFACE_TRIAL_CONFIG  L"\\EFI\\Trial\\unixnu.toml"
#define SURFACE_TRIAL_NAME    L"SurfaceX2Trial"
#define SURFACE_TRIAL_LETTERS 32
#define SURFACE_TRIAL_GUID    { 0x9d0f3c5e, 0x52a1, 0x4b7e, { 0x8e, 0x21, 0x6c, 0x0a, 0x7f, 0x34, 0xd9, 0x12 } }

// Whether VOLUME has a new set whose turn it is now. TRUE once for each token, and never when the firmware could not write it down.
STATIC BOOLEAN
SurfaceTrialTurn (EFI_HANDLE Volume)
{
  EFI_GUID Guid = SURFACE_TRIAL_GUID;
  HARDDRIVE_DEVICE_PATH Node;
  UINT8 *Token = NULL, Seen[SURFACE_TRIAL_LETTERS];
  UINTN Size = 0, Had;
  UINT32 Kind;
  EFI_STATUS Status;
  BOOLEAN Turn = FALSE;

  if (!SurfaceOwnPartition (Volume, &Node) || !UniXNUFileExists (Volume, SURFACE_TRIAL_CONFIG) ||
      EFI_ERROR (UniXNUReadFile (Volume, SURFACE_TRIAL_TOKEN, (VOID **)&Token, &Size))) { return FALSE; }
  if (Size >= SURFACE_TRIAL_LETTERS) {
    Had = sizeof (Seen);
    Status = gRT->GetVariable (SURFACE_TRIAL_NAME, &Guid, &Kind, &Had, Seen);
    if (!EFI_ERROR (Status) && Had == sizeof (Seen) && CompareMem (Seen, Token, sizeof (Seen)) == 0) {
      UniXNULog ("trial: had its turn, the version before starts");
    } else {
      Status = gRT->SetVariable (SURFACE_TRIAL_NAME, &Guid, EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS, sizeof (Seen), Token);
      Had = sizeof (Seen);
      ZeroMem (Seen, sizeof (Seen));
      Turn = !EFI_ERROR (Status) && !EFI_ERROR (gRT->GetVariable (SURFACE_TRIAL_NAME, &Guid, &Kind, &Had, Seen)) &&
             Had == sizeof (Seen) && CompareMem (Seen, Token, sizeof (Seen)) == 0;
      UniXNULog (Turn ? "trial: its turn" : "trial: the firmware does not remember it, the version before starts");
    }
  }
  FreePool (Token);
  return Turn;
}
#endif

// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.1.3. EFI only. Which PCIe segment the disk inside the machine is on, asked of the firmware's own PCI driver while it still
// owns the bus. Only reads of configuration space: nothing is enabled, moved or written, and no register of the disk is touched.
#pragma once
#include "../../platform/handoff/WifiRam.h"

STATIC EFI_STATUS M6DiskHeader (EFI_PCI_IO_PROTOCOL *Pci, UINTN *Seg, UINTN *Rid, UINT32 *Header)
{
  UINTN Bus, Dev, Func;
  EFI_STATUS Status = Pci->GetLocation (Pci, Seg, &Bus, &Dev, &Func);
  if (EFI_ERROR (Status)) return Status;
  *Rid = (Bus << 8) | (Dev << 3) | Func;
  return Pci->Pci.Read (Pci, EfiPciIoWidthUint32, 0, 16, Header);
}

// The first NVMe controller (class 01 08 02) and the port it hangs from. FOUND counts all of them.
STATIC VOID M6DiskSurvey (EFI_HANDLE *Handles, UINTN Count, M6Disk *Disk)
{
  EFI_GUID Guid = EFI_PCI_IO_PROTOCOL_GUID;
  for (UINTN Pass = 0; Pass < 2; ++Pass) {
    for (UINTN I = 0; I < Count; ++I) {
      EFI_PCI_IO_PROTOCOL *Pci = NULL;
      UINTN Seg = 0, Rid = 0;
      UINT32 H[16];
      if (EFI_ERROR (gBS->HandleProtocol (Handles[I], &Guid, (VOID **)&Pci)) || !Pci ||
          EFI_ERROR (M6DiskHeader (Pci, &Seg, &Rid, H))) continue;
      if (Pass) {
        if (Seg != Disk->segment || ((H[3] >> 16) & 127) != 1 || ((H[6] >> 8) & 255) != Disk->rid >> 8) continue;
        Disk->bridge = H[0]; Disk->bridgeCommand = H[1] & 65535; Disk->buses = H[6]; Disk->memory = H[8];
        return;
      }
      if (H[2] >> 8 != 0x010802 || Disk->found++) continue;
      Disk->segment = (UINT32)Seg; Disk->rid = (UINT32)Rid;
      Disk->id = H[0]; Disk->klass = H[2] >> 8; Disk->command = H[1] & 65535;
      Disk->barLo = H[4]; Disk->barHi = H[5];
    }
    if (!Disk->found) return;
  }
}

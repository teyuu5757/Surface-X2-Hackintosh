// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// EFI PCI I/O, segment 4, 01:00.0 only. Use the firmware's BAR translation
// while it owns the host bridge. Never set MASTER, reassign resources, touch
// doorbells or read the BHI serial. All post-enable exits restore MEM decode.
#pragma once
#include "WifiRange.h"
STATIC UINT32
M6WifiBoot (EFI_PCI_IO_PROTOCOL *Pci, UINT32 Survey, CONST UINT32 *Header, UINT32 *Window)
{
  UINT32 Info = 1;
  UINT32 Slot = M6WifiSlot (Header[4], Header[5]);
  *Window = Slot | ((Header[4] & 15) << 9) | ((Header[5] != 0) << 13);
  UINT64 Bar = ((UINT64)Header[5] << 32) | (Header[4] & ~15U);
  if ((Survey & 0xffff) != 0x3804 || (Header[1] & 7) || !Slot) return Info;
  // Slot 1 is the valid start of the low MEM resource in ECAM mode.
  Info = 2 | ((Slot<=16 ? Slot-1 : 0) << 24);
  UINT64 Attr = 0;
  if (!Pci->Attributes || !Pci->Mem.Read || !Pci->GetBarAttributes ||
      EFI_ERROR (Pci->Attributes (Pci, EfiPciIoAttributeOperationGet, 0, &Attr)) ||
      (Attr & (EFI_PCI_IO_ATTRIBUTE_MEMORY | EFI_PCI_IO_ATTRIBUTE_BUS_MASTER))) return Info;
  VOID *Resources = NULL;
  EFI_STATUS Status = Pci->GetBarAttributes (Pci, 0, NULL, &Resources);
  if (!Resources) return Info;
  CONST EFI_ACPI_ADDRESS_SPACE_DESCRIPTOR *D = Resources;
  BOOLEAN Good = !EFI_ERROR (Status) && D->Desc == ACPI_ADDRESS_SPACE_DESCRIPTOR &&
    D->Len == sizeof (*D) - 3 && D->ResType == ACPI_ADDRESS_SPACE_TYPE_MEM &&
    D->AddrRangeMin == Bar && D->AddrLen == 0x200000 && !D->AddrTranslationOffset;
  FreePool (Resources);
  if (!Good) return Info;
  *Window |= (1U<<14);
  ++Info;
  UINT16 Cmd = 0;
  UINT32 V = 0, Len = 0, Bhi = 0, S = 0, Ee = 0;
  if (EFI_ERROR (Pci->Pci.Read (Pci, EfiPciIoWidthUint16, 4, 1, &Cmd)) || Cmd != (UINT16)Header[1])
    return Info;
  Status = Pci->Attributes (Pci, EfiPciIoAttributeOperationEnable, EFI_PCI_IO_ATTRIBUTE_MEMORY, NULL);
  if (!EFI_ERROR (Status) &&
      !EFI_ERROR (Pci->Pci.Read (Pci, EfiPciIoWidthUint16, 4, 1, &Cmd)) &&
      Cmd == ((UINT16)Header[1] | 2)) {
    ++Info;
    if (!EFI_ERROR (Pci->Mem.Read (Pci, EfiPciIoWidthUint32, 0, 0, 1, &Len)) &&
        !EFI_ERROR (Pci->Mem.Read (Pci, EfiPciIoWidthUint32, 0, 8, 1, &V)) &&
        Len >= 0x4c && Len <= 0x200000 && V && V != MAX_UINT32) {
      ++Info;
      if (!EFI_ERROR (Pci->Mem.Read (Pci, EfiPciIoWidthUint32, 0, 0x48, 1, &S)) &&
          S != MAX_UINT32) {
        Info = (Info + 1) | (S & 0xff00) | ((S & 5) << 4);
        if (!EFI_ERROR (Pci->Mem.Read (Pci, EfiPciIoWidthUint32, 0, 0x28, 1, &Bhi)) &&
            Bhi >= 0x80 && Bhi <= 0xfd4 && !(Bhi & 3) &&
            !EFI_ERROR (Pci->Mem.Read (Pci, EfiPciIoWidthUint32, 0, Bhi + 0x28, 1, &Ee)) &&
            Ee < 16) Info = (Info + 1) | (Ee << 16);
      }
    }
  }
  Pci->Attributes (Pci, EfiPciIoAttributeOperationDisable, EFI_PCI_IO_ATTRIBUTE_MEMORY, NULL);
  if (EFI_ERROR (Pci->Pci.Read (Pci, EfiPciIoWidthUint16, 4, 1, &Cmd)) || Cmd != (UINT16)Header[1]) {
    // If the protocol failed to undo its change, restore exactly the original
    // command word. Do not touch the W1C status half or any bridge register.
    Cmd = (UINT16)Header[1];
    if (EFI_ERROR (Pci->Pci.Write (Pci, EfiPciIoWidthUint16, 4, 1, &Cmd)) ||
        EFI_ERROR (Pci->Pci.Read (Pci, EfiPciIoWidthUint16, 4, 1, &Cmd)) ||
        Cmd != (UINT16)Header[1]) return Info | BIT21;
  }
  if ((Info & 15)>=6 && !(Info & 64)) *Window |= (1U<<15);
  return Info | BIT20;
}

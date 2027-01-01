// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// EFI only. No firmware writes, no raw tables or device serials. Keep M6.6 data private.
#include <Guid/Acpi.h>
#include "../platform/acpi/SamAcpi.h"
#include "../platform/acpi/TabletAcpi.h"
#if __has_include("GpuBoot.h")
#include "GpuBoot.h"
#endif
#include <Protocol/PciIo.h>
#include <IndustryStandard/Acpi.h>
#include "../drivers/wifi/WifiBoot.h"
#include <Protocol/MemoryAttribute.h>
#ifdef M7_DISPLAY_OWNED
static unsigned M7DisplayRoutes;
#endif
#include "../platform/handoff/WifiReserve.h"
#include "../drivers/storage/DiskBoot.h"

STATIC UINT32 M6PciSurvey (UINT32 Board, UINT32 Fabric, UINT32 *Net, UINT32 *Window, M6ReserveTrace *Trace, M66Word *V)
{
  EFI_GUID Guid = EFI_PCI_IO_PROTOCOL_GUID;
  EFI_HANDLE *Handles = NULL;
  UINTN Count = 0;
  if (!M6Has (Board, M6_PCI)) return 0;
  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &Guid, NULL, &Count, &Handles))) return 1;
  UINT32 Found = 2;
  if (Count <= 512) {
    for (UINTN I = 0; I < Count; ++I) {
      EFI_PCI_IO_PROTOCOL *Pci = NULL;
      UINTN Seg, Bus, Dev, Func;
      UINT32 Id, Class;
      UINT16 Cmd;
      if (EFI_ERROR (gBS->HandleProtocol (Handles[I], &Guid, (VOID **)&Pci)) || !Pci ||
          EFI_ERROR (Pci->GetLocation (Pci, &Seg, &Bus, &Dev, &Func)) ||
          Seg != 4 || Bus > 1 || Dev != 0 || Func != 0) continue;
      if (!Bus) {
        UINT32 Bridge[12];
        if ((Fabric & 31)==31 && !EFI_ERROR(Pci->Pci.Read(Pci,EfiPciIoWidthUint32,0,12,Bridge)) &&
            Bridge[0]==0x012017cb && ((Bridge[3]>>16)&127)==1) {
          V[M66_bridge]=Bridge[0]; V[M66_buses]=Bridge[6];
          V[M66_mem]=Bridge[8]; V[M66_prefetch]=Bridge[9];
          V[M66_prefetch_base_hi]=Bridge[10]; V[M66_prefetch_limit_hi]=Bridge[11];
          // Read-only. Mark the command sample present separately from the
          // original "header read" bit so old records remain unambiguous.
          V[M66_bridge_read]=17 | ((Bridge[1]&7)<<1);
        }
        continue;
      }
      if (Found>=4) continue;
      Found = 3;
      if (EFI_ERROR (Pci->Pci.Read (Pci, EfiPciIoWidthUint32, 0, 1, &Id)) ||
          Id != 0x110717cb ||
          EFI_ERROR (Pci->Pci.Read (Pci, EfiPciIoWidthUint32, 8, 1, &Class)) ||
          (Class >> 24) != 2) continue;
      Found = 4;
      if (!EFI_ERROR (Pci->Pci.Read (Pci, EfiPciIoWidthUint16, 4, 1, &Cmd)))
        Found |= ((UINT32)(Cmd & 7)) << 8;
      // Capabilities before ExitBootServices, even when firmware later
      // releases its PCIe clock vote or restores a different iATU window.
      UINT32 Header[64];
      if (!EFI_ERROR (Pci->Pci.Read (Pci, EfiPciIoWidthUint32, 0, 64, Header)) &&
          Header[0] == Id && (Header[1] & BIT20)) {
        // Save original configuration before the independent M6 Wi-Fi bring-up.
        V[M66_segment]=Seg; V[M66_rid]=(Bus<<8)|(Dev<<3)|Func;
        V[M66_device]=Header[0]; V[M66_command]=Header[1]&65535;
        V[M66_class]=Header[2]; V[M66_bar_lo]=Header[4]; V[M66_bar_hi]=Header[5];
        Found |= BIT11;
        if (Header[4] != MAX_UINT32 && (Header[4] & ~15U)) Found |= BIT12;
        UINT32 Pos = Header[13] & 255;
        UINT64 Seen = 0;
        while (Pos >= 0x40 && Pos <= 0xfc && !(Pos & 3)) {
          UINT64 Mask = 1ULL << (Pos >> 2);
          if (Seen & Mask) break;
          Seen |= Mask;
          UINT32 H = Header[Pos >> 2];
          if ((H & 255) == 1 && Pos <= 0xf8)
            Found |= BIT13 | ((Header[(Pos >> 2) + 1] & 3) << 14);
          if ((H & 255) == 5)
            Found |= BIT16 | (((H >> 17) & 7) << 17) | ((H & BIT23) >> 3);
          if ((H & 255) == 16 && Pos <= 0xec)
            Found |= ((Header[(Pos >> 2) + 4] >> 16) & 0x3ff) << 21;
          Pos = (H >> 8) & 255;
        }
        if ((Fabric & 31) == 31) {
          V[M66_pm]=(Found&BIT13) ? (Found>>14)&3 : 4;
          V[M66_link]=Found>>21;
          *Net = M6WifiBoot (Pci, Found, Header, Window);
          if ((*Window & 0xc000) == 0xc000 && (*Net & BIT20))
            *Window |= M6ReserveWifi (Trace);
        }
      }
    }
    if (Trace->Handoff) M6DiskSurvey (Handles, Count, &Trace->Handoff->disk);
  }
  if (Handles) FreePool (Handles);
  return Found;
}

typedef struct {
  EFI_MEMORY_DESCRIPTOR *Map;
  UINTN Size;
  UINTN Step;
} M61_MAP;

STATIC CONST UINT8 *
M61Table (M61_MAP *Memory, UINT64 Address, CONST CHAR8 *Name, UINT32 Min)
{
  if (Address == 0 || Address > MAX_UINTN - Min) return NULL;
  for (UINTN I = 0; I + Memory->Step <= Memory->Size; I += Memory->Step) {
    EFI_MEMORY_DESCRIPTOR *D = (EFI_MEMORY_DESCRIPTOR *)((UINT8 *)Memory->Map + I);
    if (D->Type != EfiACPIReclaimMemory && D->Type != EfiACPIMemoryNVS &&
        D->Type != EfiBootServicesData && D->Type != EfiRuntimeServicesData) continue;
    if (Address < D->PhysicalStart || D->NumberOfPages > MAX_UINTN / EFI_PAGE_SIZE) continue;
    UINT64 Span = D->NumberOfPages * EFI_PAGE_SIZE;
    UINT64 Delta = Address - D->PhysicalStart;
    if (Delta >= Span || Span - Delta < Min) continue;
    CONST UINT8 *P = (CONST UINT8 *)(UINTN)Address;
    if (CompareMem (P, Name, 4)) return NULL;
    UINT32 Bytes = M61U32 (P + 4);
    if (Bytes < Min || Bytes > SIZE_4MB || Bytes > Span - Delta || Address > MAX_UINTN - Bytes)
      return NULL;
    return CalculateSum8 (P, Bytes) ? NULL : P;
  }
  return NULL;
}

STATIC UINT32
M61Evidence (M61Serial *Serial, UINT32 *Board, UINT32 *Fabric, M66Word *V)
{
  EFI_GUID Guid = EFI_ACPI_20_TABLE_GUID;
  VOID *Pointer = NULL;
  if (EFI_ERROR (EfiGetSystemConfigurationTable (&Guid, &Pointer)) || !Pointer) return 0;
  CONST UINT8 *Root = (CONST UINT8 *)Pointer;
  if (CompareMem (Root, "RSD PTR ", 8) || Root[15] < 2 || M61U32 (Root + 20) != 36 ||
      CalculateSum8 (Root, 20) || CalculateSum8 (Root, 36)) return 0;
  M61_MAP Memory = {NULL, SIZE_256KB, 0};
  UINTN Key;
  UINT32 Version;
  UINT32 Flags = 0;
#ifdef M7_TAG
  UINT32 Gpu = M7_TAG;
  M7DisplayRoutes = 0;
#endif
  Memory.Map = AllocatePool (Memory.Size);
  if (!Memory.Map) return 0;
  EFI_STATUS Status = gBS->GetMemoryMap (&Memory.Size, Memory.Map, &Key, &Memory.Step, &Version);
  if (EFI_ERROR (Status) || Memory.Step < sizeof (EFI_MEMORY_DESCRIPTOR)) goto Done;
  // A fixed Glymur SMEM range is eligible only when wholly reserved,
  // readable and outside runtime services. Never export an EFI address.
  for (UINTN I = 0; I + Memory.Step <= Memory.Size; I += Memory.Step) {
    EFI_MEMORY_DESCRIPTOR *D = (EFI_MEMORY_DESCRIPTOR *)((UINT8 *)Memory.Map + I);
    if (D->Type == EfiReservedMemoryType && !(D->Attribute & (EFI_MEMORY_RP | EFI_MEMORY_RUNTIME)) &&
        D->PhysicalStart <= 0xffe00000ULL && D->NumberOfPages <= MAX_UINTN / EFI_PAGE_SIZE &&
        D->NumberOfPages * EFI_PAGE_SIZE >= 0x100000000ULL - D->PhysicalStart)
      *Fabric |= 32;
    // Only ownership evidence. Never read, map or overwrite DSP memory.
    if (D->Type == EfiReservedMemoryType && !(D->Attribute & (EFI_MEMORY_RP | EFI_MEMORY_RUNTIME)) &&
        D->NumberOfPages <= MAX_UINTN / EFI_PAGE_SIZE) {
      UINT64 Span = D->NumberOfPages * EFI_PAGE_SIZE;
#ifdef M7_TAG
      if (D->PhysicalStart <= 0x81c60000 && Span >= 0x81c80000 - D->PhysicalStart)
        Gpu |= M7_CMDDB;
#endif
      if (D->PhysicalStart <= 0x89e00000 && Span >= 0x8d800000 - D->PhysicalStart) *Fabric |= 64;
      if (D->PhysicalStart <= 0x8d800000 && Span >= 0x8d880000 - D->PhysicalStart) *Fabric |= 128;
    }
  }
  CONST UINT8 *Xsdt = M61Table (&Memory, ReadUnaligned64 ((CONST UINT64 *)(Root + 24)), "XSDT", 36);
  if (Xsdt && M61U32 (Xsdt + 4) <= 36 + 512 * 8) {
    for (UINT32 I = 36; I + 8 <= M61U32 (Xsdt + 4); I += 8) {
      UINT64 Entry = ReadUnaligned64 ((CONST UINT64 *)(Xsdt + I));
      CONST UINT8 *F = M61Table (&Memory, Entry, "FACP", 44);
      CONST UINT8 *Aml;
      if (F) {
        UINT64 Dsdt = M61U32 (F + 4) >= 148 ? ReadUnaligned64 ((CONST UINT64 *)(F + 140)) : 0;
        Aml = M61Table (&Memory, Dsdt ? Dsdt : M61U32 (F + 40), "DSDT", 36);
        if (Aml) Flags |= M61_DSDT;
#ifdef M7_TAG
        if (Aml) Gpu = M7BootTable (Gpu, Aml, M61U32 (Aml + 4), 1);
#endif
      } else {
        Aml = M61Table (&Memory, Entry, "SSDT", 36);
      }
      if (!Aml) {
        CONST UINT8 *Iort = M61Table (&Memory, Entry, "IORT", 48);
        CONST UINT8 *Mcfg = M61Table (&Memory, Entry, "MCFG", 44);
        if (Iort) *Fabric |= 1 | (M6IortTrace (Iort, M61U32 (Iort + 4), V) << 1);
#ifdef M7_TAG
        if (Iort) {
          M7DisplayRoutes = (Gpu & M7_IORT) ? 0 : M7DisplayStreams (Iort, M61U32 (Iort + 4));
          Gpu = M7BootTable (Gpu, Iort, M61U32 (Iort + 4), 0);
        }
#endif
        if (Mcfg) *Fabric |= 8 | (M6EcamTrace (Mcfg, M61U32 (Mcfg + 4), V) << 4);
        continue;
      }
      *Board = M6TabletScan (Aml + 36, M61U32 (Aml + 4) - 36, *Board);
      Flags |= M61Scan (Aml + 36, M61U32 (Aml + 4) - 36, Serial);
    }
  }
Done:
#ifdef M7_TAG
  V[M66_board] = (M66Word)Gpu << 32;
#endif
  FreePool (Memory.Map);
  return Flags;
}

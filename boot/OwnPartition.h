// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.1.6. EFI. Is a volume on our own partition of the internal disk? Its type in the disk's table (GPT) says so; no other partition has
// that type, not even the copy on the external disk that it was installed from. By UEFI 2.11, 5.3 (GPT) and 10.3.5 (device paths).
#ifndef SURFACE_OWN_PARTITION_H_
#define SURFACE_OWN_PARTITION_H_
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Protocol/BlockIo.h>
#include <Protocol/DevicePath.h>

// installer/disk_layout.py, BOOT
#define SURFACE_OWN_TYPE { 0x41898bf9, 0xd498, 0x4671, { 0xa2, 0x79, 0x81, 0xd4, 0x9c, 0xc5, 0x33, 0x88 } }

// NODE gets the partition's part of the path, by which the firmware finds it again.
STATIC BOOLEAN
SurfaceOwnPartition (EFI_HANDLE Volume, HARDDRIVE_DEVICE_PATH *Node)
{
  EFI_GUID PathGuid = EFI_DEVICE_PATH_PROTOCOL_GUID, BlockGuid = EFI_BLOCK_IO_PROTOCOL_GUID;
  CONST EFI_GUID Own = SURFACE_OWN_TYPE;
  EFI_DEVICE_PATH_PROTOCOL *Path = NULL, *Up = NULL, *At;
  EFI_BLOCK_IO_PROTOCOL *Block = NULL;
  EFI_HANDLE Disk = NULL;
  UINT8 *Data = NULL;
  UINTN Size = 0, Length;
  BOOLEAN Found = FALSE, Ours = FALSE;

  if (Volume == NULL || EFI_ERROR (gBS->HandleProtocol (Volume, &PathGuid, (VOID **)&Path)) || Path == NULL) { return FALSE; }
  for (At = Path; At->Type != END_DEVICE_PATH_TYPE; At = (EFI_DEVICE_PATH_PROTOCOL *)((UINT8 *)At + Length)) {
    Length = At->Length[0] | (UINTN)At->Length[1] << 8;
    if (Length < 4 || Size > 1024) { return FALSE; }
    if (At->Type == MEDIA_DEVICE_PATH && At->SubType == MEDIA_HARDDRIVE_DP && Length == sizeof (*Node)) {
      CopyMem (Node, At, sizeof (*Node));
      Found = TRUE;
      break;
    }
    Size += Length;
  }
  if (!Found || Node->MBRType != MBR_TYPE_EFI_PARTITION_TABLE_HEADER || Node->SignatureType != SIGNATURE_TYPE_GUID) { return FALSE; }
  // The disk itself has the path up to there.
  At = Up = AllocateZeroPool (Size + 4);
  if (Up == NULL) { return FALSE; }
  CopyMem (Up, Path, Size);
  ((UINT8 *)Up)[Size] = END_DEVICE_PATH_TYPE;
  ((UINT8 *)Up)[Size + 1] = END_ENTIRE_DEVICE_PATH_SUBTYPE;
  ((UINT8 *)Up)[Size + 2] = 4;
  if (!EFI_ERROR (gBS->LocateDevicePath (&BlockGuid, &At, &Disk)) && At->Type == END_DEVICE_PATH_TYPE &&
      !EFI_ERROR (gBS->HandleProtocol (Disk, &BlockGuid, (VOID **)&Block)) && !Block->Media->LogicalPartition &&
      (Block->Media->BlockSize == 512 || Block->Media->BlockSize == 4096)) {
    CONST UINTN Table = 128 * 128;
    Data = AllocateAlignedPages (EFI_SIZE_TO_PAGES (Table), 4096);
    if (Data != NULL && !EFI_ERROR (Block->ReadBlocks (Block, Block->Media->MediaId, 2, Table, Data))) {
      for (UINTN I = 0; I < 128; ++I) {
        CONST UINT8 *Row = Data + 128 * I;
        if (CompareMem (Row, &Own, 16) == 0 && CompareMem (Row + 16, Node->Signature, 16) == 0 &&
            CompareMem (Row + 32, &Node->PartitionStart, 8) == 0) { Ours = TRUE; }
      }
    }
    if (Data != NULL) { FreeAlignedPages (Data, EFI_SIZE_TO_PAGES (Table)); }
  }
  FreePool (Up);
  return Ours;
}
#endif

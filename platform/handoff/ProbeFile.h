// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Exact loaded USB volume only. No create, resize, partition I/O, volume
// search or EFI variable. One preallocated 1 KiB slot per desktop boot.
#pragma once
#include "ProbeRecord.h"

STATIC BOOLEAN M66UsbPath (CONST UINT8 *Path)
{
  BOOLEAN Usb=FALSE, Partition=FALSE;
  for (UINTN I=0; I+4<=4096;) {
    CONST UINT8 *P=Path+I;
    UINTN Len=P[2]+256u*P[3];
    if (Len<4 || Len>4096-I) return FALSE;
    if (P[0]==END_DEVICE_PATH_TYPE)
      return P[1]==END_ENTIRE_DEVICE_PATH_SUBTYPE && Len==4 && Usb && Partition;
    if (Partition) return FALSE;
    if (P[0]==MESSAGING_DEVICE_PATH && (P[1]==MSG_USB_DP || P[1]==MSG_USB_CLASS_DP ||
                                       P[1]==MSG_USB_WWID_DP) && Len>=6) Usb=TRUE;
    if (P[0]==MEDIA_DEVICE_PATH) {
      if (!Usb || P[1]!=MEDIA_HARDDRIVE_DP || Len!=42 || M61U32(P+4)!=4 ||
          M61U32(P+16)!=1048576 || M61U32(P+20) || P[40]!=MBR_TYPE_EFI_PARTITION_TABLE_HEADER ||
          P[41]!=SIGNATURE_TYPE_GUID) return FALSE;
      Partition=TRUE;
    }
    I+=Len;
  }
  return FALSE;
}

STATIC BOOLEAN M66External (EFI_HANDLE Volume)
{
  EFI_GUID PathGuid=EFI_DEVICE_PATH_PROTOCOL_GUID;
  EFI_BLOCK_IO_PROTOCOL *Block=NULL;
  UINT8 *Path=NULL;
  return !EFI_ERROR(gBS->HandleProtocol(Volume,&gEfiBlockIoProtocolGuid,(VOID **)&Block)) &&
    Block && Block->Media && Block->Media->MediaPresent && !Block->Media->ReadOnly &&
    Block->Media->LogicalPartition && Block->Media->BlockSize==512 && Block->Media->LastBlock==1048575 &&
    !EFI_ERROR(gBS->HandleProtocol(Volume,&PathGuid,(VOID **)&Path)) && Path && M66UsbPath(Path);
}

STATIC UINT32 M66Slot (EFI_FILE_PROTOCOL *F, M66Record *R, M66Record *Buf)
{
  UINTN Length=sizeof(*R)*(1+M66_SLOTS), N=Length+1;
  if (EFI_ERROR(F->Read(F,&N,Buf)) || N!=Length ||
      CompareMem(Buf,M66_MARKER,sizeof(M66_MARKER))) return 5;
  for (UINTN I=sizeof(M66_MARKER); I<sizeof(*R); ++I)
    if (((UINT8 *)Buf)[I]) return 5;
  UINT32 Last=0;
  for (UINT32 I=0; I<M66_SLOTS; ++I) {
    M66Record *Old=&Buf[I+1];
    if (M66Valid(Old,1) && Old->v[M66_sequence]>Last && Old->v[M66_sequence]<MAX_UINT32 &&
        (Old->v[M66_sequence]-1)%M66_SLOTS==I) Last=(UINT32)Old->v[M66_sequence];
  }
  R->v[M66_sequence]=Last+1;
  R->v[127]=M66Crc(R);
  UINTN At=(1+Last%M66_SLOTS)*sizeof(*R);
  N=sizeof(*R);
  if (EFI_ERROR(F->SetPosition(F,At)) || EFI_ERROR(F->Write(F,&N,R)) || N!=sizeof(*R)) return 6;
  if (EFI_ERROR(F->Flush(F))) return 7;
  N=sizeof(*R);
  if (EFI_ERROR(F->SetPosition(F,At)) || EFI_ERROR(F->Read(F,&N,Buf)) ||
      N!=sizeof(*R) || CompareMem(R,Buf,N)) return 8;
  return 0;
}

STATIC UINT32 M66Save (EFI_HANDLE Volume, EFI_FILE_PROTOCOL *Root, M66Record *R)
{
  R->v[127]=M66Crc(R);
  if (!M66External(Volume)) return 2;
  EFI_FILE_PROTOCOL *F=NULL;
  if (EFI_ERROR(Root->Open(Root,&F,L"\\SURFLOG\\M66.BIN",EFI_FILE_MODE_READ|EFI_FILE_MODE_WRITE,0)) ||
      !F) return 3;
  M66Record *Buffer=AllocatePool(sizeof(*R)*(1+M66_SLOTS)+1);
  UINT32 Code=Buffer ? M66Slot(F,R,Buffer) : 4;
  if (Buffer) FreePool(Buffer);
  if (EFI_ERROR(F->Close(F)) && !Code) Code=9;
  return Code;
}

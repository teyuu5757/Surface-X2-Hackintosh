// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Included after SamBoot.h. Never relax the RAM policy for a reserved
// descriptor. AT S1E2R reports a CPU translation, not DMA authorization.
#pragma once
#include "ProbePath.h"
#include <Protocol/DevicePath.h>

typedef struct {
  M61_MAP Memory;
  EFI_MEMORY_ATTRIBUTE_PROTOCOL *Protection;
  M66Word *V;
} M66Efi;

STATIC M66Word M66Ticks (VOID)
{
  M66Word T;
  __asm__ volatile ("mrs %0, cntvct_el0" : "=r"(T));
  return T;
}

STATIC M66Word M66Micros (void *Ctx)
{
  (void)Ctx;
  M66Word Hz;
  __asm__ volatile ("mrs %0, cntfrq_el0" : "=r"(Hz));
  M66Word T=M66Ticks();
  return Hz && Hz<=0xffffffff ? T/Hz*1000000 + (T%Hz)*1000000/Hz : 0;
}

STATIC CONST EFI_MEMORY_DESCRIPTOR *
M66Descriptor (CONST M61_MAP *M, M66Word Address, UINTN Bytes, BOOLEAN *Overlap)
{
  CONST EFI_MEMORY_DESCRIPTOR *Match=NULL;
  *Overlap=FALSE;
  for (UINTN I=0; I<M->Size; I+=M->Step) {
    CONST EFI_MEMORY_DESCRIPTOR *D=(CONST EFI_MEMORY_DESCRIPTOR *)((CONST UINT8 *)M->Map+I);
    if (D->NumberOfPages>((MAX_UINT64-D->PhysicalStart)>>12)) {
      *Overlap=TRUE;
      return NULL;
    }
    UINT64 Length=D->NumberOfPages<<12;
    if (!M66Conflict(Address,(unsigned)Bytes,D->PhysicalStart,Length)) continue;
    *Overlap=TRUE;
    if (Match || !M6Inside(Address,Bytes,D->PhysicalStart,Length)) return NULL;
    Match=D;
  }
  return Match;
}

STATIC M66View M66EfiView (void *Context,M66Word Address,unsigned Bytes,unsigned Slot)
{
  M66Efi *E=(M66Efi *)Context;
  M66Word *V=E->V;
  BOOLEAN Overlap;
  CONST EFI_MEMORY_DESCRIPTOR *D=M66Descriptor(&E->Memory,Address,Bytes,&Overlap);
  (void)Slot;
  if (!D || (D->Type!=EfiBootServicesData && D->Type!=EfiLoaderData) ||
      (D->Attribute & (EFI_MEMORY_RP|EFI_MEMORY_RUNTIME))) {
    V[M66_fault_kind]=D ? D->Type : M6Other;
    V[M66_fault_reason]=D ? 8 : 7;
    return NULL;
  }
  if (E->Protection && E->Protection->GetMemoryAttributes) {
    UINT64 A=0;
    EFI_STATUS Rc=E->Protection->GetMemoryAttributes(E->Protection,Address,Bytes,&A);
    if ((EFI_ERROR(Rc) && Rc!=EFI_UNSUPPORTED) || (A&EFI_MEMORY_RP)) {
      V[M66_fault_kind]=D->Type;
      V[M66_fault_reason]=EFI_ERROR(Rc) ? 11 : 10;
      return NULL;
    }
  }
  for (M66Word P=Address; P<Address+Bytes; P+=4096) {
    M66Word R=M6Translation(P,FALSE);
    if ((R&1) || (R&0x000ffffffffff000ULL)!=P || ((R>>56)!=0xff && (R>>56)!=0x44)) {
      V[M66_fault_kind]=D->Type;
      V[M66_fault_reason]=(R&1) ? 10 : 11;
      return NULL;
    }
  }
  return (M66View)(UINTN)Address;
}

STATIC VOID M66RootInfo (M66Efi *E)
{
  M66Word *V=E->V;
  M66Word A=V[M66_root], N=V[M66_root_bytes];
  if (!M6RunBounds(A,N) || N!=8192) return;
  BOOLEAN Overlap;
  CONST EFI_MEMORY_DESCRIPTOR *D=M66Descriptor(&E->Memory,A,4096,&Overlap);
  V[M66_root_kind]=D ? D->Type : M6Other;
  if (D) {
    V[M66_root_base]=D->PhysicalStart; V[M66_root_span]=D->NumberOfPages<<12;
    V[M66_root_flags]=D->Attribute;
  }
  D=M66Descriptor(&E->Memory,A+4096,4096,&Overlap);
  V[M66_root_last_kind]=D ? D->Type : M6Other;
  if (D) V[M66_root_last_flags]=D->Attribute;
  // These two queries do not load the target pages, including reserved RAM.
  V[M66_root_par]=M6Translation(A,FALSE);
  V[M66_root_last_par]=M6Translation(A+4096,FALSE);
  V[M66_root_pages]=2;
  V[M66_root_attr_status]=EFI_UNSUPPORTED;
  if (E->Protection && E->Protection->GetMemoryAttributes) {
    UINT64 Attributes=0;
    V[M66_root_attr_status]=E->Protection->GetMemoryAttributes(E->Protection,A,N,&Attributes);
    if (!V[M66_root_attr_status]) V[M66_root_attributes]=Attributes;
  }
}

STATIC unsigned M66InspectEfi (M66Efi *E, M66Io *Io)
{
  M66Word *V=E->V;
  UINTN Key;
  UINT32 Version;
  EFI_GUID Guid=EFI_MEMORY_ATTRIBUTE_PROTOCOL_GUID;
  if (EFI_ERROR(gBS->LocateProtocol(&Guid,NULL,(VOID **)&E->Protection))) E->Protection=NULL;
  M61_MAP *M=&E->Memory;
  M->Size=SIZE_256KB;
  M->Map=AllocatePool(M->Size);
  if (!M->Map || EFI_ERROR(gBS->GetMemoryMap(&M->Size,M->Map,&Key,&M->Step,&Version)) ||
      !M->Size || M->Size>SIZE_256KB || M->Step<sizeof(*M->Map) || (M->Step&7) ||
      M->Size%M->Step || Version!=EFI_MEMORY_DESCRIPTOR_VERSION) return M66_NoMap;
  V[M66_map_count]=M->Size/M->Step;
  BOOLEAN Overlap;
  CONST EFI_MEMORY_DESCRIPTOR *D=M66Descriptor(M,M66_MMIO,4096,&Overlap);
  V[M66_mmio_kind]=D ? D->Type : M6Other;
  V[M66_mmio_attributes]=D ? D->Attribute : 0;
  M66Word R=M6Translation(M66_MMIO,FALSE);
  V[M66_mmio_par]=R;
  // An MMIO aperture need not appear in GetMemoryMap. Require the measured
  // IORT route AND an identity Device mapping. Never fall back to normal RAM.
  if (Overlap && (!D || D->Type!=EfiMemoryMappedIO ||
                  (D->Attribute&(EFI_MEMORY_RP|EFI_MEMORY_RUNTIME)))) {
    V[M66_mmio_status]=1; return M66_NoMmio;
  }
  if ((R&1) || (R&0x000ffffffffff000ULL)!=M66_MMIO || ((R>>56)&0xf3)) {
    V[M66_mmio_status]=2; return M66_NoMmio;
  }
  unsigned Result=M66Sample(V,Io,(CONST volatile unsigned *)(UINTN)M66_MMIO);
  // Page 0's EVENTQ mirrors are optional. Qualify the real register page
  // independently. No queue memory or consumer index is modified here.
  if (V[M66_stable] && V[M66_mmio_checked]==1 && V[M66_iort_policy]==1 &&
      V[M66_idr0]==0x080e723b && V[M66_idr1]==0x0e739814 &&
      V[M66_cr0]==13 && V[M66_ack]==13) {
    CONST UINTN Page=M66_MMIO+0x10000;
    D=M66Descriptor(M,Page,16384,&Overlap);
    BOOLEAN Safe=!Overlap || (D && D->Type==EfiMemoryMappedIO &&
                             !(D->Attribute&(EFI_MEMORY_RP|EFI_MEMORY_RUNTIME)));
    for (UINTN A=Page; Safe && A<Page+16384; A+=4096) {
      R=M6Translation(A,FALSE);
      Safe=!(R&1) && (R&0x000ffffffffff000ULL)==A && !((R>>56)&0xf3);
    }
    if (Safe) {
      CONST volatile UINT32 *Q=(CONST volatile UINT32 *)Page;
      UINT32 P=Q[0xa8/4], C=Q[0xac/4];
      if (P!=MAX_UINT32 && C!=MAX_UINT32) {
        V[M66_cursors]=(M66Word)P | ((M66Word)C<<32);
        V[M66_mmio_checked]|=M66_PAGE1_CHECKED;
      }
    }
  }
  M66RootInfo(E);
  return Result;
}

STATIC VOID M66Capture (M66Record *Record, M6Ram *Ram, UINT32 Board,
                        UINT32 Fabric, UINT32 Pci, UINT32 Window, UINT32 Net)
{
  M66Word *V=Record->v;
  M66Efi E={0};
  E.V=V;
  M66Io Io={&E,M66EfiView,M66Micros,M66Micros(NULL)};
  V[M66_magic]=M66_SIGNATURE; V[M66_phase]=1;
  V[M66_revision]=gST->FirmwareRevision;
  V[M66_session]=(UINT32)M66Ticks() | 1U;
  V[M66_board]=(V[M66_board]&0xffffffff00000000ULL)|Board;
  V[M66_fabric]=Fabric; V[M66_pci]=Pci; V[M66_window]=Window;
  if (Ram) { V[M66_pool]=Ram->pool; V[M66_pool_bytes]=Ram->bytes; V[M66_pool_kind]=M6BootData; }
  M66Cpu(V);
#ifdef M7_TAG
  V[M66_board] |= (M66Word)M7Platform(Board, (UINT32)V[M66_el]) << 32;
#endif
  V[M66_result]=M66_NoRoute;
  if (M6Has(Board,M6_PCI) && (Fabric&31)==31 && V[M66_smmu]==M66_MMIO && V[M66_sid]==M66_SID &&
      V[M66_ecam]==0x780000000ULL && V[M66_el]==2 && V[M66_frequency]) {
    V[M66_result]=M66_NoDevice;
    if ((Pci&0xffff)==0x3804 && (Window&0xc000)==0xc000 && (Net&0x300040)==0x100000 &&
        (Net&15)>=6) V[M66_result]=M66InspectEfi(&E,&Io);
  }
  if (E.Memory.Map) FreePool(E.Memory.Map);
  V[M66_elapsed_us]=M66Micros(NULL)-Io.start;
}

#include "ProbeFile.h"

STATIC VOID M66Finish (EFI_HANDLE Volume, EFI_FILE_PROTOCOL *Root, M66Record *R,
                       M6Ram *Ram, CHAR8 *Args, UINTN Capacity)
{
  M66Word Start=M66Micros(NULL);
  UINT32 Status=M66Save(Volume,Root,R);
  UINT32 Us=M6MinCount(M66Micros(NULL)-Start,MAX_UINT32);
  if (Ram) CopyMem(&Ram->probe,R,sizeof(*R));
  UINTN At=AsciiStrLen(Args);
  if (At+128<Capacity)
    AsciiSPrint(Args+At,Capacity-At,
      " m66-id=0x%x m66-rc=0x%x m66-us=0x%x m66-crc=0x%x m66-efi=0x%x",
      (UINT32)R->v[M66_session],Status,Us,(UINT32)R->v[127],(UINT32)R->v[M66_result]);
  Print(L"SURFACE-M6.6 EFI result=%u capture_us=%u file=%u file_us=%u\n",
        (UINT32)R->v[M66_result],(UINT32)R->v[M66_elapsed_us],Status,Us);
#ifdef M7_TAG
  At=AsciiStrLen(Args);
  if (At+24<Capacity)
    AsciiSPrint(Args+At,Capacity-At," m7-gpu=0x%x",(UINT32)(R->v[M66_board]>>32));
  Print(L"SURFACE-M7 GPU evidence=%x\n",(UINT32)(R->v[M66_board]>>32));
#endif
}

#include "WifiHandoff.h"

STATIC M66View M6ExitView (void *Context,M66Word Address,unsigned Bytes,unsigned Slot)
{
  M6Ram *Ram=(M6Ram *)Context;
  if (Slot>1 || Bytes!=16384 || Address>0x100000000ULL-Bytes ||
      M6Cover(Ram,Address,Bytes,0,0).reason) return NULL;
  for (M66Word P=Address; P<Address+Bytes; P+=4096) {
    CONST M6RamRun *D=M6FindRun(Ram->finalMap,Ram->finalCount,P);
    if (!D || (Ram->finalAttributes[D-Ram->finalMap]&(EFI_MEMORY_RUNTIME|EFI_MEMORY_RP))) return NULL;
    M66Word R=M6Translation(P,FALSE);
    if ((R&1) || (R&0x000ffffffffff000ULL)!=P || ((R>>56)!=0xff && (R>>56)!=0x44)) return NULL;
  }
  return (M66View)(UINTN)Address;
}

STATIC VOID M6ExitEdge (M6Ram *Ram,UINT32 Status)
{
  if (!Ram || Ram->magic!=M6_RAM_MAGIC || !Ram->sealed || !M66Valid(&Ram->probe,1)) return;
  CONST M66Word *E=Ram->probe.v;
  if (!E[M66_stable] || E[M66_el]!=2 || E[M66_strcfg]!=0x10213 ||
      E[M66_smmu]!=M66_MMIO || E[M66_sid]!=M66_SID) return;
  M66Io Io={Ram,M6ExitView,M66Micros,M66Micros(NULL)};
  M66Word El,Sctlr;
  __asm__ volatile ("mrs %0, CurrentEL" : "=r"(El));
  if (El!=8) return;
  __asm__ volatile ("mrs %0, sctlr_el2" : "=r"(Sctlr));
  if (!(Sctlr&1)) return;
  M66Word R=M6Translation(M66_MMIO,FALSE);
  CONST volatile unsigned *Regs=NULL;
  if (!(R&1) && (R&0x000ffffffffff000ULL)==M66_MMIO && !((R>>56)&0xf3))
    Regs=(CONST volatile unsigned *)(UINTN)M66_MMIO;
  M6EdgeSample(Ram,Status,&Io,Regs);
  UINTN Begin=(UINTN)&Ram->exitProof;
  for (UINTN P=Begin&~(UINTN)63; P<Begin+sizeof(Ram->exitProof); P+=64)
    __asm__ volatile ("dc cvac, %0" :: "r"(P) : "memory");
  __asm__ volatile ("dsb sy" ::: "memory");
}

// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// EFI only. Keep the private, post-allocation map and its scratch space
// inside the CPU-only part of the pool. No other memory is dereferenced.
#pragma once
#include "WifiRam.h"

typedef struct {
  UINT32 State, Attempts, Order, Error, Stride, Total, Runs;
  UINT32 Candidates, Protected, Checked, NonWB, Drops, AttributeFlags, Queries;
  M6Ram *Handoff;
} M6ReserveTrace;

STATIC UINT32 M6MinCount (UINTN N, UINT32 Limit)
{
  return N < Limit ? (UINT32)N : Limit;
}

STATIC UINT32 M6ReserveCode (CONST M6ReserveTrace *T)
{
  return T->State | (T->Attempts<<4) | (T->Order<<12) |
         (T->Error<<16) | (T->Stride<<24);
}
STATIC UINT32 M6ReserveCounts (CONST M6ReserveTrace *T)
{
  return T->Total | (T->Runs<<16) | (T->AttributeFlags<<26);
}
STATIC UINT32 M6ReserveSkips (CONST M6ReserveTrace *T)
{
  return M6MinCount(T->Candidates,255) | (M6MinCount(T->Protected,255)<<8) |
         (M6MinCount(T->Checked,255)<<16) | (M6MinCount(T->NonWB,127)<<24) |
         ((UINT32)(T->Drops!=0)<<31);
}

// GetMemoryAttributes reports protection, not the active cache policy.
// Use the translation result for each eligible page without loading or
// storing the target RAM. A denial by either source always wins.
#ifndef M6_TEST_TRANSLATE
STATIC UINT64 M6Translation (UINT64 Address, BOOLEAN Write)
{
  UINT64 El, Prior, Result;
  __asm__ volatile ("mrs %0, CurrentEL" : "=r"(El));
  if (El!=8 && El!=4) return 1;
  __asm__ volatile ("mrs %0, par_el1" : "=r"(Prior));
  if (El==8) {
    if (Write) __asm__ volatile ("at s1e2w, %0" :: "r"(Address) : "memory");
    else __asm__ volatile ("at s1e2r, %0" :: "r"(Address) : "memory");
  } else {
    if (Write) __asm__ volatile ("at s1e1w, %0" :: "r"(Address) : "memory");
    else __asm__ volatile ("at s1e1r, %0" :: "r"(Address) : "memory");
  }
  __asm__ volatile ("isb\nmrs %0, par_el1" : "=r"(Result) :: "memory");
  __asm__ volatile ("msr par_el1, %0\nisb" :: "r"(Prior) : "memory");
  return Result;
}
#endif

// Keep the memory types even across physically adjacent runs. A hole or a
// change of owner must never disappear during coalescing.
STATIC BOOLEAN M6InsertRun (M6RamRun *List, UINT32 *Count, UINT32 Max, UINT64 Start,
                            UINT64 Bytes, UINT32 Kind, UINT32 Access)
{
  UINT32 At=*Count;
  while (At && List[At-1].base>Start) --At;
  if (At<*Count && Start+Bytes>List[At].base) return FALSE;
  if (At) {
    M6RamRun *Prev=List+At-1;
    if (Prev->base+Prev->bytes>Start) return FALSE;
    if (Prev->base+Prev->bytes==Start && Prev->kind==Kind && Prev->access==Access) {
      Prev->bytes+=Bytes;
      return TRUE;
    }
  }
  if (*Count>=Max) return FALSE;
  for (UINT32 I=*Count; I>At; --I) List[I]=List[I-1];
  List[At].base=Start; List[At].bytes=Bytes; List[At].kind=Kind; List[At].access=Access;
  ++*Count;
  return TRUE;
}

STATIC UINT32 M6PageAccess (UINT64 Page)
{
  UINT64 W=M6Translation(Page,TRUE);
  UINT64 R=(W&1) ? M6Translation(Page,FALSE) : W;
  if (R&1) return M6RamProtected;
  if ((R&0x000ffffffffff000ULL)!=Page) return M6RamUnknown;
  UINT32 Cache=(UINT32)(R>>56);
  if (Cache!=0xff && Cache!=0x44) return M6RamUnknown;
  return ((W&1) ? M6RamRO : M6RamRW) | (Cache==0x44 ? M6RamNC : 0);
}

STATIC BOOLEAN M6RecordAccess (M6Ram *Ram, UINT64 Start, UINTN Pages, UINT32 Kind, UINT32 Access)
{
  if (Access&M6RamRW) Ram->safePages+=(UINT32)Pages;
  else if (Access&M6RamRO) Ram->readPages+=(UINT32)Pages;
  else Ram->deniedPages+=(UINT32)Pages;
  if (Access&M6RamNC) Ram->ncPages+=(UINT32)Pages;
  return M6InsertRun (Ram->runs,&Ram->count,M6_RAM_RUNS,Start,(UINT64)Pages<<12,Kind,Access);
}

// EFI_NO_MAPPING can describe a range containing different permissions.
// Split it down to a single page if necessary, never relax a known denial.
STATIC BOOLEAN M6Classify (M6Ram *Ram, EFI_MEMORY_ATTRIBUTE_PROTOCOL *Protocol,
                            M6ReserveTrace *T, UINT64 Start, UINTN Pages, UINT32 Kind,
                            UINT32 Depth)
{
  UINT64 Current=0;
  UINT32 Limit=M6RamRW;
  // Limit subdivision, not later top-level queries (in particular the pool).
  if (Protocol && Protocol->GetMemoryAttributes) {
    ++T->Queries;
    EFI_STATUS Rc=Protocol->GetMemoryAttributes(Protocol,Start,(UINT64)Pages<<12,&Current);
    if (Rc==EFI_NO_MAPPING && Pages>1 && Depth<20 && Ram->divided<8192) {
      UINTN Half=Pages/2;
      ++Ram->divided;
      return M6Classify(Ram,Protocol,T,Start,Half,Kind,Depth+1) &&
             M6Classify(Ram,Protocol,T,Start+((UINT64)Half<<12),Pages-Half,Kind,Depth+1);
    }
    if (!EFI_ERROR(Rc)) {
      if (Current&EFI_MEMORY_RP) return M6RecordAccess(Ram,Start,Pages,Kind,M6RamProtected);
      if (Current&(EFI_MEMORY_RO|EFI_MEMORY_WP)) Limit=M6RamRO;
    } else if (Rc!=EFI_NO_MAPPING && Rc!=EFI_UNSUPPORTED) {
      return M6RecordAccess(Ram,Start,Pages,Kind,M6RamUnknown);
    }
  }
  T->AttributeFlags|=16;
  if (Pages>262144-Ram->pages) return M6RecordAccess(Ram,Start,Pages,Kind,M6RamUnknown);
  Ram->pages+=(UINT32)Pages;
  for (UINTN I=0; I<Pages; ++I) {
    UINT64 Address=Start+((UINT64)I<<12);
    UINT32 Access=M6PageAccess(Address);
    if (Limit==M6RamRO && (Access&M6RamRW)) Access=M6RamRO|(Access&M6RamNC);
    if (Access&M6RamRW) T->AttributeFlags|=32;
    if (!M6RecordAccess(Ram,Address,1,Kind,Access)) return FALSE;
  }
  return TRUE;
}

STATIC BOOLEAN M6Describe (M6Ram *Ram, CONST EFI_MEMORY_DESCRIPTOR *D,
                            EFI_MEMORY_ATTRIBUTE_PROTOCOL *Protocol, M6ReserveTrace *T)
{
  if (D->Type!=EfiBootServicesData && D->Type!=EfiLoaderData) return TRUE;
  ++T->Candidates;
  UINT64 A=D->Attribute;
  if ((A&EFI_MEMORY_RUNTIME) || D->NumberOfPages>(1ULL<<28) ||
      !M6RunBounds(D->PhysicalStart,D->NumberOfPages<<12)) {
    ++T->Drops; return TRUE;
  }
  if (A&EFI_MEMORY_WP) T->AttributeFlags|=1;
  if (A&EFI_MEMORY_RO) T->AttributeFlags|=2;
  if (A&EFI_MEMORY_RP) T->AttributeFlags|=4;
  if (!(A&EFI_MEMORY_WB)) ++T->NonWB;
  UINT32 Before=Ram->safePages, Denied=Ram->deniedPages+Ram->readPages;
  if (!M6Classify(Ram,Protocol,T,D->PhysicalStart,(UINTN)D->NumberOfPages,
                  D->Type,0)) return FALSE;
  if (Before!=Ram->safePages) ++T->Checked;
  if (Denied!=Ram->deniedPages+Ram->readPages) ++T->Protected;
  return TRUE;
}

// Called on every EBS attempt, before the loader transforms the final map.
// No boot services, allocation, device access or writes to EFI-owned RAM.
STATIC VOID M6FinalRanges (M6Ram *Ram, CONST EFI_MEMORY_DESCRIPTOR *Map, UINTN Size,
                           UINTN Step, UINT32 Version)
{
  if (!Map || !Size || Step<sizeof(*Map) || (Step&7) || Size%Step ||
      Version!=EFI_MEMORY_DESCRIPTOR_VERSION) return;
  for (UINTN I=0; I<Size; I+=Step) {
    CONST EFI_MEMORY_DESCRIPTOR *D=(CONST EFI_MEMORY_DESCRIPTOR *)((CONST UINT8 *)Map+I);
    if (D->NumberOfPages>(1ULL<<28) || !M6RunBounds(D->PhysicalStart,D->NumberOfPages<<12)) continue;
    UINT32 Kind=D->Type<M6Other ? D->Type : M6Other;
    if (D->Attribute&EFI_MEMORY_RUNTIME) Kind=M6Runtime;
    if (!M6InsertRun(Ram->finalMap,&Ram->finalCount,M6_RAM_FINAL,D->PhysicalStart,
                     D->NumberOfPages<<12,Kind,0)) return;
  }
  Ram->sealed=1;
}

STATIC VOID M6SealWifi (M6Ram *Ram, CONST EFI_MEMORY_DESCRIPTOR *Map, UINTN Size,
                        UINTN Step, UINT32 Version)
{
  if (!Ram || Ram->magic!=M6_RAM_MAGIC) return;
  ++Ram->attempts;
  Ram->sealed=0;
  Ram->finalCount=0;
  ZeroMem(Ram->finalMap,sizeof(Ram->finalMap));
  M6FinalRanges(Ram,Map,Size,Step,Version);
  // Preserve descriptor attributes separately from the permissions model.
  // Adjacent runs can coalesce. Mark mixed attributes as unknown.
  ZeroMem(Ram->finalAttributes,sizeof(Ram->finalAttributes));
  if (Ram->sealed) {
    UINT8 Seen[M6_RAM_FINAL]={0};
    for (UINTN I=0; I<Size; I+=Step) {
      CONST EFI_MEMORY_DESCRIPTOR *D=(CONST EFI_MEMORY_DESCRIPTOR *)((CONST UINT8 *)Map+I);
      CONST M6RamRun *Run=M6FindRun(Ram->finalMap,Ram->finalCount,D->PhysicalStart);
      if (!Run) continue;
      UINTN At=Run-Ram->finalMap;
      if (!Seen[At]) Ram->finalAttributes[At]=D->Attribute;
      else if (Ram->finalAttributes[At]!=D->Attribute) Ram->finalAttributes[At]=~0ULL;
      Seen[At]=1;
    }
  }
  // A failed retry must also invalidate any previously sealed snapshot.
#ifndef M6_TEST_TRANSLATE
  for (UINTN P=(UINTN)Ram; P<(UINTN)Ram+sizeof(*Ram); P+=64)
    __asm__ volatile ("dc cvac, %0" :: "r"(P) : "memory");
  __asm__ volatile ("dsb sy" ::: "memory");
#endif
}

STATIC BOOLEAN M6WifiRamMap (M6Ram *Ram, UINT64 Base, UINTN Bytes, UINT64 Scan, UINTN ScanBytes,
                             EFI_MEMORY_ATTRIBUTE_PROTOCOL *Protocol, M6ReserveTrace *T)
{
  // Separate map scratch by 64 KiB. This avoids a second pool allocation
  // after EFI has handed out the last suitably aligned low-memory block.
  CONST UINTN Max = 1024*1024;
  UINT8 *Map = ((UINT8 *)Ram)+65536;
  UINTN Size=Max, Key=0, Step=0;
  UINT32 Version=0;
  ZeroMem (Ram, sizeof (*Ram));
  Ram->pool=Base;
  Ram->bytes=Bytes;
  EFI_STATUS Rc = gBS->GetMemoryMap (&Size, (EFI_MEMORY_DESCRIPTOR *)Map, &Key, &Step, &Version);
  T->Stride=M6MinCount(Step,255);
  T->Error=(UINT32)(Rc&255);
  T->State=2;
  if (EFI_ERROR (Rc)) return FALSE;
  T->State=3;
  if (Version!=EFI_MEMORY_DESCRIPTOR_VERSION || !Size || Size>Max ||
      Step<sizeof(EFI_MEMORY_DESCRIPTOR) || (Step&7) || Size%Step) return FALSE;
  T->Total=(UINT32)(Size/Step);
  BOOLEAN Covered=FALSE;
  // Give our own allocation first use of the bounded translation budget.
  for (UINTN Pass=0; Pass<2; ++Pass) {
    for (UINTN I=0; I<Size; I+=Step) {
      EFI_MEMORY_DESCRIPTOR *D=(EFI_MEMORY_DESCRIPTOR *)(Map+I);
      if (D->NumberOfPages>(1ULL<<28)) { if (Pass) ++T->Drops; continue; }
      BOOLEAN Own=(BOOLEAN)(M6Inside(Base,Bytes,D->PhysicalStart,D->NumberOfPages<<12) ||
        (ScanBytes && M6Inside(Scan,ScanBytes,D->PhysicalStart,D->NumberOfPages<<12)));
      if ((Pass==0)!=Own) continue;
      if (!M6Describe(Ram,D,Protocol,T)) { T->State=4; return FALSE; }
    }
  }
  for (UINT32 I=0; I<Ram->count; ++I) {
    CONST M6RamRun *D=&Ram->runs[I];
    if (D->access&M6RamRW) ++T->Runs;
    if (D->kind==EfiBootServicesData && D->access==M6RamRW &&
        M6Inside(Base,Bytes,D->base,D->bytes)) Covered=TRUE;
  }
  if (!T->Runs) { T->State=5; return FALSE; }
  if (!Covered) { T->State=6; return FALSE; }
  Ram->magic=M6_RAM_MAGIC;
  T->Handoff=Ram;
  T->State=7;
  return TRUE;
}

#ifndef M6_RESERVE_POINTER
#define M6_RESERVE_POINTER(Address) ((M6Ram *)(UINTN)(Address))
#endif

STATIC UINT32 M6ReserveWifi (M6ReserveTrace *T)
{
  EFI_GUID Guid=EFI_MEMORY_ATTRIBUTE_PROTOCOL_GUID;
  EFI_MEMORY_ATTRIBUTE_PROTOCOL *Protocol=NULL;
  if (EFI_ERROR(gBS->LocateProtocol(&Guid,NULL,(VOID **)&Protocol))) Protocol=NULL;
  if (Protocol) T->AttributeFlags|=8;
  T->State=1;
  for (UINT32 Order=3; Order; --Order) {
    UINT32 Units=1U<<Order;
    for (UINT32 Base=0x100-2*Units; Base>=0x90; Base-=Units) {
      EFI_PHYSICAL_ADDRESS Address=((UINT64)Base<<24);
      ++T->Attempts;
      EFI_STATUS Rc=gBS->AllocatePages(AllocateAddress,EfiBootServicesData,Units<<12,&Address);
      T->Error=(UINT32)(Rc&255);
      if (EFI_ERROR(Rc)) continue;
      T->Order=Order;
      if (Address!=((UINT64)Base<<24)) { T->State=8; }
      else {
        M6Ram *Ram=M6_RESERVE_POINTER(Address);
        EFI_PHYSICAL_ADDRESS Disp=0;
        UINT32 Length=0;
#ifdef M7_DISPLAY_OWNED
        // Separate low, boot-lifetime allocation. Never borrow Wi-Fi pages.
        // Try a cursor-only allocation if two scanout slots cannot fit.
        for (UINT32 I=0; !Length && I<2; ++I) {
          UINT32 N=I ? M7_CURSOR_STORE : M7_DISPLAY_STORE;
          for (UINT32 A=0xf8000000u; A>=0x90000000u; A-=0x1000000u) {
            Disp=A;
            if (!EFI_ERROR(gBS->AllocatePages(AllocateAddress,EfiBootServicesData,N>>12,&Disp))) {
              if (Disp==A) Length=N;
              else gBS->FreePages(Disp,N>>12);
              break;
            }
          }
        }
#endif
        BOOLEAN Ok=M6WifiRamMap(Ram,Address,(UINTN)Units<<24,Disp,Length,Protocol,T);
        // Do not hand off a copy of the firmware map.
        ZeroMem(((UINT8 *)Ram)+65536,1024*1024);
#ifdef M7_DISPLAY_OWNED
        if (Length) {
          if (Ok) {
            Ram->displayBase=(UINT32)Disp;
            Ram->displayBytes=Length;
            Ram->displayTag=M7_TAG;
            // Check only translations. No EFI display or SMMU register writes.
            // GPU0 display inputs 0x30000/1 map to the same APPS MMU-500
            // as URS0/1. A CPU identity translation alone cannot prove that.
            Ram->displayProof=M7DisplayRoutes<<3;
            CONST UINT32 Check[3]={0x15000000,0x0ae00000,0x0ae3a000};
            for (UINT32 I=0;I<3;++I) {
              UINT64 P=M6Translation(Check[I],FALSE);
              if (!(P&1) && (P&0x000ffffffffff000ULL)==Check[I] && !((P>>56)&0xf3))
                Ram->displayProof|=1u<<I;
            }
          } else gBS->FreePages(Disp,Length>>12);
        }
        // 27.3-0.10.2: and for an external display, where there is room. Without it only that display is missing. It is of the type that nobody touches,
        // and comes after the map above: so it takes nothing of the pages that may be looked at there, and is in no other driver's way.
        for (UINT32 A=0xf8000000u; Ok && Length==M7_DISPLAY_STORE && !Ram->screenBytes && A>=0x90000000u; A-=0x1000000u) {
          EFI_PHYSICAL_ADDRESS Got=A;
          if (EFI_ERROR(gBS->AllocatePages(AllocateAddress,EfiReservedMemoryType,M7_SCREEN_STORE>>12,&Got))) continue;
          if (Got==A) { Ram->screenBase=A; Ram->screenBytes=M7_SCREEN_STORE; }
          else gBS->FreePages(Got,M7_SCREEN_STORE>>12);
        }
#endif
        if (Ok) return (Order<<24)|(Base<<16);
        ZeroMem(Ram,sizeof(*Ram));
      }
      Rc=gBS->FreePages(Address,Units<<12);
      if (EFI_ERROR(Rc)) { T->State=9; T->Error=(UINT32)(Rc&255); return 0; }
      // Only pool coverage can depend on this particular address. Do not
      // retry a malformed map or permission error for the whole system.
      if (T->State!=6) return 0;
      if (T->Attempts>=4) return 0;
      M6ReserveTrace Next={0};
      Next.Attempts=T->Attempts;
      Next.State=1;
      Next.AttributeFlags=T->AttributeFlags&8;
      *T=Next;
    }
  }
  return 0;
}

// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Exercise the same allocator and EFI handoff used by the loader.
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#define STATIC static
#define CONST const
#define TRUE 1
#define FALSE 0
#define EFI_ERROR(rc) ((rc)!=0)
#define EFI_MEMORY_DESCRIPTOR_VERSION 1
#define EFI_NO_MAPPING 17
#define EFI_UNSUPPORTED 3
#define EFI_MEMORY_ATTRIBUTE_PROTOCOL_GUID 1
#define EFI_MEMORY_RUNTIME (1ULL<<63)
#define EFI_MEMORY_WB 8u
#define EFI_MEMORY_WP 4096u
#define EFI_MEMORY_RP 8192u
#define EFI_MEMORY_RO 131072u
#define ZeroMem(p,n) memset((p),0,(n))
typedef unsigned UINT32, BOOLEAN, EFI_GUID, EFI_STATUS;
typedef unsigned char UINT8;
typedef uint64_t EFI_PHYSICAL_ADDRESS, UINT64;
typedef size_t UINTN;
typedef void VOID;
enum { AllocateAddress=2, EfiLoaderData=2,EfiBootServicesData=4 };
typedef struct { UINT32 Type; UINT64 PhysicalStart,VirtualStart,NumberOfPages,Attribute; } EFI_MEMORY_DESCRIPTOR;
typedef struct P { EFI_STATUS (*GetMemoryAttributes)(struct P *,UINT64,UINT64,UINT64 *); } EFI_MEMORY_ATTRIBUTE_PROTOCOL;
struct Efi {
    EFI_STATUS (*LocateProtocol)(EFI_GUID *,void *,void **);
    EFI_STATUS (*AllocatePages)(unsigned,unsigned,unsigned,UINT64 *);
    EFI_STATUS (*GetMemoryMap)(UINTN *,EFI_MEMORY_DESCRIPTOR *,UINTN *,UINTN *,UINT32 *);
    EFI_STATUS (*FreePages)(UINT64,unsigned);
};
static struct Efi services,*gBS=&services;
static EFI_MEMORY_ATTRIBUTE_PROTOCOL attr;
static unsigned fault,allocs,frees,reads;
static uint64_t pool,length;
static uint8_t *data;
#define M6_TEST_TRANSLATE 1
#define M6_RESERVE_POINTER(address) ((M6Ram *)data)
static uint8_t finalData[65536] __attribute__((aligned(8)));
static UINT64 M6Translation(UINT64 p,BOOLEAN write) {
    ++reads;
    assert(p>=0x80000000 && p<0x100000000ULL);
    if (fault==10 || (fault==18 && write)) return 1;
    if (fault==20) p+=4096;
    if (fault==17 || fault==21 || (fault==19 && (p&4096))) return p|(0x44ULL<<56);
    return p|(0xffULL<<56);
}
#include "../../platform/handoff/WifiReserve.h"
static unsigned query(EFI_MEMORY_ATTRIBUTE_PROTOCOL *a,UINT64 pa,UINT64 len,UINT64 *out) {
    assert(a==&attr && pa>=0x80000000 && len);
    *out=fault==5?EFI_MEMORY_RO:0;
    if (fault==14) {
        if (len>4096) return EFI_NO_MAPPING;
        if (pa>=0x88002000) *out=EFI_MEMORY_RO;
    }
    if (fault==15) *out=EFI_MEMORY_RP;
    if (fault==16) return 15;
    return fault==9 || (fault>=17 && fault<=20) ? EFI_UNSUPPORTED : 0;
}
static unsigned locate(EFI_GUID *g,void *reg,void **out) {
    assert(*g && !reg);
    *out=&attr;
    return fault==10;
}
static unsigned alloc(unsigned mode,unsigned ty,unsigned pages,UINT64 *a) {
    assert(mode==AllocateAddress && ty==EfiBootServicesData && !pool && !(*a%((UINT64)pages<<12)));
    ++allocs;
    if (fault==1 || (fault==6 && pages>8192)) return 14;
    if (fault==8) *a+=4096;
    pool=*a; length=(UINT64)pages<<12;
    return 0;
}
static unsigned release(UINT64 addr,unsigned n) {
    assert(pool==addr && length==((UINT64)n<<12));
    ++frees;pool=0;
    return fault==11;
}
static unsigned map(UINTN *size,EFI_MEMORY_DESCRIPTOR *d,UINTN *key,UINTN *stride,UINT32 *version) {
    assert(pool && (void *)d==(void *)(data+65536) && *size>=1024*1024);
    *stride=fault==3?1:48; *key=10; *version=1;
    unsigned cnt=fault==4?1040:8;
    *size=cnt*48;
    for (unsigned i=0;i<cnt;++i) {
        EFI_MEMORY_DESCRIPTOR *v=(void *)((UINT8 *)d+i*48);
        v->Type=EfiBootServicesData;
        v->PhysicalStart=0x88000000+i*8192;
        v->NumberOfPages=1;
        v->Attribute=EFI_MEMORY_WB;
        if (!i) { v->PhysicalStart=pool; v->NumberOfPages=length>>12; }
        if (i==1) v->Type=0;
        if (i==2) v->Attribute|=EFI_MEMORY_RUNTIME;
        if (i==3) v->PhysicalStart=0x1000;
        if (i==4) v->PhysicalStart=(1ULL<<40);
        if (i==5) v->NumberOfPages=UINT64_MAX;
        if (i==7) v->PhysicalStart-=4096;
        if (fault==5 || fault==7 || fault==9 || fault==10) v->Attribute|=EFI_MEMORY_WP;
        if (fault==12) v->Attribute&=~(UINT64)EFI_MEMORY_WB;
        if (fault==13 && !i && allocs==1) v->Type=0;
    }
    memcpy(finalData,d,*size);
    return fault==2 || fault==11 ? 5 : 0;
}
int main(void) {
    services=(struct Efi){locate,alloc,map,release};
    attr.GetMemoryAttributes=query;
    data=malloc(2<<20);
    assert(data);
    const unsigned result[]={7,1,2,3,4,5,7,7,8,7,5,9,7,7};
    for (fault=0;fault<sizeof(result)/sizeof(*result);++fault) {
        memset(data,0xcc,2<<20);
        M6ReserveTrace t={0};
        pool=0; reads=frees=allocs=0;
        unsigned word=M6ReserveWifi(&t);
        assert(t.State==result[fault] && (M6ReserveCode(&t)&15)==t.State);
        assert((M6ReserveCounts(&t)&65535)==t.Total && (M6ReserveSkips(&t)&255)==M6MinCount(t.Candidates,255));
        assert(t.Attempts==allocs);
        if (t.State==7) {
            assert(pool==((word>>16&255u)<<24) && length==(16ULL<<(20+(word>>24))));
            assert(t.Handoff==(M6Ram *)data && !M6RamValid(t.Handoff,pool,(unsigned)length,1ULL<<32,1ULL<<33));
            M6SealWifi(t.Handoff,(EFI_MEMORY_DESCRIPTOR *)finalData,t.Total*t.Stride,t.Stride,1);
            assert(t.Runs==2 && M6RamValid((M6Ram *)data,pool,(unsigned)length,1ULL<<32,1ULL<<33));
            if (fault==6) assert(length==(32u<<20));
            if (fault==7) assert(t.Checked && reads==2+(length>>12));
            if (fault==9 || fault==12) assert(reads==2+(length>>12));
            if (fault==13) assert(frees==1 && allocs==2);
            assert(!M6RamAllows((M6Ram *)data,0x88002000,16,1ULL<<32,1ULL<<33));
            assert(M6RamAllows((M6Ram *)data,0x8800c000,8192,1ULL<<32,1ULL<<33));
        } else assert(!word && !pool && frees==(fault!=1));
        if (fault!=1 && fault!=8)
            for (unsigned i=65536;i<65536+(1<<20);++i) assert(!data[i]);
    }
    // A mixed, four-page stream table. Only two of its pages are writable.
    const UINT64 base=0x88000000;
    const UINT64 kernel=1ULL<<32, span=1ULL<<33;
    M6Ram *ram=(M6Ram *)data;
    M6ReserveTrace trace={0};
    memset(ram,0,sizeof(*ram));
    ram->magic=M6_RAM_MAGIC;
    ram->pool=0xf0000000; ram->bytes=128ULL<<20;
    fault=14;
    assert(M6Classify(ram,&attr,&trace,base,4,M6BootData,0));
    assert(ram->divided==3 && ram->count==2 && ram->readPages==2 && ram->safePages==2);
    EFI_MEMORY_DESCRIPTOR last[]={{M6BootData,base+4096,0,3,EFI_MEMORY_WB},
                                  {M6BootData,base,0,1,EFI_MEMORY_WB}};
    M6SealWifi(ram,last,sizeof(last),sizeof(last[0]),1);
    M6Access a=M6CheckRam(ram,base,16384,kernel,span,0);
    assert(!a.reason && a.pieces==3);
    assert(M6CheckRam(ram,base,16384,kernel,span,1).reason==12);
    assert(M6RamAllows(ram,base,8192,kernel,span));
    last[0].Type=M6LoaderData;
    M6SealWifi(ram,last,sizeof(last),sizeof(last[0]),1);
    assert(M6CheckRam(ram,base,16384,kernel,span,0).reason==9);
    last[0].Attribute|=EFI_MEMORY_RUNTIME;
    M6SealWifi(ram,last,sizeof(last),sizeof(last[0]),1);
    assert(M6CheckRam(ram,base,16384,kernel,span,0).reason==8);
    M6SealWifi(ram,last+1,sizeof(last[0]),sizeof(last[0]),1);
    assert(M6CheckRam(ram,base,16384,kernel,span,0).reason==7);
    last[0]=last[1];
    M6SealWifi(ram,last,sizeof(last),sizeof(last[0]),1);
    assert(!ram->sealed && !M6RamAllows(ram,base,8,kernel,span));
    M6SealWifi(ram,last,sizeof(last),8,1);
    assert(!ram->sealed);
    for (fault=15;fault<22;++fault) {
        ram->count=0;
        last[0].NumberOfPages=4;
        M6SealWifi(ram,last,sizeof(last[0]),sizeof(last[0]),1);
        reads=0;
        assert(M6Classify(ram,&attr,&trace,base,4,M6BootData,0));
        a=M6CheckRam(ram,base,16384,kernel,span,0);
        if (fault==15) assert(a.reason==10 && !reads);
        if (fault==16) assert(a.reason==11 && !reads);
        if (fault==17) assert(!a.reason && a.nc && reads==4);
        if (fault==18) assert(!a.reason && reads==8 && !M6RamAllows(ram,base,8,kernel,span));
        if (fault==19) assert(a.reason==13);
        if (fault==20) assert(a.reason==11);
        // A successful protection query must not imply write-back caching.
        if (fault==21) assert(!a.reason && a.nc && reads==4);
    }
    free(data);
}

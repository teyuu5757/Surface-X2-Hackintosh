// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Host model for the read-only BAR survey, including partial firmware failures.
#include <stdint.h>
#include <stddef.h>
#include <assert.h>
#define STATIC static
#define CONST const
#define MAX_UINT32 UINT32_MAX
#define BIT20 (1u<<20)
#define BIT21 (1u<<21)
#define EFI_ERROR(v) ((v)!=0)
typedef unsigned UINT32, BOOLEAN, EFI_STATUS;
typedef uint64_t UINT64;
typedef uint16_t UINT16;
typedef void VOID;
typedef struct {
    unsigned Desc, Len, ResType;
    uint64_t AddrRangeMin, AddrLen, AddrTranslationOffset;
} EFI_ACPI_ADDRESS_SPACE_DESCRIPTOR;
typedef struct pci EFI_PCI_IO_PROTOCOL;
typedef unsigned (*cfg_fn)(struct pci *,unsigned,unsigned,unsigned,void *);
struct pci {
    unsigned (*Attributes)(struct pci *,unsigned,uint64_t,uint64_t *);
    unsigned (*GetBarAttributes)(struct pci *,unsigned,uint64_t *,void **);
    struct { cfg_fn Read, Write; } Pci;
    struct { unsigned (*Read)(struct pci *,unsigned,unsigned,unsigned,unsigned,void *); } Mem;
};
enum { EfiPciIoAttributeOperationGet, EfiPciIoAttributeOperationEnable, EfiPciIoAttributeOperationDisable,
       EfiPciIoWidthUint16, EfiPciIoWidthUint32, EFI_PCI_IO_ATTRIBUTE_MEMORY = 2,
       EFI_PCI_IO_ATTRIBUTE_BUS_MASTER = 4, ACPI_ADDRESS_SPACE_DESCRIPTOR=0x8a, ACPI_ADDRESS_SPACE_TYPE_MEM=0 };
static EFI_ACPI_ADDRESS_SPACE_DESCRIPTOR bar={0x8a,sizeof(bar)-3,0,0x78400000,0x200000,0};
static unsigned cmd, fault, reads, writes, enables, disables;
static void FreePool(void *v) { assert(v==&bar); }
#include "../../drivers/wifi/WifiBoot.h"
static unsigned attr(struct pci *p,unsigned op,uint64_t bits,uint64_t *out) {
    assert(p && bits!=4);
    if (!op) { *out=0; return fault==1; }
    assert(bits==2);
    if (op==1) { ++enables; cmd=2; return fault==2; }
    ++disables;
    if (fault!=4 && fault!=5) cmd=0;
    return cmd;
}
static unsigned desc(struct pci *p,unsigned index,uint64_t *s,void **d) {
    assert(p && !index && !s); *d=&bar; return 0;
}
static unsigned read_cmd(struct pci *p,unsigned w,unsigned off,unsigned n,void *dst) {
    assert(p && w==EfiPciIoWidthUint16 && off==4 && n==1);
    *(uint16_t *)dst=cmd;
    return 0;
}
static unsigned write_cmd(struct pci *p,unsigned w,unsigned off,unsigned n,void *src) {
    assert(p && w==EfiPciIoWidthUint16 && off==4 && n==1 && !*(uint16_t *)src);
    ++writes;
    if (fault==5) return 1;
    cmd=0;
    return 0;
}
static unsigned mem(struct pci *p,unsigned w,unsigned i,unsigned off,unsigned n,void *dst) {
    assert(p && cmd==2 && !i && n==1 && w==EfiPciIoWidthUint32);
    unsigned value=0;
    ++reads;
    switch (off) {
        case 0: value=0x100; break;
        case 8: value=0x10000; break;
        case 0x48: value=0x101; break;
        case 0x28: value=fault==6 ? 0xffc : 0x100; break;
        case 0x128: value=2; break;
        default: assert(0);
    }
    *(unsigned *)dst=value;
    return fault==3 || fault==reads+10;
}
int main(void) {
    struct pci p={attr,desc,{read_cmd,write_cmd},{mem}};
    unsigned window=0;
    unsigned h[64]={0}; h[4]=0x78400004;
    for (fault=0;fault<=15;++fault) {
        reads=writes=enables=disables=cmd=0;
        unsigned r=M6WifiBoot(&p,0x46b3804,h,&window);
        assert(enables==disables && cmd==(fault==5 ? 2u : 0u));
        assert(writes==(unsigned)(fault==4 || fault==5));
        assert(!!(r&BIT21)==(fault==5));
        if (!fault) assert(r==0x2120117 && reads==5);
        if (fault==1 || fault==2) assert(!reads);
        if (fault==6) assert(reads==4 && (r&15)==6);
        if (fault>=11) assert((r&15)<7 && (r&BIT20));
    }
    enables=0;
    assert(M6WifiBoot(&p,0x3c04,h,&window)==1);
    assert(M6WifiBoot(&p,0x7804,h,&window)==1);
    bar.AddrLen=4096;
    assert((M6WifiBoot(&p,0x3804,h,&window)&15)==2);
    h[4]=0x78001004;
    assert(M6WifiBoot(&p,0x3804,h,&window)==1);
    assert(!enables);
    fault=cmd=0;
    h[4]=0x78000004; bar.AddrLen=0x200000; bar.AddrRangeMin=0x78000000;
    assert(M6WifiBoot(&p,0x3804,h,&window)==0x120117 && (window&0xc1ff)==0xc001);
    h[4]=0x9000000c; h[5]=7; bar.AddrRangeMin=0x790000000ULL;
    assert(M6WifiBoot(&p,0x3804,h,&window)==0x120117 && (window&0xc1ff)==0xc081);
    assert(!M6WifiSlot(0x80000004,7) && !M6WifiSlot(0x78001004,0));
    assert(M6PoolSize(0x03f00000)==0x8000000 && !M6PoolSize(0x03f10000));
    assert(!M6PoolSize(0x03f80000) && !M6PoolSize(0x01800000));
    assert(!M6DmaGate(20,0,0,0) && M6DmaGate(20,1,1,0)==2);
    assert(M6DmaGate(20,0,0,1<<20)==3 && M6DmaGate(20,1,0,0)==1);
}

// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// drivers/storage/DiskBoot.h on a model of the firmware's PCI driver. Only the header of a device may be read, and nothing written.
#undef NDEBUG
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define STATIC static
#define EFI_ERROR(v) ((v)!=0)
#define EFI_PCI_IO_PROTOCOL_GUID 1
typedef unsigned UINT32, EFI_STATUS, EFI_GUID;
typedef size_t UINTN;
typedef void VOID, *EFI_HANDLE;
enum { EfiPciIoWidthUint32=2 };
typedef struct pci {
    unsigned (*GetLocation)(struct pci *,UINTN *,UINTN *,UINTN *,UINTN *);
    struct { unsigned (*Read)(struct pci *,unsigned,unsigned,unsigned,void *); } Pci;
    unsigned seg,bus,dev,header[16],broken;
} EFI_PCI_IO_PROTOCOL;
static unsigned handle(EFI_HANDLE h,EFI_GUID *g,void **out) { assert(*g==1); *out=h; return !h; }
static struct { unsigned (*HandleProtocol)(EFI_HANDLE,EFI_GUID *,void **); } services={handle},*gBS=&services;
#include "../../drivers/storage/DiskBoot.h"

static unsigned location(struct pci *p,UINTN *s,UINTN *b,UINTN *d,UINTN *f) { *s=p->seg; *b=p->bus; *d=p->dev; *f=0; return p->broken==1; }
static unsigned header(struct pci *p,unsigned w,unsigned off,unsigned n,void *out)
{
    assert(w==EfiPciIoWidthUint32 && !off && n==16);
    memcpy(out,p->header,64);
    return p->broken==2;
}
static struct pci port(unsigned seg) { struct pci p={location,{header},seg,0,0,{0x012017cb,0x00100007,0x06040000,0x10000,0,0,0x10100,0,0x7a407a40},0}; return p; }
static struct pci disk(unsigned seg) { struct pci p={location,{header},seg,1,0,{0xa80d144d,0x00100406,0x01080200,0,0x7a400004,0},0}; return p; }

int main(void)
{
    struct pci wifiPort=port(4),wifi=disk(4),diskPort=port(5),ssd=disk(5),other=disk(7);
    wifi.header[0]=0x110717cb;
    // Mass storage of another kind, as an SD card reader, comes before it.
    wifi.header[2]=0x01080101;
    EFI_HANDLE all[]={&wifiPort,0,&wifi,&ssd,&diskPort,&other};
    M6Disk d={0};
    M6DiskSurvey(all,5,&d);
    assert(d.found==1 && d.segment==5 && d.rid==0x100 && d.id==0xa80d144d && d.klass==0x010802 && d.command==0x406);
    assert(d.barLo==0x7a400004 && !d.barHi && d.bridge==0x012017cb && d.bridgeCommand==7 && d.buses==0x10100 && d.memory==0x7a407a40);
    // A second one is counted, not taken.
    memset(&d,0,sizeof(d)); M6DiskSurvey(all,6,&d);
    assert(d.found==2 && d.segment==5);
    // The port of another segment is not this one's.
    memset(&d,0,sizeof(d)); M6DiskSurvey(all,4,&d);
    assert(d.found==1 && !d.bridge);
    // None, or none that answers.
    memset(&d,0,sizeof(d)); M6DiskSurvey(all,3,&d); assert(!d.found && !d.segment && !d.id);
    memset(&d,0,sizeof(d)); M6DiskSurvey(all,0,&d); assert(!d.found);
    for (ssd.broken=1;ssd.broken<=2;++ssd.broken) { memset(&d,0,sizeof(d)); M6DiskSurvey(all,5,&d); assert(!d.found); }
    ssd.broken=0; memset(ssd.header,255,64);
    memset(&d,0,sizeof(d)); M6DiskSurvey(all,5,&d); assert(!d.found);
    puts("PASS DiskBoot.h: the disk's place from the firmware, and only headers read");
    return 0;
}

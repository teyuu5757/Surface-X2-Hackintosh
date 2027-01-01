// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Private, versioned handoff at the start of the allocation. Never publish
// memory addresses or descriptors to the journal.
#pragma once
#include "ProbeRecord.h"
#define M6_RAM_MAGIC 0x4d365238U
#define M6_RAM_RUNS 1023U
#define M6_RAM_FINAL 768U
// EFI memory types, plus an explicit runtime marker.
enum { M6LoaderData=2, M6BootData=4, M6Other=254, M6Runtime=255 };
enum { M6RamRW=1, M6RamRO=2, M6RamNC=4, M6RamProtected=8, M6RamUnknown=16 };
typedef struct {
    unsigned long long base, bytes;
    unsigned kind, access;
} M6RamRun;
// 27.3-0.1.3. Where the firmware has the disk inside the machine (drivers/storage/DiskBoot.h), as its PCI driver answers. All zero if
// it knows of none. BRIDGE: the port above it.
typedef struct {
    unsigned found, segment, rid, id, klass, command, barLo, barHi;
    unsigned bridge, bridgeCommand, buses, memory;
} M6Disk;
typedef struct {
    unsigned magic, count;
    unsigned long long pool, bytes;
    unsigned finalCount, sealed, divided, pages, safePages, readPages, ncPages, deniedPages;
    M6RamRun runs[M6_RAM_RUNS], finalMap[M6_RAM_FINAL];
    unsigned long long finalAttributes[M6_RAM_FINAL];
    unsigned attempts;
    M66Record probe; // CPU only. Never part of a DMA payload or boot arguments.
    M66Record exitProof; // Last post-EBS stream snapshot + bounded attempt history
    // Optional M7 allocation. Outside the radio pool and excluded from
    // stream/table walks. The original ABI offsets above remain unchanged.
    unsigned displayBase, displayBytes, displayProof, displayTag;
    M6Disk disk;
    // 27.3-0.10.2. For the pictures of an external display, below 4 GiB, where the display engine reaches and macOS has nothing. 0: no room.
    unsigned screenBase, screenBytes;
} M6Ram;
#define M7_CURSOR_STORE (2u*128u*128u*4u)
#define M7_DISPLAY_STORE (2u*2880u*1920u*4u+M7_CURSOR_STORE)
#define M7_SCREEN_STORE (128u<<20)
typedef struct {
    unsigned reason, kind, access, pieces, nc;
} M6Access;
typedef char M6HandoffFits[(sizeof(M6Ram)<=65536)?1:-1];

static inline int M6Inside(unsigned long long p, unsigned long long len,
                           unsigned long long base, unsigned long long bytes)
{
    return len && p >= base && len <= bytes && p-base <= bytes-len;
}
#define M6_WIFI_CONTROL_BYTES (2U<<20)
// Arm IHI 0070 G.a 5.1. For a validated L1STD, the SMMU ignores the low
// L2Ptr bits below the array size. Keep the raw descriptor for change
// detection and restoration. Never round a queue, page table or STE this way.
static inline unsigned long long M6LeafBase(unsigned long long descriptor)
{
    unsigned span=descriptor&31;
    if (!span || span>11 || (descriptor&0xff00000000000020ULL)) return 0;
    return descriptor & ~((32ULL<<span)-1);
}
static inline int M6WifiPayload(unsigned long long p,unsigned long long length,
                                unsigned long long start,unsigned long long size)
{
    return size>M6_WIFI_CONTROL_BYTES && M6Inside(p,length,start,size) &&
           p-start>=M6_WIFI_CONTROL_BYTES;
}

static inline int M6RunBounds(unsigned long long base,unsigned long long bytes)
{
    return !((base|bytes)&4095) && base>=0x80000000ULL && base<(1ULL<<40) &&
           bytes && bytes<=(1ULL<<40)-base;
}

// Both snapshots are sorted. Check the actual union of the intervals, with
// no gaps, type substitutions, runtime pages or changes of cache policy.
static inline const M6RamRun *M6FindRun(const M6RamRun *runs,unsigned count,
                                        unsigned long long p)
{
    unsigned lo=0, hi=count;
    while (lo<hi) {
        unsigned mid=lo+(hi-lo)/2;
        if (runs[mid].base<=p) lo=mid+1;
        else hi=mid;
    }
    if (!lo || p-runs[lo-1].base>=runs[lo-1].bytes) return 0;
    return runs+lo-1;
}
static inline M6Access M6Cover(const M6Ram *ram,unsigned long long p,
                               unsigned long long length,int write,int isPool)
{
    M6Access result={0,0,0,0,0};
    if (!length || p<0x80000000ULL || p>=(1ULL<<40) || length>(1ULL<<40)-p ||
        !ram->sealed || ram->finalCount>M6_RAM_FINAL || ram->count>M6_RAM_RUNS) {
        result.reason=1; return result;
    }
    const unsigned long long end=p+length;
    while (p<end) {
        const M6RamRun *last=M6FindRun(ram->finalMap,ram->finalCount,p);
        const M6RamRun *run=M6FindRun(ram->runs,ram->count,p);
        result.kind=last ? last->kind : M6Other;
        result.access=run ? run->access : 0;
        if (!last) { result.reason=7; break; }
        if (last->kind!=M6BootData && (isPool || last->kind!=M6LoaderData)) {
            result.reason=8; break;
        }
        if (!run) { result.reason=4; break; }
        if (last->kind!=run->kind) { result.reason=9; break; }
        if (run->access==M6RamProtected) { result.reason=10; break; }
        if (run->access==M6RamUnknown) { result.reason=11; break; }
        if (!(run->access & (write ? M6RamRW : M6RamRW|M6RamRO))) { result.reason=12; break; }
        const unsigned nc=(run->access&M6RamNC)!=0;
        if ((result.pieces && result.nc!=nc) || (isPool && nc)) { result.reason=13; break; }
        result.nc=nc;
        ++result.pieces;
        unsigned long long a=run->base+run->bytes,b=last->base+last->bytes;
        if (a<=p || b<=p) { result.reason=1; break; }
        p=a<b ? a : b;
    }
    return result;
}

static inline int M6ListValid(const M6RamRun *v,unsigned count,int current)
{
    unsigned long long start=0;
    for (unsigned i=0;i<count;++i) {
        if (!M6RunBounds(v[i].base,v[i].bytes) || v[i].base<start) return 0;
        start=v[i].base+v[i].bytes;
        if (current) {
            if (v[i].kind>255 || v[i].access) return 0;
        } else {
            unsigned a=v[i].access;
            if ((v[i].kind!=M6BootData && v[i].kind!=M6LoaderData) ||
                (a!=M6RamRW && a!=M6RamRO && a!=(M6RamRW|M6RamNC) && a!=(M6RamRO|M6RamNC) &&
                 a!=M6RamProtected && a!=M6RamUnknown)) return 0;
        }
    }
    return 1;
}
static inline int M6RamValid(const M6Ram *ram,unsigned long long base,unsigned bytes,
                             unsigned long long kernel,unsigned long long span)
{
    if (ram->magic!=M6_RAM_MAGIC || !ram->count || ram->count>M6_RAM_RUNS ||
        ram->sealed!=1 || !ram->finalCount || ram->finalCount>M6_RAM_FINAL ||
        !bytes || ram->pool!=base || ram->bytes!=bytes || base<0x90000000ULL ||
        base>=0x100000000ULL || base+bytes>0x100000000ULL || !span || kernel<0x100000000ULL ||
        kernel>=(1ULL<<40) || span>(1ULL<<40)-kernel) return 0;
    return M6ListValid(ram->runs,ram->count,0) && M6ListValid(ram->finalMap,ram->finalCount,1) &&
           !M6Cover(ram,base,bytes,1,1).reason;
}

static inline M6Access M6CheckRam(const M6Ram *ram,unsigned long long p,unsigned long long length,
                                  unsigned long long kernel,unsigned long long span,int write)
{
    M6Access fail={1,0,0,0,0};
    if (ram->magic!=M6_RAM_MAGIC || !length || p<0x80000000ULL ||
        p>=(1ULL<<40) || length>(1ULL<<40)-p || !span || kernel<(1ULL<<32) ||
        kernel>=(1ULL<<40) || span>(1ULL<<40)-kernel) return fail;
    if (p<kernel+span && p+length>kernel) { fail.reason=2; return fail; }
    if (p<ram->pool+ram->bytes && p+length>ram->pool) { fail.reason=3; return fail; }
    if (ram->displayBytes && p<(unsigned long long)ram->displayBase+ram->displayBytes &&
        p+length>ram->displayBase) { fail.reason=3; return fail; }
    if (ram->screenBytes && p<(unsigned long long)ram->screenBase+ram->screenBytes &&
        p+length>ram->screenBase) { fail.reason=3; return fail; }
    return M6Cover(ram,p,length,write,0);
}
static inline int M6RamAllows(const M6Ram *ram,unsigned long long p,unsigned long long length,
                              unsigned long long kernel,unsigned long long span)
{
    return !M6CheckRam(ram,p,length,kernel,span,1).reason;
}

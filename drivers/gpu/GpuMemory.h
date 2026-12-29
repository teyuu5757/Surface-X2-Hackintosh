// SPDX-License-Identifier: BSD-2-Clause-Patent
// Adapted from native-gpu/X1EAdrenoGmu.cpp and X1EAdrenoCp.cpp. Dedicated
// MMU-500 only. No system SMMU, bypass domains, identity map or global reset.
#pragma once
#include "GpuBlit.h"

namespace m7 {
enum Space : unsigned { Gfx, Micro };
constexpr unsigned rootPages=165, commandBytes=rasterEnd-sqeBase;
// S1, normal NC, outer shareable, AF, nG. AP[1] controls unprivileged
// access. The GMU fetches instructions from the fixed cache as privileged.
// Two private shadows. Optionally map the platform-owned console as a
// fixed non-executable destination. No task memory or user DMA addresses.
constexpr uint64_t panelXN=3ull<<53;
constexpr unsigned privatePage=0xe03, sharedPage=privatePage|(1u<<6);
// Last 32 KiB of the AQE slot, beyond the pinned 31936 byte image.
// Leave CB0's footprint unchanged. S1 AP[2:1]=11 is read-only at both levels.
constexpr unsigned metalBase=aqeBase+8*page, metalReadOnly=sharedPage|(1u<<7);
// Snapintosh 940eeb9 compat/adreno-coherent.h. Same MAIR1/ISH,
// never grant a new write permission. CB0 only, read-only CPU producer.
constexpr unsigned snoopReadOnly=metalReadOnly|(1u<<8)|(1u<<2);
static_assert((snoopReadOnly&0x3fc)==0x3c4);
// rc14, the native route's borrowed pages (an application's own, an
// IOSurface's): the same write-back, inner-shareable leaf with the write
// permission, as upstream eaa3489 X1EAdrenoService.cpp maps every buffer on
// the X1. On the X2 only the read direction is proven; this one is offered to
// the test tool alone until a device run has shown both.
constexpr unsigned snoopShared=sharedPage|(1u<<8)|(1u<<2);
static_assert((snoopShared&0x3fc)==0x344);
struct Area { Space space; unsigned va, bytes, attributes; };
// Three fixed ring-independent, read-only packages. Each references only
// importVA, its own shaders/indices and one non-front-buffer destination.
constexpr unsigned windowVA=0x10048000, windowStride=8*page, windowSize=7*windowStride+page;
constexpr unsigned layerVA=windowVA+3*windowStride, uniformVA=layerVA+4*windowStride;
static_assert(layerVA==0x10060000 && uniformVA==0x10080000);
static_assert(windowVA>=rasterEnd+page && windowVA+windowSize<sourceVA);
// Program.metal needs more code than a window slot holds. Same protection.
constexpr unsigned programVA=0x10090000, programStride=12*page, programSize=4*programStride;
static_assert(programVA>=windowVA+windowSize+page && programVA+programSize<sourceVA);
// One submission of several draws needs their constants side by side. A lane
// is a private copy of a pinned command block (two pages) and one page of
// constants. Vertex and fragment code stay in the slot. See buildLane().
constexpr unsigned laneVA=0x100d0000, laneStride=3*page, laneSize=maxChain*laneStride;
static_assert(laneStride==laneBytes && laneData==2*page);
static_assert(laneVA>=programVA+programSize+page && laneVA+laneSize<=0x10200000);
constexpr Area areas[]={{Micro,code,codeEnd-code,privatePage},
                        {Micro,dummy,4*page,privatePage},{Micro,debug,7*page,privatePage},
                        {Micro,logBase,8*page,sharedPage},
                        {Gfx,sqeBase,metalBase-sqeBase,sharedPage},
                        {Gfx,metalBase,ring-metalBase,metalReadOnly},
                        {Gfx,ring,rasterEnd-ring,sharedPage},
                        {Gfx,sourceVA,panelBytes,metalReadOnly},
                        {Gfx,resultVA,panelBytes,sharedPage},
                        {Gfx,windowVA,windowSize,metalReadOnly},
                        {Gfx,programVA,programSize,metalReadOnly},
                        {Gfx,laneVA,laneSize,metalReadOnly}};
constexpr unsigned bytesTotal=rootPages*page+codeEnd-code+19*page+commandBytes+2*panelBytes+windowSize+programSize+laneSize;
constexpr unsigned privatePages=(codeEnd-code)/page+11, sharedPages=8+(commandBytes+2*panelBytes+windowSize+programSize+laneSize)/page;
static_assert(privatePages+sharedPages+rootPages==bytesTotal/page);

// CB_FSR[10:9] describes the translation format, even without a fault.
// Unknown bits still stop the experiment. Never report an unqualified FAR.
constexpr unsigned fsrFormat=3u<<9, fsrFaults=0xc00001feu;
// 27.3-0.0.13: more than one, and what an address of a client's own can bring: no page there, an entry not marked as used,
// a write to a page it may only read.
constexpr unsigned fsrMany=1u<<31, fsrClient=1u<<1|1u<<2|1u<<3;
struct FaultRecord {
    unsigned raw=0, syndrome=0, sid=0, hi=0, lo=0, attrs=0, valid=0;
    unsigned error() const {return raw&~fsrFormat;}
};

template<class Pool> struct Tables {
    Pool &pool;
    uint64_t console=0, scan=0;
    static constexpr unsigned extent=512*page, regions=(panelBytes+extent-1)/extent;
    static_assert(!(importVA%extent) && (importVA>>30)==(sourceVA>>30));
    unsigned reserve=0;
    // Behind it, tables of the export window, and tables that can stand in
    // for the ones of sourceVA while a job samples a caller's image.
    static_assert(!(exportVA%extent) && !(sourceVA%extent) && (exportVA>>30)==(sourceVA>>30));
    unsigned links=0;              // the table that holds sourceVA's entries
    uint64_t sourceLinks[regions]{};
    bool imaged=false;
    unsigned used=2, mapped=0, privileged=0, shared=0;
    unsigned cacheAttrs=0, dummyAttrs=0, debugAttrs=0, hfiAttrs=0, ringAttrs=0;
    uint64_t *table(unsigned i) {return reinterpret_cast<uint64_t *>(pool.ptr(i*page));}
    // CB roots stay wired until detach. Cache their addresses once and
    // recheck each one per audit, not for every leaf of every lookup.
    uint64_t roots[rootPages]{};
    // Sorted page numbers for the lifetime of the wired table pool.
    // The source itself is re-enumerated on every import. No descriptor
    // reuse across prepare/complete, even for the same IOSurface.
    uint32_t protectedPages[rootPages]{};
    bool overlapsTable(uint64_t pa,unsigned length) const {
        uint32_t first=uint32_t(pa>>12),end=uint32_t((pa+length)>>12);
        if (first>protectedPages[rootPages-1] || end<=protectedPages[0]) return false;
        unsigned lo=0,hi=rootPages;
        while (lo<hi) {
            unsigned mid=lo+(hi-lo)/2;
            if (protectedPages[mid]<first) lo=mid+1;
            else hi=mid;
        }
        return lo<rootPages && protectedPages[lo]<end;
    }
    uint64_t root(unsigned i) {return roots[i];}
    unsigned *at(unsigned va) {
        unsigned off=rootPages*page;
        for (const auto &a:areas) {
            if (va>=a.va && va-a.va<a.bytes) return static_cast<unsigned *>(pool.ptr(off+(va-a.va)));
            off+=a.bytes;
        }
        return nullptr;
    }
    // Follow only pointers owned by this allocation. A faulting IOVA is
    // never dereferenced and physical addresses never enter the journal.
    uint64_t descriptor(unsigned bank,uint64_t va) {
        if (bank>Micro || va>>32) return 0;
        auto *pt=table(bank);
        for (unsigned shift=30;shift>12;shift-=9) {
            uint64_t entry=pt[(va>>shift)&511];
            if ((entry&3)!=3) return 0;
            unsigned k=2;
            while (k<used && (root(k)|3)!=entry) k++;
            if (k==used) return 0;
            pt=table(k);
        }
        return pt[(va>>12)&511];
    }
    unsigned attrs(unsigned bank,uint64_t va) {return descriptor(bank,va)&4095;}
    bool verify() {
        unsigned off=rootPages*page;
        for (unsigned i=0;i<rootPages;i++) if (root(i)!=pool.phys(i*page)) return false;
        privileged=shared=0;
        for (const auto &a:areas) {
            for (unsigned j=0;j<a.bytes;j+=page,off+=page) {
                if (imaged && a.va==sourceVA) {++shared;continue;}
                const auto leaf=descriptor(a.space,a.va+j);
                if (leaf!=(pool.phys(off)|a.attributes)) return false;
                if (leaf&(1u<<6)) ++shared;
                else ++privileged;
            }
        }
        if (console) {
            if (descriptor(Gfx,panelVA-page) || descriptor(Gfx,panelVA+panelBytes)) return false;
            for (unsigned j=0;j<panelBytes;j+=page) {
                if (descriptor(Gfx,panelVA+j)!=((console+j)|panelXN|sharedPage) ||
                    descriptor(Micro,panelVA+j)) return false;
            }
        }
        for (unsigned i=0;scan && i<2;i++) {
            const unsigned start=flipVA+i*flipStep;
            if (descriptor(Gfx,start-page) || descriptor(Gfx,start+panelBytes)) return false;
            for (unsigned j=0;j<panelBytes;j+=page)
                if (descriptor(Gfx,start+j)!=((scan+i*panelBytes+j)|panelXN|sharedPage) ||
                    descriptor(Micro,start+j)) return false;
        }
        cacheAttrs=attrs(Micro,code); dummyAttrs=attrs(Micro,dummy);
        debugAttrs=attrs(Micro,debug); hfiAttrs=attrs(Micro,hfi);
        ringAttrs=attrs(Gfx,ring);
        return privileged==privatePages && shared==sharedPages &&
               cacheAttrs==privatePage && dummyAttrs==privatePage && debugAttrs==privatePage &&
               hfiAttrs==sharedPage && ringAttrs==sharedPage &&
               !descriptor(Gfx,code) && !descriptor(Micro,ring) &&
               !descriptor(Gfx,sourceVA-page) && !descriptor(Gfx,sourceVA+panelBytes) &&
               !descriptor(Gfx,resultVA-page) && !descriptor(Gfx,resultVA+panelBytes) &&
               !descriptor(Micro,code-page) && !descriptor(Micro,codeEnd);
    }
    bool build(uint64_t display=0,uint64_t slots=0) {
        // The physical console range was checked by the display provider.
        // Reject a truncated, misaligned or aliased DMA target before binding.
        if (display && ((display&4095) || display<0x40000000 || display>(1ull<<36)-panelBytes)) return false;
        if (slots && (!display || (slots&4095) || slots<0x90000000 ||
            slots>0x100000000ULL-2*panelBytes ||
            (slots<display+panelBytes && slots+2*panelBytes>display))) return false;
        console=display;scan=slots;
        if (!pool.allocate(bytesTotal)) return false;
        memset(pool.ptr(0),0,bytesTotal);
        for (unsigned i=0;i<rootPages;i++) {
            uint64_t addr=roots[i]=pool.phys(i*page);
            if (!addr || addr>=1ull<<36 || (addr&4095) ||
                (console && addr>=console && addr-console<panelBytes) ||
                (scan && addr>=scan && addr-scan<2*panelBytes)) return false;
            const auto key=uint32_t(addr>>12);
            unsigned pos=i;
            while (pos && protectedPages[pos-1]>key) {
                protectedPages[pos]=protectedPages[pos-1];--pos;
            }
            if (pos && protectedPages[pos-1]==key) return false;
            protectedPages[pos]=key;
        }
        unsigned off=rootPages*page;
        constexpr unsigned count=sizeof(areas)/sizeof(areas[0]);
        for (unsigned i=0;i<count+unsigned(!!console)+(scan ? 2:0);i++) {
            bool panel=i>=count;
            unsigned slot=i>count ? i-count-1:0;
            Area a=panel ? Area{Gfx,i==count ? panelVA:flipVA+slot*flipStep,panelBytes,sharedPage}:areas[i];
            for (unsigned j=0;j<a.bytes;j+=page) {
                uint64_t addr=panel ? (i==count ? console:scan+slot*panelBytes)+j:pool.phys(off);
                if (!panel) {
                    if (console && addr>=console && addr-console<panelBytes) return false;
                    if (scan && addr>=scan && addr-scan<2*panelBytes) return false;
                    off+=page;
                }
                if (!addr || (addr&4095) || addr>=1ull<<36) return false;
                if (overlapsTable(addr,page)) return false;
                unsigned va=a.va+j;
                auto *pt=table(a.space);
                for (unsigned shift=30;shift>12;shift-=9) {
                    auto &entry=pt[(va>>shift)&511];
                    if (!entry) {
                        if (used==rootPages) return false;
                        entry=root(used++)|3;
                    }
                    unsigned k=2;
                    while (k<used && (root(k)|3)!=entry) k++;
                    if (k==used) return false;
                    pt=table(k);
                }
                auto &leaf=pt[(va>>12)&511];
                if (leaf) return false;
                leaf=addr|a.attributes|(panel ? panelXN:0);
                mapped++;
            }
        }
        // Pre-install empty L3 tables before CB0 is enabled. GMU cannot
        // see these leaves. Do not include transient pages in the pool count.
        if (console) {
            auto link=table(Gfx)[importVA>>30];
            unsigned k=2;
            while (k<used && (root(k)|3)!=link) ++k;
            if (k==used || used+LayerWindows*regions>rootPages) return false;
            reserve=used;links=k;
            for (unsigned i=0;i<LayerWindows*regions;i++,used++) {
                const unsigned va=windowBase(i/regions);
                if (!va) continue; // of the image window, linked for its job
                auto &entry=table(k)[((va>>21)+i%regions)&511];
                if (entry) return false;
                entry=root(used)|3;
            }
            for (unsigned i=0;i<regions;i++) if (!(sourceLinks[i]=table(k)[((sourceVA>>21)+i)&511])) return false;
        }
        return off==bytesTotal && verify();
    }
    void *leaves() {return table(reserve);}
    void clearSource() {if (reserve) memset(leaves(),0,regions*page);}
    // One caller's image, for one job. The import window is also the display's.
    void *leaves(unsigned window) {return table(reserve+window*regions);}
    void clearWindow(unsigned window) {if (reserve) memset(leaves(window),0,regions*page);}
    unsigned mapWindow(unsigned window,const FrameSource &s,unsigned bytes) {
        // OFFSET counts from the start of the image, and so of the window.
        if (window>=LayerWindows || !bytes || bytes>panelBytes || s.offset>panelBytes-bytes || (bytes&(page-1))) return 1;
        const auto how=window==ExportWindow ? sharedPage:snoopReadOnly;
        if (unsigned why=map(reserve+window*regions,s,bytes,how,nullptr,unsigned(s.offset/page))) return why;
        const unsigned va=windowBase(window);
        if (!va) return 0;
        return descriptor(Micro,va) || descriptor(Gfx,va-page) || descriptor(Gfx,va+panelBytes) ||
            descriptor(Gfx,va+unsigned(s.offset))!=table(reserve+window*regions)[s.offset/page] ? 4:0;
    }
    // Entries of sourceVA: none, its own tables, or those of an image. The
    // caller cleans and synchronizes between two of these.
    void *linkSource(bool any,bool image) {
        for (unsigned i=0;i<regions;i++)
            table(links)[((sourceVA>>21)+i)&511]=!any ? 0:image ? root(reserve+ImageWindow*regions+i)|3:sourceLinks[i];
        imaged=!any || image;
        return table(links);
    }
    // Two unpublished draws use the same immutable desktop IB. Only
    // its source changes. The input belongs to the wired calibration pool.
    // Alternate pages, then swap classes to control for draw order/eviction.
    static bool witnessWB(unsigned pageIndex,unsigned round) {return (pageIndex^round)&1;}
    bool witnessPages(unsigned round) {
        if (!reserve || round>1 || !verify()) return false;
        auto *pt=table(reserve);
        for (unsigned j=0;j<panelBytes/page;j++) {
            auto leaf=descriptor(Gfx,sourceVA+j*page);
            if (pt[j] || (leaf&4095)!=metalReadOnly) return false;
            pt[j]=(leaf&~4095ull)|panelXN|(witnessWB(j,round) ? snoopReadOnly:metalReadOnly);
        }
        return !descriptor(Gfx,importVA-page) && !descriptor(Gfx,importVA+panelBytes);
    }
    unsigned map(unsigned first,const FrameSource &s,unsigned bytes,unsigned how,unsigned *segments,unsigned skip=0) {
        if (!console || !reserve || !s.memory || !s.segment || (s.offset&(page-1)) ||
            s.offset>~uint64_t(0)-bytes) return 1;
        auto *pt=table(first);
        for (unsigned j=0;j<panelBytes;j+=page) if (pt[j/page]) return 2;
        // Only XNU RAM above 4 GiB. No MMIO, EFI or console pages.
        for (unsigned n=0;n<bytes;) {
            unsigned len=0;
            auto pa=s.segment(s.memory,s.offset+n,len);
            if (len>bytes-n) len=bytes-n;
            if (!len || ((len|pa)&(page-1)) || pa<(1ull<<32) || pa>(1ull<<36)-len ||
                (pa<console+panelBytes && pa+len>console)) return 3;
            if (overlapsTable(pa,len)) return 3;
            if (segments) ++*segments;
            for (unsigned j=0;j<len;j+=page) pt[skip+(n+j)/page]=(pa+j)|panelXN|how;
            n+=len;
        }
        return 0;
    }
    unsigned mapSource(const FrameSource &s,unsigned *segments=nullptr,bool coherent=false) {
        auto *pt=table(reserve);
        if (unsigned why=map(reserve,s,panelBytes,coherent ? snoopReadOnly:metalReadOnly,segments)) return why;
        if (descriptor(Micro,importVA) || descriptor(Gfx,importVA-page) ||
            descriptor(Gfx,importVA+panelBytes) || descriptor(Gfx,importVA)!=pt[0] ||
            descriptor(Gfx,importVA+panelBytes-page)!=pt[panelBytes/page-1]) return 4;
        return 0;
    }
};

// Register offsets below are bytes, relative to the private GPU MMU.
template<class IO> struct Domain {
    IO &io;
    unsigned id0=0,id1=0,id2=0,cr=0,cb=0,slots[3]{}, prior[3][2]{};
    unsigned fail=0, banks=0, live=0;
    unsigned routesBack=0, banksBack=0, synced=0;
    unsigned index=0, matchWord=0, routeWord=0, control=0;
    static constexpr unsigned regs[]={0,0x10,0x20,0x24,0x28,0x2c,0x30,0x38,0x3c};
    unsigned saved[2][12]{};
    static unsigned sid(unsigned i) {return i==2 ? 5:i;}
    unsigned read(unsigned o) {return io.mmu(o);}
    void put(unsigned o,unsigned v) {io.mmu(o,v);}
    template<class Memory> bool capture(unsigned bank,Memory &mem,FaultRecord &f) {
        if (f.error()) return false; // first fault is sticky for the whole trial
        unsigned base=cb+bank*page;
        f.raw=read(base+0x58);
        if (!f.error()) return false;
        if (!(f.raw&0x1fe) || (f.raw&~(fsrFaults|fsrFormat))) return true;
        // Read the aligned FAR before reset, while the context is still live.
        // Recheck the syndrome and status to avoid pairing unrelated samples.
        uint64_t va=io.mmuFar(base+0x60);
        f.syndrome=read(base+0x68);
        unsigned stream=read(0x1400+bank*4);
        // Another fault behind the first sets one bit and leaves the rest as it is.
        if (va==~uint64_t(0) || stream==~0u || f.syndrome==~0u ||
            va!=io.mmuFar(base+0x60) || f.syndrome!=read(base+0x68) ||
            (f.raw^read(base+0x58))&~fsrMany) return true;
        f.hi=unsigned(va>>32); f.lo=unsigned(va); f.sid=stream&65535;
        f.attrs=mem.attrs(bank,va);
        f.valid=1;
        return true;
    }
    // The fault is noted: the next one is recorded again (a bit is cleared by writing it).
    void forget(unsigned bank,FaultRecord &f) {
        put(cb+bank*page+0x58,(f.raw&fsrFaults)|fsrMany);
        f=FaultRecord{};
    }
    bool survey() {
        cr=read(0); id0=read(0x20); id1=read(0x24); id2=read(0x28);
        unsigned groups=id0&255, count=id1&255;
        // 4K SMMU pages, stage 1, stream matching, 4K translation granule,
        // no extended stream-ID encoding or active global fault.
        if (!(id0&(1u<<30)) || !(id0&(1u<<27)) || !(id2&(1u<<12)) ||
            (cr&((1u<<3)|1)) || (id1>>31) || (id1&0xff0000) ||
            (id2>>4&15)<1 || (id2>>4&15)>5 || groups<3 || groups>128 || count<2 ||
            read(0x48)) {fail=1;return false;}
        cb=page<<(1+((id1>>28)&7));
        if (cb<8192 || cb>0x20000 || count>cb/page) {fail=2;return false;}
        unsigned free=0;
        for (unsigned i=0;i<groups;i++) {
            unsigned match=read(0x800+i*4), route=read(0xc00+i*4);
            if (match>>31) {
                index=i; matchWord=match; routeWord=route;
                for (unsigned k=0;k<3;k++)
                    if (((match^sid(k))&0x7fff&~(match>>16))==0) {fail=3;return false;}
                if (((route>>16)&3)==0 && (route&255)<2) {fail=4;return false;}
            } else if (free<3) {
                slots[free]=4*i; prior[free][0]=match; prior[free][1]=route; ++free;
            }
        }
        if (free!=3) {fail=5;return false;}
        for (unsigned i=0;i<2;i++) {
            unsigned base=cb+i*page;
            control=read(base);
            if ((control&1) || (read(base+0x58)&~fsrFormat)) {index=i;fail=6;return false;}
            for (unsigned j=0;j<9;j++) saved[i][j]=read(base+regs[j]);
            saved[i][10]=read(0x1000+4*i);
            saved[i][11]=read(0x1800+4*i);
        }
        return true;
    }
    bool sync(unsigned base) {
        put(base+0x610,1+(base-cb)/page); // invalidate only this test ASID
        put(base+0x7f0,~0u);
        // rc22: the GPU may be at work, and this ends after the accesses it
        // has begun. Linux's arm-smmu gives it a second.
        for (unsigned i=0;i<200000;i++) {
            if (!(read(base+0x7f4)&1)) return true;
            io.delay(1);
        }
        return false;
    }
    template<class Memory> bool bind(Memory &m) {
        if (!survey()) return false;
        for (unsigned i=0;i<2;i++) {
            unsigned base=cb+i*page, asid=i+1;
            uint64_t pa=m.root(i);
            banks++;
            put(base,0);
            put(0x1000+4*i,0x1f300);
            put(0x1800+4*i,1);
            put(base+0x10,0x38000|((id2>>4)&15));
            // rc23: 39 bits for the GPU (T0SZ 25), as upstream eaa3489 X1EAdrenoCp.cpp
            // has them, for the applications above 4 GiB. The walk begins at the
            // same table: until rc22 (32 bits) only its first four entries counted.
            // The upstream bus of this SMMU takes 49 (IDR2.UBS 5). The GMU keeps 32.
            put(base+0x30,i==Gfx ? 0x80802019:0x80802020);
            put(base+0x20,unsigned(pa)); put(base+0x24,unsigned(pa>>32)|(asid<<16));
            put(base+0x28,0); put(base+0x2c,asid<<16);
            put(base+0x38,0xff44); put(base+0x3c,0);
            if (!sync(base)) {fail=7;return false;}
            // Record faults, no interrupt delivery. 27.3-0.0.13: for the GPU also bit 8 (HUPCF), what comes behind a fault is
            // done as if there had been none, as Linux's arm-smmu-qcom has it "to keep the GPU from hanging" and upstream eaa3489
            // X1EAdrenoCp.cpp (0x1167). Without it 27.3-0.0.12 lost every access behind one wrong read of an application's, and
            // the CP took the zeros it got for instructions.
            const unsigned on=i==Gfx ? 0x1127:0x1027;
            put(base,on);
            if (!(read(base)&1) || read(base+0x20)!=unsigned(pa) ||
                read(base+0x24)!=(unsigned(pa>>32)|(asid<<16)) ||
                (read(0x1000+4*i)&0x30000)!=0x10000 || !(read(0x1800+4*i)&1)) {
                fail=8;return false;
            }
        }
        for (unsigned i=0;i<3;i++) {
            unsigned off=slots[i], stream=0x80000000|sid(i), bank=i==2;
            if (read(0x800+off)!=prior[i][0] || read(0xc00+off)!=prior[i][1]) {fail=9;return false;}
            live++;
            put(0xc00+off,bank);
            if ((read(0xc00+off)&0x300ff)!=bank) {fail=10;return false;}
            put(0x800+off,stream);
            if (read(0x800+off)!=stream) {fail=11;return false;}
        }
        return true;
    }
    bool restore() {
        bool ok=true;
        while (live) {
            unsigned i=--live,o=slots[i];
            put(0x800+o,prior[i][0]);
            if (read(0x800+o)!=prior[i][0]) {ok=false;continue;}
            put(0xc00+o,prior[i][1]);
            if (read(0xc00+o)==prior[i][1]) routesBack|=1u<<i;
            else ok=false;
        }
        // A live stream must never be pointed at a partially restored bank.
        if (!ok) return false;
        while (banks) {
            unsigned i=--banks,base=cb+i*page;
            put(base,0);
            if ((read(base)&1) || !sync(base)) {ok=false;continue;}
            synced|=1u<<i;
            for (unsigned j=1;j<9;j++) put(base+regs[j],saved[i][j]);
            put(0x1800+4*i,saved[i][11]);
            put(0x1000+4*i,saved[i][10]);
            put(base,saved[i][0]);
            bool matches=read(0x1800+4*i)==saved[i][11] && read(0x1000+4*i)==saved[i][10];
            for (unsigned j=0;j<9;j++) matches &= read(base+regs[j])==saved[i][j];
            if (matches) banksBack|=1u<<i;
            else ok=false;
        }
        return ok;
    }
};
} // namespace m7

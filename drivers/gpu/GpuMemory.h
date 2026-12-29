// SPDX-License-Identifier: BSD-2-Clause-Patent
// Adapted from native-gpu/X1EAdrenoGmu.cpp and X1EAdrenoCp.cpp. Dedicated
// MMU-500 only. No system SMMU, bypass domains, identity map or global reset.
#pragma once
#include "GpuProtocol.h"

namespace m7 {
enum Space : unsigned { Gfx, Micro };
// S1, normal NC, outer shareable, AF, nG. AP[1] controls unprivileged
// access. The GMU fetches instructions from the fixed cache as privileged.
constexpr unsigned privatePage=0xe03, sharedPage=privatePage|(1u<<6);
struct Area { Space space; unsigned va, bytes, attributes; };
// What the GMU's firmware needs, and 12 pages for the GPU's own bank: it has a table of its own until the core of turnip/ puts
// its own there, which is before the GPU runs. Until 27.3-0.0.23 the old routes' programs and two pictures of the size of the
// screen were here too, 45 MiB.
constexpr Area areas[]={{Micro,code,codeEnd-code,privatePage},
                        {Micro,dummy,4*page,privatePage},{Micro,debug,7*page,privatePage},
                        {Micro,logBase,8*page,sharedPage},
                        {Gfx,ring,12*page,sharedPage}};
constexpr unsigned rootPages=11;                    // the two roots, and a table for each part of the addresses above
constexpr unsigned privatePages=(codeEnd-code)/page+11, sharedPages=8+12;
constexpr unsigned bytesTotal=(rootPages+privatePages+sharedPages)*page;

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
    unsigned used=2, mapped=0, privileged=0, shared=0;
    unsigned cacheAttrs=0, dummyAttrs=0, debugAttrs=0, hfiAttrs=0, ringAttrs=0;
    uint64_t *table(unsigned i) {return reinterpret_cast<uint64_t *>(pool.ptr(i*page));}
    // CB roots stay wired until detach. Cache their addresses once and
    // recheck each one per audit, not for every leaf of every lookup.
    uint64_t roots[rootPages]{};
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
                const auto leaf=descriptor(a.space,a.va+j);
                if (leaf!=(pool.phys(off)|a.attributes)) return false;
                if (leaf&(1u<<6)) ++shared;
                else ++privileged;
            }
        }
        cacheAttrs=attrs(Micro,code); dummyAttrs=attrs(Micro,dummy);
        debugAttrs=attrs(Micro,debug); hfiAttrs=attrs(Micro,hfi);
        ringAttrs=attrs(Gfx,ring);
        return privileged==privatePages && shared==sharedPages &&
               cacheAttrs==privatePage && dummyAttrs==privatePage && debugAttrs==privatePage &&
               hfiAttrs==sharedPage && ringAttrs==sharedPage &&
               !descriptor(Gfx,code) && !descriptor(Micro,ring) &&
               !descriptor(Gfx,ring-page) && !descriptor(Gfx,ring+12*page) &&
               !descriptor(Micro,code-page) && !descriptor(Micro,codeEnd);
    }
    bool build() {
        if (!pool.allocate(bytesTotal)) return false;
        memset(pool.ptr(0),0,bytesTotal);
        for (unsigned i=0;i<rootPages;i++) {
            const uint64_t addr=roots[i]=pool.phys(i*page);
            if (!addr || addr>=1ull<<36 || (addr&4095)) return false;
        }
        unsigned off=rootPages*page;
        for (const auto &a:areas) for (unsigned j=0;j<a.bytes;j+=page,off+=page) {
            const uint64_t addr=pool.phys(off);
            if (!addr || (addr&4095) || addr>=1ull<<36) return false;
            const unsigned va=a.va+j;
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
            leaf=addr|a.attributes;
            mapped++;
        }
        return off==bytesTotal && used==rootPages && verify();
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

// SPDX-License-Identifier: BSD-2-Clause-Patent
// APPS MMU-500. Read-only survey adapted from Guoguang eaa3489
// XnuDisplay::probeDisplaySmmuReadOnly, with the measured Surface M5
// aperture, 186 SMRs and masked match rule. USB and firmware own the MMU.
#pragma once
#include "../usb/SurfaceUSB.h"
#include "../gpu/MetalBridge.h"
#include "../../platform/handoff/WifiRam.h"
#include "../../platform/smmu/WifiStage2.h"

namespace m7 {
template<class IO> struct DisplayDomain {
    IO &io;
    struct Route {
        unsigned slot=0,smr=0,s2cr=0,kind=0,bank=0,cbar=0,cba2r=0;
        unsigned ctl=0,tcr=0,tcr2=0,lo=0,hi=0;
        // CBAR[15:8] selects a second context. CBAR[7:0] is the VMID.
        unsigned next=0,attr=0,fmt=0,ctrl=0,config=0,low=0,high=0;
        bool nested() const {return ((cbar>>16)&3)==3;}
    } r[2]{};
    static constexpr unsigned control=0x00250406, groups=186;
    static constexpr uint64_t paMask=0xfffffff000ULL;
    unsigned rd(unsigned off) {return io.readMMU(off);}
    static unsigned cb(unsigned b) {return 0x80000+b*4096;}
    bool valid=false;
    bool same(const Route &a) {
        if (rd(0x800+4*a.slot)!=a.smr || rd(0xc00+4*a.slot)!=a.s2cr) return false;
        if (a.kind==1) return true;
        if (a.nested()) {
            const unsigned h=cb(a.next);
            if (rd(0x1000+4*a.next)!=a.attr || rd(0x1800+4*a.next)!=a.fmt ||
                rd(h)!=a.ctrl || (rd(h+0x58)&~0x600u) ||
                ((a.ctrl&1) && (rd(h+0x30)!=a.config || rd(h+0x20)!=a.low || rd(h+0x24)!=a.high)))
                return false;
        }
        const unsigned k=cb(a.bank);
        return a.kind && rd(0x1000+4*a.bank)==a.cbar && rd(0x1800+4*a.bank)==a.cba2r &&
            rd(k)==a.ctl && !(rd(k+0x58)&~0x600u) &&
            (!(a.ctl&1) || (rd(k+0x30)==a.tcr && rd(k+0x10)==a.tcr2 &&
                           rd(k+0x20)==a.lo && rd(k+0x24)==a.hi));
    }
    bool live() {
        return valid && rd(0)==control && same(r[0]) && same(r[1]);
    }
    // Arm IHI 0062D.c §§10.2,17.3. Convert the MMU-500 register
    // format to the M6 long-descriptor walker, never to a v3 STE.
    unsigned link(Route &a, DisplayPath &e, M6Stage2 &s2) {
        e.second=a.next=(a.cbar>>8)&255;
        if (a.next==a.bank || a.next>=111) return 15;
        e.attr=a.attr=rd(0x1000+4*a.next);
        e.fmt=a.fmt=rd(0x1800+4*a.next);
        if ((a.attr&0x300ff)!=(a.cbar&255) || a.fmt==~0u || (a.fmt&2)) return 16;
        unsigned k=cb(a.next);
        e.ctrl=a.ctrl=rd(k); e.fault=rd(k+0x58);
        if (a.ctrl==~0u || (e.fault&~0x600u)) return 17;
        if (!(a.ctrl&1)) return 0;
        e.config=a.config=rd(k+0x30);
        a.low=rd(k+0x20);a.high=rd(k+0x24);
        if ((a.ctrl&16) || (a.high&~255u)) return 18;
        unsigned tg=(a.config>>14)&3, sl=(a.config>>6)&3;
        unsigned ipa=0,ps=2;
        if (a.fmt&1) {
            unsigned t=a.config&63;
            ps=(a.config>>16)&7;
            if (t<24 || t>32 || ps>2 || tg==3 || sl==3 || tg==1) return 19;
            ipa=64-t;
        } else {
            // AArch32 LPAE encodes T0SZ as a signed four-bit offset.
            unsigned t=a.config&15;
            if (tg || sl>1 || (t && t<8) || !(a.config>>31)) return 19;
            ipa=t ? 48-t:32;
        }
        s2.shift=tg==2 ? 14:12;
        s2.first=(tg ? 3:2)-sl;
        s2.bits=s2.shift-3;
        unsigned top=s2.shift+s2.bits*(3-s2.first);
        if (ipa<=top || ipa>top+s2.bits+4) return 20;
        s2.rootBytes=8u<<(ipa-top);
        s2.output=32+4*ps;
        s2.root=(uint64_t(a.high)<<32)|a.low;
        s2.bound=1ULL<<ipa;
        return s2.tableRange(s2.root,s2.rootBytes) ? 0:21;
    }
    // A first-stage table address is itself an IPA. Translate it before
    // asking ProbeMemory for a read-only view. Neither stage may grant
    // access to a page outside the immutable EFI handoff.
    struct Walk {
        IO &io;
        M6Stage2 s{};
        M6Stage2::Cache cache{};
        DisplayPath &e;
        const volatile uint64_t *view(uint64_t pa,unsigned n,unsigned level) {
            return io.view(pa,n,4+level);
        }
        unsigned translate(uint64_t in,uint64_t &out,uint64_t &span) {
            if (!s.bound) {out=in;return 0;}
            M6Stage2::Span next{};
            unsigned err=s.lookup(*this,cache,in,next,true);
            e.depth=s.level;e.why=err;e.denied=s.denied;
            if (err) return 22;
            ++e.walked;
            if (next.length<span) span=next.length;
            out=next.pa;
            return 0;
        }
    };
    unsigned identity(Route &a,DisplayPath &e,unsigned gop,unsigned base,unsigned size) {
        Walk w{io,{},{},e};
        w.s.physical=base;w.s.bytes=size;w.s.st=gop;w.s.stBytes=panelBytes;
        if (a.nested()) {
            unsigned error=link(a,e,w.s);
            if (error) return error;
        }
        const bool enabled=(a.ctl&1)!=0;
        unsigned t0=a.tcr&63;
        if (enabled && (!(a.cba2r&1) || (a.ctl&0x10) || (a.tcr&0xc080) || t0<24 || t0>32 ||
            (a.hi&0xff00) || (a.lo&4095) || (a.tcr2&7)>2)) return 8;
        const unsigned first=t0<25 ? 0:1;
        const uint64_t root=(uint64_t(a.hi&255)<<32)|a.lo;
        uint64_t cached[4]{};
        const volatile uint64_t *tables[4]{};
        unsigned maps=0;
        for (unsigned window=0;window<2;window++) {
            uint64_t v=window ? base:gop;
            const uint64_t end=v+(window ? size:panelBytes);
            while (v<end) {
                uint64_t table=root,ipa=v,span=end-v;
                if (enabled) for (unsigned l=first;l<=3;l++) {
                    uint64_t pa=0,length=4096;
                    if (w.translate(table,pa,length)) return 22;
                    if (length<4096 || pa<0x80000000ULL || pa>paMask || (pa&4095) ||
                        M6Stage2::intersect(pa,4096,base,size) ||
                        M6Stage2::intersect(pa,4096,gop,panelBytes)) return 9;
                    for (unsigned n=first;n<l;n++) if (cached[n]==pa) return 9;
                    if (cached[l]!=pa) {
                        if (++maps>128) return 10;
                        tables[l]=io.view(pa,4096,l);
                        if (!tables[l]) return 11;
                        cached[l]=pa;
                    }
                    unsigned shift=12+9*(3-l);
                    uint64_t p=tables[l][(v>>shift)&511];
                    if (!(p&1) || (p&0x000fff0000000000ULL)) return 12;
                    if (l<3 && (p&2)) {table=p&paMask;continue;}
                    if (!l || (l==3 && !(p&2)) || !(p&1024)) return 13;
                    uint64_t mask=(1ULL<<shift)-1;
                    if (p&paMask&mask) return 14;
                    ipa=(p&paMask)|(v&mask);
                    if (span>mask+1-(v&mask)) span=mask+1-(v&mask);
                    ++e.leaves;
                    break;
                }
                uint64_t pa=0;
                if (w.translate(ipa,pa,span)) return 22;
                if (pa!=v || !span) return 14;
                v+=span;e.bytes+=unsigned(span);
            }
        }
        return 0;
    }
    unsigned one(unsigned i,DisplayPath &e,unsigned gop,unsigned base,unsigned size) {
        Route &a=r[i];
        a={}; e={};
        unsigned sid=0x1de0+2*i;
        for (unsigned j=0;j<groups;j++) {
            unsigned s=rd(0x800+4*j);
            if (m5_smr(sid,s)) {++e.hits;a.slot=j;a.smr=s;}
        }
        if (e.hits!=1) return 2;
        e.slot=a.slot;e.smr=a.smr;
        e.route=a.s2cr=rd(0xc00+4*a.slot);
        unsigned type=(a.s2cr>>16)&3;
        if (type==1) {a.kind=1;return 0;}
        a.bank=a.s2cr&255;
        if (type || a.bank>=111) return 3;
        e.cbar=a.cbar=rd(0x1000+4*a.bank);
        e.cba2r=a.cba2r=rd(0x1800+4*a.bank);
        if ((((a.cbar>>16)&3)!=1 && !a.nested()) || a.cba2r==~0u || (a.cba2r&2)) return 4;
        const unsigned k=cb(a.bank);
        e.ctl=a.ctl=rd(k);
        e.fsr=rd(k+0x58);
        if (a.ctl==~0u || (e.fsr&~0x600u)) return 5;
        if (!(a.ctl&1) && !a.nested()) {a.kind=2;return 0;}
        a.tcr=rd(k+0x30);a.tcr2=rd(k+0x10);
        a.lo=rd(k+0x20);a.hi=rd(k+0x24);
        e.upstream=a.tcr;
        unsigned error=identity(a,e,gop,base,size);
        if (!error) a.kind=a.nested() ? 4:3;
        return error;
    }
    unsigned inspect(DisplayLink &d,unsigned gop,unsigned base,unsigned size) {
        valid=false;
        d.sids=d.walk=0;
        d.control=rd(0);d.id0=rd(0x20);d.id1=rd(0x24);d.id2=rd(0x28);
        if (d.control!=control || d.id0!=0x7c017eba || d.id1!=0x6000006f || d.id2!=0x5222) return 6;
        for (unsigned i=0;i<2;i++) {
            auto &e=d.paths[i];
            e.error=one(i,e,gop,base,size);
            d.sids|=r[i].kind<<(4*i);
            d.walk|=e.error<<(8*i);
        }
        if (d.walk) return d.paths[0].error ? 8:9;
        valid=true;
        if (!live()) {valid=false;return 7;}
        return 0;
    }
};
} // namespace m7

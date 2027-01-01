// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// PCIe capability and Arm IHI 0070 event observations for the one verified
// Surface PCI4 link. All public results are counts, categories or masks.
#pragma once
#include "MhiPort.h"

struct M6Trace {
    // Bring up forwarding on this dedicated PCIe bridge only after the
    // endpoint has been stopped and the private stream read back. No DBI
    // aperture, no status-half write, no changes to other command bits.
    struct Forward {
        unsigned prior=0,current=0,action=0,undo=0;
        bool changed=false;
        template<class Io> bool enable(Io &io,bool isolated) {
            prior=current=io.r32(4)&65535;
            if (prior==65535 || (prior&2)==0) { action=3; return false; }
            if (prior&4) { action=1; return true; }
            if (!isolated || io.r32(0)!=0x012017cb || (io.r32(8)>>16)!=0x0604 ||
                ((io.r32(12)>>16)&127)!=1 || (io.r32(0x18)&0xffffff)!=0x10100 ||
                ((io.r32(0x70)>>20)&15)!=4 || (io.r32(4)&65535)!=prior) {
                action=3;
                return false;
            }
            changed=true;
            io.writeCommand(prior|4);
            current=io.r32(4)&65535;
            action=current==(prior|4) ? 2 : 4;
            return action==2;
        }
        template<class Io> bool restore(Io &io) {
            if (!changed) return true;
            undo=2;
            if (io.r32(0)!=0x012017cb || (io.r32(0x18)&0xffffff)!=0x10100) return false;
            const unsigned value=io.r32(4)&65535;
            if (value==(prior|4)) io.writeCommand(prior);
            if ((io.r32(4)&65535)!=prior) return false;
            changed=false;
            undo=1;
            return true;
        }
    } forward{};
    // Zero means unknown. Never expose a PCIe header, requester address or
    // another client's SMMU record to IOKit.
    static unsigned region(uint64_t a,uint64_t image,uint64_t msi) {
        if (image && a>=image && a-image<524288) return a-image<4096 ? 1 : 2;
        if (msi && a>=msi && a-msi<4096) return 3;
        return 4;
    }

    struct Caps {
        unsigned aer=0,ras=0,l1=0;
        bool virtualFunctions=false;
        template<class Io> bool discover(const Io &io) {
            aer=ras=l1=0;
            virtualFunctions=false;
            unsigned p=0x100;
            for (unsigned n=0;p && n<128;++n) {
                if ((p&3) || p<0x100 || p>0xffc) return false;
                const unsigned h=io.r32(p);
                if (!h) return true;
                if (h==~0u || !(h&0xf0000)) return false;
                const unsigned id=h&0xffff,next=h>>20;
                if (next && (next<=p || (next&3))) return false;
                const unsigned span=(next ? next : 4096)-p;
                if (id==16) virtualFunctions=true;
                if (id==1 && span>=0x2c && ((h>>16)&15)<=2) {
                    if (aer) return false;
                    aer=p;
                }
                if (id==0x1e && span>=16 && ((h>>16)&15)==1) l1=p;
                if (id==11 && span>=16 && ((h>>16)&15)==1) {
                    const unsigned v=io.r32(p+4);
                    if ((v&0xfffff)==0x40002 && (v>>20)>=16 && (v>>20)<=span) {
                        if (ras) return false;
                        ras=p;
                    }
                }
                p=next;
            }
            return !p;
        }
    };

    // Synopsys RAS DES VSEC 2 rev 4 only. Use group 7 per-event selects,
    // never global enable/clear. Don't displace an enabled measurement.
    struct Traffic {
        unsigned at=0,saved=0,armed=0,valid=0,start[3]{},delta[3]{};
        static unsigned select(bool root,unsigned i) {
            // Request, completion with data, completion without data.
            return (0x700u+(i==0 ? (root?12:1) : (root?8-i:19-i)))<<16;
        }
        template<class Io> void end(Io &io,bool root,bool measure) {
            if (!at) return;
            for (unsigned i=0;i<3;++i) {
                if (!(armed&(1u<<i))) continue;
                const unsigned sel=select(root,i);
                io.w32(at+8,sel);
                const unsigned ctl=io.r32(at+8);
                const unsigned value=io.r32(at+12);
                io.w32(at+8,sel|4u);
                const unsigned stopped=io.r32(at+8);
                if (measure && (ctl&0xfff0f80)==(sel|128) &&
                    (stopped&0xfff0f80)==sel && value!=~0u && value>=start[i]) {
                    valid|=1u<<i;
                    delta[i]=value-start[i];
                }
            }
            io.w32(at+8,saved);
            armed=at=0;
        }
        template<class Io> void begin(Io &io,unsigned offset,bool root) {
            if (!offset || at) return;
            const unsigned ctl=io.r32(offset+8);
            if (ctl&~0x0fff0f00u) return;
            saved=ctl; at=offset;
            for (unsigned i=0;i<3;++i) {
                const unsigned sel=select(root,i);
                io.w32(at+8,sel);
                if ((io.r32(at+8)&0xfff0f80)!=sel) break;
                io.w32(at+8,sel|12u);
                armed|=1u<<i;
                if ((io.r32(at+8)&0xfff0f80)!=(sel|128)) { end(io,root,false); return; }
                start[i]=io.r32(at+12);
                if (start[i]==~0u) { end(io,root,false); return; }
            }
            io.w32(at+8,saved);
        }
    };

    struct Port {
        Caps caps{};
        Traffic traffic{};
        unsigned prior=0,unc=0,cor=0,initial=0,at=0,header=0;
        template<class Io> void prepare(const Io &io) {
            if (!caps.discover(io)) { caps={}; return; }
            if (!caps.aer) return;
            prior=io.r32(caps.aer+4);
            initial=io.r32(caps.aer+16);
            if (prior==~0u || initial==~0u) caps.aer=0;
        }
        template<class Io> void sample(const Io &io,unsigned point,uint64_t image,uint64_t msi) {
            const unsigned p=caps.aer;
            if (!p) return;
            const unsigned err=io.r32(p+4),corr=io.r32(p+16);
            if (err==~0u || corr==~0u) return;
            cor|=corr&~initial;
            const unsigned raised=err&~prior;
            unc|=raised;
            if (!raised || at) return;
            at=point;
            // The log is only attributable when the first error pointer
            // refers to the newly raised UR/abort. Do not clear W1C bits.
            const unsigned first=io.r32(p+24)&31;
            if ((first!=20 && first!=15) || !(raised&(1u<<first)) || prior) return;
            const unsigned w=io.r32(p+28),req=io.r32(p+32);
            if (w==~0u || req==~0u || (w>>29)>3 || ((w>>24)&31)) return;
            uint64_t a=io.r32(p+36);
            if (w&(1u<<29)) a=(a<<32)|io.r32(p+40);
            if (io.r32(p+4)!=err || io.r32(p+28)!=w) return;
            header=region(a&~3ULL,image,msi) | ((req>>16)==0x100 ? 8 : 0) |
                   ((w&(1u<<30)) ? 16 : 0);
        }
    } root{},ep{};

    struct Events {
        enum { Unknown, Proven, Cursors, Readable, Lost, Unstable };
        unsigned state=0,log=0,cursor=0,changes=0,matched=0,point=0,kind=0,flags=0,where=0;
        uint64_t config=0;
        volatile const uint64_t *ring=nullptr;
        bool layout(uint64_t value) {
            log=value&31;
            if (log<1 || log>12 || (value&0xbff0000000000000ULL)) return false;
            const uint64_t addr=value&0x000fffffffffffe0ULL;
            if (addr<0x80000000 || addr>=(1ULL<<40) || (addr&((32u<<log)-1))) return false;
            config=value;
            return true;
        }
        // Never consume or acknowledge any event. Decline partial windows
        // when another consumer moved past us or the ring overflowed.
        template<class Io> void observe(const Io &io,unsigned phase,uint64_t image,uint64_t msi) {
            if (state<Proven || state>=Lost || !config) return;
            const unsigned capacity=1u<<log, mask=2*capacity-1;
            const unsigned prod=io.r32(0xa8),cons=io.r32(0xac);
            if (((prod|cons)&~(mask|0x80000000u)) ||
                ((prod^cons)>>31) || ((prod-cons)&mask)>capacity) { state=Lost; return; }
            if (state==Proven) {
                cursor=prod;
                state=ring ? Readable : Cursors;
                return;
            }
            if (prod==cursor) return;
            const unsigned n=(prod-cursor)&mask;
            if ((prod^cursor)>>31 || !n || n>capacity || n>((prod-cons)&mask)) {
                state=Lost; return;
            }
            changes+=n;
            if (!ring) { cursor=prod; return; }
            if (n>64) { state=Lost; return; }
            unsigned hits=0,reason=0,extra=0,area=0;
            for (unsigned i=0;i<n;++i) {
                const auto *e=ring+4*((cursor+i)&(capacity-1));
                const uint64_t a=e[0];
                if ((a>>32)!=0x40100) continue;
                if (!hits++) {
                    const uint64_t b=e[1];
                    reason=a&255;
                    extra=((b>>35)&1)|(((b>>39)&1)<<1);
                    area=reason>=0x10 && reason<=0x13 ? region(e[2],image,msi) : 0;
                }
            }
            if (io.r32(0xac)!=cons || io.r32(0xa8)!=prod) { state=Unstable; return; }
            if (hits && !matched) {point=phase; kind=reason; flags=extra; where=area;}
            matched+=hits;
            cursor=prod;
        }
    } events{};
    unsigned seen=0,phase=0,ur=0,first=0,raised=0,initial=0,msiSeen=0;
    unsigned before=0,after=0,msiCheck=0,aspm=0,sub=0;
    void status(unsigned p,unsigned now) {
        if (p==M6Armed) initial=now;
        seen|=1u<<(p-1);
        const unsigned add=now&~initial;
        if (!phase && add) { phase=p; first=add; }
        if (!ur && (add&0x88)) ur=p;
        raised|=add;
        if (p==M6Doorbell) before=now;
        if (p==M6Response) after=now;
    }
};

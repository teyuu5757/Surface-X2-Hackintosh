// SPDX-License-Identifier: MIT
// Surface 2076, glymur. Snapintosh 940eeb9 compat/dpu-intf.h (MIT)
// timing and clock offsets. Two GPU0 display streams share the Surface
// USB MMU-500. Their routes stay read-only throughout the boot.
#pragma once
#include "DisplayEngine.h"
#include "DisplayDomain.h"
#include "DisplayMap.h"
#include "../../platform/handoff/ProbeKernel.h"
#include "../../platform/smmu/WifiStage2.h"

namespace m7 {
struct ScanBoard {
    surface6::Window regs{},cc{},smmu{};
    surface6::ProbeMemory proof{};
    SplitDisplay<ScanBoard> display{*this};
    Broker *owner=nullptr;
    IOMemoryMap *glyphs=nullptr,*recovery=nullptr;
    // Keep the CPU shadow cold on direct flips. Refresh only when leaving
    // the DPU path, from the last fenced slot, never the console.
    void recover(unsigned slot,uint8_t *dst) {
        if (!recovery || !slot || slot>2 || !dst) return;
        auto *src=reinterpret_cast<const uint8_t *>(recovery->getVirtualAddress())+(slot-1)*panelBytes;
        for (unsigned i=0;i<panelBytes;i+=64)
            __asm__ volatile("dc ivac, %0"::"r"(src+i):"memory");
        __asm__ volatile("dsb sy":::"memory");
        memcpy(dst,src,panelBytes);
    }
    unsigned store=0;
    DisplayDomain<ScanBoard> domain{*this};
    unsigned readMMU(unsigned offset) {return smmu.get(offset);}
    unsigned get(unsigned off) {return regs.get(0x1000+off);}
    void set(unsigned off,unsigned v) {regs.set(0x1000+off,v);}
    static void pause() {IODelay(50);}
    bool clocks() {
        return cc.data && (cc.get(0x1000)&(1u<<31)) &&
            (cc.get(0x10)&0x80000001u)==1 && (cc.get(0xb0)&0x80000001u)==1;
    }
    bool live() {
        return clocks() && smmu.data && (get(0x39000)&1) && domain.live();
    }
    // The object that holds all this has no room for pointers of its own.
    void carry() {
        auto *d=owner ? owner->trace.data:nullptr;
        if (d && d->pointer.carry) d->pointer.carry(d->pointer.who);
    }
    void saw(unsigned what,unsigned line) {
        auto *d=owner ? owner->trace.data:nullptr;
        if (d && d->pointer.pace) d->pointer.pace->saw(what,line);
    }
    // The tick of the display: microseconds until the next, 0 if the panel does
    // not say.
    unsigned tick() {
        auto *d=owner ? owner->trace.data:nullptr;
        if (!d || !d->pointer.pace || !owner->trace.stamp || !Broker::read(owner->dpu.enabled) || !live()) return 0;
        auto &c=d->pointer.pace->clock;
        const unsigned width=get(0x39008)>>16;
        c.total=display.total;
        c.start=width ? get(0x3901c)/width:0;
        // The line belongs to the frame only if that did not move meanwhile.
        const unsigned frame=get(display.frame),line=get(display.line),at=owner->trace.stamp();
        if (get(display.frame)!=frame || line>=c.total) return 0;
        c.observe(at,frame,line);
        const unsigned left=c.next(line,panelHeight);
        c.locked+=left!=0;
        return left;
    }
    unsigned glyphAddress(unsigned n) const {return store+n*65536;}
    void upload(unsigned n,const uint8_t *src,unsigned w,unsigned h,unsigned pitch) {
        auto *p=reinterpret_cast<uint8_t *>(glyphs->getVirtualAddress())+n*65536;
        for (unsigned j=0;j<h;j++) memcpy(p+512*j,src+j*pitch,4*w);
        for (unsigned i=0;i<h*512;i+=64) __asm__ volatile("dc cvac, %0"::"r"(p+i):"memory");
        __asm__ volatile("dsb sy":::"memory");
    }
    const volatile uint64_t *view(uint64_t pa,unsigned n,unsigned slot) {
        return reinterpret_cast<const volatile uint64_t *>(
            surface6::ProbeMemory::view(&proof,pa,n,slot));
    }
    unsigned setup(unsigned session) {
        auto &d=owner->dpu;
        // The worker may retry a restored route. Do not reuse live glyphs,
        // an incomplete restore or a stream-table result across power loss.
        ++d.tries;
        if (display.visible || display.active || display.queued || display.pending || display.countOwned || Broker::read(d.lost)) return 15;
        OSSafeReleaseNULL(glyphs);
        regs.close();smmu.close();cc.close();
        OSSafeReleaseNULL(recovery);
        display.valid=false;
        d.base=display.first=d.mode=d.sids=d.walk=d.proof=d.room=d.copy=d.cover=0;
        d.clockMask=d.tag=d.layout=d.fmt=d.counter=d.checks=0;
        d.beam={};d.mux={};
        domain.valid=false;
        d.control=d.id0=d.id1=d.id2=0;
        d.paths[0]={};d.paths[1]={};
        proof.pair[0]={};proof.pair[1]={};
        const unsigned window=proof.arg("m6-win");
        auto *v=proof.pair[1].v;
        v[M66_session]=session;v[M66_efi_crc]=proof.arg("m66-crc");
        d.low=owner->console && owner->console<=0x100000000ULL-panelBytes;
        if (!session || !v[M66_efi_crc] || !window) return 16;
        auto *match=IOService::serviceMatching("SurfaceSAM");
        auto *sam=match ? IOService::copyMatchingService(match):nullptr;
        OSSafeReleaseNULL(match);
        if (!sam) return 17;
        d.copy=proof.handoff(window,sam);
        sam->release();
        if (!d.copy) return 18;
        if (proof.pair[0].v[M66_session]!=session) return 19;
        auto *ram=proof.ram;
        d.proof=ram->displayProof;
        unsigned size=ram->displayBytes, gop=unsigned(owner->console);
        store=ram->displayBase;
        d.room=size==M7_DISPLAY_STORE ? 2:size==M7_CURSOR_STORE ? 1:0;
        if (!d.low) return 20;
        if (ram->displayTag!=M7_TAG || !d.room) return 21;
        d.cover=M6Cover(ram,store,size,1,1).reason;
        if (store<0x90000000u ||
            (store&0xffffffu) || store>0x100000000ULL-size ||
            M6Stage2::intersect(store,size,ram->pool,ram->bytes) ||
            M6Stage2::intersect(store,size,gop,panelBytes) ||
            d.cover) return 2;
        if (d.proof!=31) return 22;
        if (!cc.open(0x0af08000,8192)) return 23;
        d.clockMask=(cc.get(0x1000)>>31) | (unsigned((cc.get(0x10)&0x80000001u)==1)<<1) |
            (unsigned((cc.get(0xb0)&0x80000001u)==1)<<2);
        if (d.clockMask!=7 || !clocks()) return 3;
        if (!regs.open(0x0ae00000,0x48000,true)) return 4;
        d.tag=regs.get(0); d.layout=get(0x150fc); d.fmt=get(0x4030);
        // HW_VERSION major/minor 12.2. Reject any different panel or a
        // disabled timing engine before looking at the address domain.
        if ((d.tag>>16)!=0xc002) return 24;
        if (!(get(0x39000)&1)) return 25;
        display.snapshot(d.beam,gop);
        d.counter=d.beam.prior&3;
        // Capture independent causes in one boot. A layout mismatch still
        // permits the read-only display-stream checks below.
        if (!display.inspect(gop,true)) d.checks=display.mismatch;
        d.mux=display.mux;
        if (!smmu.open(0x15000000,0x100000)) return 6;
        unsigned reason=domain.inspect(d,gop,store,size);
        if (reason) return reason;
        if (d.checks || !display.owns()) return 5;
        auto *md=IOMemoryDescriptor::withPhysicalAddress(store,M7_CURSOR_STORE,kIODirectionInOut);
        if (!md) return 10;
        glyphs=md->createMappingInTask(kernel_task,0,kIOMapAnywhere|kIOMapCopybackCache);
        md->release();
        if (!glyphs || !glyphs->getVirtualAddress() || glyphs->getLength()<M7_CURSOR_STORE ||
            !display.owns()) return 11;
        if (d.room==2) {
            const unsigned addr=store+M7_CURSOR_STORE;
            recovery=surface6::ProbeMemory::readMap(addr,2*panelBytes,false);
            if (!recovery) return 28;
            display.first=addr;
        }
        if (owner->dark() || Broker::read(owner->terminating)) return 29;
        if (!display.timing(d.beam)) return d.beam.attempt ? 26:27;
        d.counter=(d.beam.after&3)|4;
        static_assert(surface6::DisplayMap::covers(surface6::DisplayMap::dpu+0x39000,PointerPace::intfRegs));
        if (auto *pace=owner->trace.data ? owner->trace.data->pointer.pace:nullptr)
            for (unsigned i=0;i<14;i++) pace->intf[i]=get(0x39000+PointerPace::intfRegs[i]);
        d.base=display.first;
        d.mode=d.room;
        return 0;
    }
    void connect(Broker &b) {
        owner=&b;
        auto &d=b.dpu;
        d.board=this;
        d.prepare=[](void *p,unsigned s) {
            auto &dev=*static_cast<ScanBoard *>(p);
            auto &a=dev.owner->dpu;
            a.fail=dev.setup(s);
            dev.proof.releaseMaps();
            if (!a.fail && !dev.owner->dark() && !Broker::read(dev.owner->terminating))
                Broker::store(a.enabled,a.mode);
            else if (dev.display.countOwned && !dev.display.restoreCount()) Broker::add(a.lost);
        };
        d.pointer=[](void *p,const uint8_t *src,int x,int y,unsigned w,unsigned h,bool v) {
            return static_cast<ScanBoard *>(p)->display.cursor(src,x,y,w,h,v,true);
        };
        d.poll=[](void *p) {
            auto &plane=static_cast<ScanBoard *>(p)->display;
            int result=plane.poll();
            return result==1 && !plane.visible ? 2:result;
        };
        auto *link=b.trace.data ? &b.trace.data->pointer:nullptr;
        if (link) link->load=[](void *p,const uint8_t *src,int x,int y,unsigned w,unsigned h,bool v) {
            return static_cast<ScanBoard *>(p)->display.load(src,x,y,w,h,v);
        };
        if (link) link->edge=[](void *p) {return static_cast<ScanBoard *>(p)->display.edgeIn();};
        if (link) link->due=[](void *p) {return static_cast<ScanBoard *>(p)->display.dueIn();};
        if (link) link->tick=[](void *p) {return static_cast<ScanBoard *>(p)->tick();};
        d.flip=[](void *p,unsigned n) {return static_cast<ScanBoard *>(p)->display.flip(n);};
        d.post=[](void *p,unsigned n) {return static_cast<ScanBoard *>(p)->display.post(n);};
        d.retire=[](void *p,bool wait) {return static_cast<ScanBoard *>(p)->display.retire(wait);};
        d.recover=[](void *p,unsigned slot,uint8_t *dst) {static_cast<ScanBoard *>(p)->recover(slot,dst);};
        d.restore=[](void *p) {return static_cast<ScanBoard *>(p)->display.restore();};
    }
    void close() {
        if (owner) owner->resetDisplay(0);
        OSSafeReleaseNULL(recovery);
        OSSafeReleaseNULL(glyphs);
        regs.close();smmu.close();cc.close();
    }
};
} // namespace m7

// SPDX-License-Identifier: MIT
// Surface 2076, glymur. Snapintosh 940eeb9 compat/dpu-intf.h (MIT)
// timing and clock offsets. Two GPU0 display streams share the Surface
// USB MMU-500. Their routes stay read-only throughout the boot.
#pragma once
#include "DisplayEngine.h"
#include "DisplayDomain.h"
#include "DisplayMap.h"
#include "../../platform/Window.h"
#include "../gpu/ScanStore.h"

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
        // Not "dc ivac": that needs the right to write, and RECOVERY may only be read. It is a permission fault, on which the kernel
        // panics and the machine restarts (27.3-0.1.2). Nobody writes these lines, so there is nothing to clean either.
        for (unsigned i=0;i<panelBytes;i+=64)
            __asm__ volatile("dc civac, %0"::"r"(src+i):"memory");
        __asm__ volatile("dsb sy":::"memory");
        memcpy(dst,src,panelBytes);
    }
    unsigned store=0;
    // The memory for an external display's pictures (ScreenHead.h), once it is known that the engine reaches all of it. SCREENWHY: why not.
    unsigned screenAt=0,screenBytes=0,screenWhy=1;
    void screenStore(unsigned gop) {
        const auto *ram=proof.ram;
        if (screenAt) return;
        const unsigned at=ram->screenBase,bytes=ram->screenBytes;
        if (!at || bytes!=M7_SCREEN_STORE) {screenWhy=2;return;}
        // Of the type that nobody else touches, still in the map that the firmware gave last.
        const auto *run=ram->sealed ? M6FindRun(ram->finalMap,ram->finalCount,at):nullptr;
        if ((at&0xffffff) || at<0x90000000u || at>0x100000000ULL-bytes || !run || run->kind || !M6Inside(at,bytes,run->base,run->bytes) ||
            M6Stage2::intersect(at,bytes,ram->pool,ram->bytes) || M6Stage2::intersect(at,bytes,gop,panelBytes) ||
            M6Stage2::intersect(at,bytes,ram->displayBase,ram->displayBytes)) {screenWhy=3;return;}
        for (auto &r:domain.r) {
            if (r.kind==1 || r.kind==2) continue;       // nothing is translated
            DisplayPath e{};
            if (const unsigned why=domain.identity(r,e,gop,at,bytes)) {screenWhy=16+why;return;}
        }
        screenWhy=0;screenBytes=bytes;
        __atomic_store_n(&screenAt,at,__ATOMIC_RELEASE);
    }
    DisplayDomain<ScanBoard> domain{*this};
    unsigned readMMU(unsigned offset) {return smmu.get(offset);}
    unsigned get(unsigned off) {return regs.get(0x1000+off);}
    void set(unsigned off,unsigned v) {regs.set(0x1000+off,v);}
    static void pause() {IODelay(50);}
    bool clocks() {
        return cc.data && (cc.get(0x1000)&(1u<<31)) &&
            (cc.get(0x10)&0x80000001u)==1 && (cc.get(0xb0)&0x80000001u)==1;
    }
    // AWAKE: the display's registers may be used, and its pictures go on. LIVE: and the way to the memory was found as it has to be.
    bool awake() {return clocks() && regs.data && (get(0x39000)&1);}
    bool live() {
        return awake() && smmu.data && domain.live();
    }
    // The object that holds all this has no room for pointers of its own.
    void carry() {
        auto *d=owner ? owner->trace.data:nullptr;
        if (d && d->pointer.carry) d->pointer.carry(d->pointer.who);
    }
    unsigned stamp() const {return owner && owner->trace.stamp ? owner->trace.stamp():0;}
    // A long refresh is to be ended in US microseconds.
    void soon(unsigned us) {
        auto *d=owner ? owner->trace.data:nullptr;
        if (d && d->pointer.soon) d->pointer.soon(d->pointer.who2,us);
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
        auto &f=display.follow;
        if (f.on) {
            // What a long refresh measures is no period; the one from before it holds.
            if (f.slow) c.baseAt=0;
            else {
                const unsigned frame=get(display.frame),line=get(display.line),at=owner->trace.stamp();
                if (get(display.frame)==frame && line<c.total) c.observe(at,frame,line);
                f.periodNs=c.ns();
            }
            const unsigned left=f.beat(owner->trace.stamp());
            c.locked+=left!=0;
            return left;
        }
        // Long refreshes: the timer goes on at the old pace by itself, and what they measure is no period.
        if (display.stretched) {c.baseAt=0;return 0;}
        const unsigned width=get(0x39008)>>16;
        // 27.3-0.0.2: 120 Hz has half the lines (PanelRate.h).
        const unsigned lines=width ? get(0x3900c)/width:0;
        if (lines>panelHeight && lines<8192) display.total=uint16_t(lines);
        if (c.total!=display.total) c.restart(display.total);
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
    static bool held(surface6::Window &w,uint64_t address,unsigned size,bool write=false) {
        if (w.data) return true;
        w.close();
        return w.open(address,size,write);
    }
    unsigned setup(unsigned session) {
        auto &d=owner->dpu;
        // The worker may retry a restored route. Do not reuse live glyphs,
        // an incomplete restore or a stream-table result across power loss.
        ++d.tries;
        if (!owner->unused() || display.visible || display.active || display.queued || display.pending || display.countOwned || Broker::read(d.lost)) return 15;
        OSSafeReleaseNULL(glyphs);
        // The registers stay mapped until close(): the display's own threads read them, too.
        OSSafeReleaseNULL(recovery);
        display.valid=false;
        d.base=display.first=d.mode=d.sids=d.walk=d.proof=d.room=d.copy=d.cover=0;
        d.clockMask=d.tag=d.layout=d.fmt=d.counter=d.checks=0;
        d.beam={};d.mux={};
        domain.valid=false;
        d.control=d.id0=d.id1=d.id2=0;
        d.paths[0]={};d.paths[1]={};
        if (const unsigned why=scanStore(proof,*owner,session,store)) return why;
        const unsigned size=proof.ram->displayBytes, gop=unsigned(owner->console);
        if (!held(cc,0x0af08000,8192)) return 23;
        d.clockMask=(cc.get(0x1000)>>31) | (unsigned((cc.get(0x10)&0x80000001u)==1)<<1) |
            (unsigned((cc.get(0xb0)&0x80000001u)==1)<<2);
        if (d.clockMask!=7 || !clocks()) return 3;
        if (!held(regs,0x0ae00000,0x59000,true)) return 4;
        d.tag=regs.get(0); d.layout=get(0x150fc); d.fmt=get(0x4030);
        // HW_VERSION major/minor 12.2. Reject any different panel or a
        // disabled timing engine before looking at the address domain.
        if ((d.tag>>16)!=0xc002) return 24;
        if (!(get(0x39000)&1)) return 25;
        // Whoever left the refreshes long, the checks below count them.
        if (get(SplitDisplay<ScanBoard>::longer)&1) set(SplitDisplay<ScanBoard>::longer,0);
        display.snapshot(d.beam,gop);
        d.counter=d.beam.prior&3;
        // Capture independent causes in one boot. A layout mismatch still
        // permits the read-only display-stream checks below.
        if (!display.inspect(gop,true)) {
            d.checks=d.found=display.mismatch;
            if (display.kept.boot) {
                d.strange=display.strange();
                if (display.mend() && display.inspect(gop,true)) {d.checks=0;++d.mended;}
            }
        }
        if (display.valid) display.keep();
        d.mux=display.mux;
        if (!held(smmu,0x15000000,0x100000)) return 6;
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
        using D=SplitDisplay<ScanBoard>;
        static_assert(surface6::DisplayMap::covers(surface6::DisplayMap::dpu+D::pcc) && surface6::DisplayMap::covers(surface6::DisplayMap::dpu+D::pcc+D::pccNext+0x30) &&
                      surface6::DisplayMap::covers(surface6::DisplayMap::dpu+D::pccFlush+4) && 0x1000+D::pcc+D::pccNext+0x34<=0x59000);
        if (auto *pace=owner->trace.data ? owner->trace.data->pointer.pace:nullptr)
            for (unsigned i=0;i<14;i++) pace->intf[i]=get(0x39000+PointerPace::intfRegs[i]);
        screenStore(gop);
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
        if (link) link->tint=[](void *p,const unsigned *words,bool on) {return static_cast<ScanBoard *>(p)->display.tint(words,on);};
        d.flip=[](void *p,unsigned n) {return static_cast<ScanBoard *>(p)->display.flip(n);};
        d.post=[](void *p,unsigned n) {return static_cast<ScanBoard *>(p)->display.post(n);};
        d.retire=[](void *p,bool wait) {return static_cast<ScanBoard *>(p)->display.retire(wait);};
        d.recover=[](void *p,unsigned slot,uint8_t *dst) {static_cast<ScanBoard *>(p)->recover(slot,dst);};
        d.restore=[](void *p) {
            auto &dev=*static_cast<ScanBoard *>(p);
            const bool done=dev.display.restore();
            for (unsigned i=0;i<4;i++) dev.owner->dpu.gave[i]=dev.display.gave[i];
            return done;
        };
    }
    void close() {
        if (owner) owner->resetDisplay(0);
        OSSafeReleaseNULL(recovery);
        OSSafeReleaseNULL(glyphs);
        regs.close();smmu.close();cc.close();
    }
};
} // namespace m7

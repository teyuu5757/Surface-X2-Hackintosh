// SPDX-License-Identifier: MIT
// 26C60, Surface 2076. This worker is independent of display matching and
// the SAM polling loop. A pre-existing Data journal disables all GPU MMIO.
#pragma once
#include <IOKit/IOBufferMemoryDescriptor.h>
#include "GpuImages.h"
#include "GpuTrial.h"

namespace m7 {
struct Wired {
    IOBufferMemoryDescriptor *md=nullptr;
    uint8_t *data=nullptr;
    bool prepared=false;
    bool allocate(unsigned size) {
        md=IOBufferMemoryDescriptor::withOptions(
            static_cast<IOOptionBits>(kIOMemoryKernelUserShared)|kIODirectionInOut,size,page);
        if (!md || md->getLength()!=size) return false;
        prepared=md->prepare(kIODirectionInOut)==kIOReturnSuccess;
        if (!prepared) return false;
        data=static_cast<uint8_t *>(md->getBytesNoCopy());
        return data && !(reinterpret_cast<uintptr_t>(data)&4095);
    }
    void *ptr(unsigned off) {return data+off;}
    uint64_t phys(unsigned off) {
        IOByteCount length=0;
        auto addr=md->getPhysicalSegment(off,&length,kIOMemoryMapperNone);
        return length>=page ? uint64_t(addr):0;
    }
    bool release() {
        if (prepared && md->complete(kIODirectionInOut)!=kIOReturnSuccess) return false;
        OSSafeReleaseNULL(md);
        data=nullptr; prepared=false;
        return true;
    }
};

inline unsigned statValue(const char *name) {
    auto *r=IOService::getResourceService();
    auto *v=r ? r->copyProperty(name):nullptr;
    auto *n=OSDynamicCast(OSNumber,v);
    unsigned value=n ? n->unsigned32BitValue():0;
    OSSafeReleaseNULL(v);
    return value;
}

struct Device {
    surface6::Window regs, iommu, gate, vote, cc, db;
    sam::Journal journal{};
    unsigned facts=0,session=0,scm=0,first=0,step=0;
    unsigned scmStatus=0,available=0,fuses=0;
    bool display=false;
    static unsigned level() {
        uint64_t el;
        __asm__ volatile("mrs %0, CurrentEL":"=r"(el));
        return unsigned(el>>2);
    }
    static unsigned ticks() {return unsigned(surface6::Probe::us(nullptr));}
    static void delay(unsigned us) {IODelay(us);}
    static void clean(void *ptr,unsigned bytes) {
        for (uintptr_t i=uintptr_t(ptr)&~63ull;i<uintptr_t(ptr)+bytes;i+=64)
            __asm__ volatile("dc civac, %0"::"r"(i):"memory");
        __asm__ volatile("dsb sy":::"memory");
    }
    static void invalidate(void *ptr,unsigned bytes) {
        __asm__ volatile("dsb sy":::"memory");
        for (uintptr_t i=uintptr_t(ptr)&~63ull;i<uintptr_t(ptr)+bytes;i+=64)
            __asm__ volatile("dc ivac, %0"::"r"(i):"memory");
        __asm__ volatile("dsb sy":::"memory");
    }
    bool readVotes(Votes &v) {
        if (!db.open(0x81c60000,0x20000)) return false;
        return v.make(const_cast<const uint8_t *>(db.data),0x20000);
    }
    bool open() {
        return gate.open(0x171000,page,true) && vote.open(0x162000,page,true) &&
            cc.open(0x3d90000,0x10000,true) && iommu.open(0x3da0000,0x40000,true) &&
            regs.open(0x3d00000,0x90000,true);
    }
    void close() {
        regs.close(); iommu.close(); cc.close(); vote.close(); gate.close(); db.close();
    }
    unsigned clk(unsigned reg) {
        if (reg>=0x200000) return vote.get(reg-0x200000);
        if (reg>=0x100000) return gate.get(reg-0x100000);
        return cc.get(reg);
    }
    void clk(unsigned reg,unsigned v) {
        if (reg>=0x200000) vote.set(reg-0x200000,v);
        else if (reg>=0x100000) gate.set(reg-0x100000,v);
        else cc.set(reg,v);
    }
    unsigned rd(unsigned dw) {
        if (dw>=0x9e000/4 && dw<0xa0000/4) return cc.get(dw*4-0x90000);
        return dw<0x90000/4 ? regs.get(dw*4):~0u;
    }
    void wr(unsigned dw,unsigned v) {if (dw<0x90000/4) regs.set(dw*4,v);}
    unsigned mmu(unsigned off) {return iommu.get(off);}
    void mmu(unsigned off,unsigned val) {iommu.set(off,val);}
    uint64_t mmuFar(unsigned off) {
        if (!iommu.data || off>0x40000-8 || (off&4095)!=0x60) return ~uint64_t(0);
        return *reinterpret_cast<volatile uint64_t *>(iommu.data+off);
    }
    // Ask the platform for the documented GPU_INIT_REGS service. No writes
    // to fuse registers, trusted memory or security policy on error.
    bool initPlatform() {
        auto call=[](uint64_t fn,uint64_t arg,uint64_t &value) {
            register uint64_t a0 __asm__("x0")=fn;
            register uint64_t a1 __asm__("x1")=1;
            register uint64_t a2 __asm__("x2")=arg;
            register uint64_t a3 __asm__("x3")=0;
            register uint64_t a4 __asm__("x4")=0;
            register uint64_t a5 __asm__("x5")=0;
            register uint64_t a6 __asm__("x6")=0;
            register uint64_t a7 __asm__("x7")=0;
            __asm__ volatile("smc #0" : "+r"(a0),"+r"(a1),"+r"(a2),"+r"(a3),
                "+r"(a4),"+r"(a5),"+r"(a6),"+r"(a7) : :
                "x8","x9","x10","x11","x12","x13","x14","x15","x16","x17","cc","memory");
            value=a1;
            return a0;
        };
        uint64_t result=0;
        scmStatus=unsigned(call(0xc2000601,0x02002801,result));
        available=result==1;
        if (scmStatus || !available) {
            scm=1;
            // Require confirmed platform initialization on Surface 2076.
            return false;
        }
        scm=2;
        scmStatus=unsigned(call(0x42002801,9,result)); // ALWAYS_EN, TSENSE_EN
        if (scmStatus) return false;
        scm=3;
        return true;
    }
    bool trap(unsigned stage,unsigned bank,const FaultRecord &f) {
        journal.line("M7 trap stage=%u bank=%u fsr=%x syn=%x valid=%u far_hi=%x far_lo=%x sid=%x attrs=%x\n",
            stage,bank,f.raw,f.syndrome,f.valid,f.hi,f.lo,f.sid,f.attrs);
        journal.flush();
        return !journal.previousError && journal.fileID && !journal.used;
    }
    template<class T> bool recordDrain(const T &t,unsigned event) {
        const auto &d=t.drain;
        journal.line("M7 drain stage=%u event=%u path=%u why=%u us=%u sqe0=%x sqe1=%x idle=%x client=%x arbiter=%x clear=%x counter=%x gx_off=%x rpmh=%x ao_busy=%x stable=%u reset=%x mismatch=%x routes=%x sync=%x banks=%x undo=%x\n",
            t.stage,event,d.path,d.why,ticks()-d.start,d.first,d.last,d.idle,d.client,d.arbiter,
            d.clear,d.counter,d.power,d.rpmh,d.busy,d.stable,d.reset,d.mismatch,
            t.domain.routesBack,t.domain.synced,t.domain.banksBack,t.power.restoreError);
        journal.flush();
        return !journal.previousError && journal.fileID && !journal.used;
    }
    template<class T> bool recordCp(const T &t,unsigned event) {
        const auto &c=t.cp;
        journal.line("M7 engine stage=%u event=%u phase=%u el=%u mode=%x region=%x control=%x switch=%u sqe_ctl=%x rb_ctl=%x rptr=%u wptr=%u irq=%x fault=%x busy=%x\n",
            t.stage,event,t.phase,t.el,c.mode,c.region,c.control,t.transition,c.sqe,c.rb,c.rp,c.wp,
            c.irq,c.fault,c.busy);
        journal.flush();
        return !journal.previousError && journal.fileID && !journal.used;
    }
    template<class T> bool arm(const T &t) {
        unsigned table=rd(0x1f985), reset=rd(0x1f800);
        if (table!=hfi || reset!=1) return false;
        journal.line("M7 armed fw=%x prior_ao=%x table=%x reset=%x\n",
                     t.version,t.priorAo,table,reset);
        journal.flush();
        return !journal.previousError && journal.fileID && !journal.used;
    }
    template<class T> bool recordReply(const T &t,unsigned id) {
        // One bounded journal line per transaction. Preserve zero payload
        // words and distinguish a missing response from a zero header.
        char raw[Queue::maxReply*9+1]="-";
        if (t.q.captured>Queue::maxReply) return false;
        for (unsigned i=0;i<t.q.captured;i++) {
            unsigned offset=i*9;
            if (snprintf(raw+offset,sizeof(raw)-offset,"%08x%s",t.q.reply[i],
                         i+1==t.q.captured ? "" : ",")!=(i+1==t.q.captured ? 8:9)) return false;
        }
        journal.line("M7 reply stage=%u id=%u request=%x wait_us=%u txr=%u txw=%u rxr=%u rxw=%u reason=%u raw=%s\n",
            t.stage,id,t.request,t.elapsedAck,t.txRead,t.txWrite,t.rxRead,t.rxWrite,t.q.reason,raw);
        journal.flush();
        return !journal.previousError && journal.fileID && !journal.used;
    }
    template<class T> bool checkpoint(const T &t) {
        journal.line("M7 step=%u stage=%u us=%u reg=%x value=%x idle=%x hfi=%x ack=%x error=%x\n",
            ++step,t.stage,ticks()-first,t.reg,t.raw,t.intr,t.request,t.q.ack,t.q.error);
        if (t.stage==Evidence || t.stage>=Cleanup) {
            journal.line("M7 desktop frames=%u mean_us=%u peak_us=%u over16=%u cpu=1\n",
                statValue("SurfaceM7Frames"),statValue("SurfaceM7MeanUS"),
                statValue("SurfaceM7MaxUS"),statValue("SurfaceM7Slow"));
        }
        if (t.stage==Clocks || t.stage==Ownership || t.stage>=Cleanup) {
            auto &p=t.power;
            journal.line("M7 clocks on=%x indirect=%x cb0=%x cb1=%x xo0=%x xo1=%x rs0=%x rs1=%x hub=%x lock=%x gmu_cfg=%x failed_value=%x undo=%x\n",
                p.on,p.indirect,p.before[0],p.after[0],p.before[1],p.after[1],p.before[2],p.after[2],
                p.hubCfg,p.locked,p.gmuCfg,p.failedValue,p.restoreError);
        }
        if (t.stage==Power || t.stage==Ownership || t.stage==Firmware || t.stage>=Cleanup) {
            journal.line("M7 votes phase=%u keys=%x gfx=%x cx=%x\n",
                t.votes.phase,t.votes.found,t.votes.perf[8],t.votes.perf[15]);
            journal.line("M7 power initial=%x pll=%x fail=%x last=%x scm=%u slices=%x chip=%x gmem=%u fw=%x gx=%x\n",
                t.power.initial,t.power.pll,t.power.fail,t.power.last,scm,t.mask,t.chip,t.gmem,t.version,t.gx);
            journal.line("M7 iommu cr=%x id0=%x id1=%x id2=%x pages=%u tables=%u bind=%u reject=%u fsr=%x gfsr=%x\n",
                t.domain.cr,t.domain.id0,t.domain.id1,t.domain.id2,t.mem.mapped,t.mem.used,
                unsigned(t.mapped),t.domain.fail,t.mmuFault,t.global);
            journal.line("M7 route index=%u smr=%x s2cr=%x control=%x\n",
                t.domain.index,t.domain.matchWord,t.domain.routeWord,t.domain.control);
        }
        if (t.stage>=Mapping) {
            journal.line("M7 micro sub=%u available=%u scm_status=%x fuses=%x armed=%u boot_result=%x hfi_result=%x ao=%x index_log=%x ready=%u\n",
                t.sub,available,scmStatus,fuses,unsigned(t.armed),t.bootResult,t.hfiResult,
                t.ao,t.logIndex,unsigned(t.ready));
            journal.line("M7 queue count=%u reason=%u echo=%x wait_us=%u txr=%u txw=%u rxr=%u rxw=%u\n",
                t.acks,t.q.reason,t.q.echo,t.elapsedAck,t.txRead,t.txWrite,t.rxRead,t.rxWrite);
        }
        if (t.stage==Firmware || t.stage>=Cleanup) {
            auto &m=t.mem;
            journal.line("M7 pages privileged=%u shared=%u cache=%x dummy=%x debug=%x hfi_attrs=%x ring=%x\n",
                m.privileged,m.shared,m.cacheAttrs,m.dummyAttrs,m.debugAttrs,m.hfiAttrs,m.ringAttrs);
        }
        if (t.stage>=Engine) {
            journal.line("M7 render phase=%u init=%u tail=%u pre_rptr=%u pre_wptr=%u mask=%x secure=%u sqe_state=%x busy=%x rptr=%u wptr=%u seen=%x checked=%u bad=%u guard=%u fence_guard=%u first=%x last_pixel=%x\n",
                t.phase,t.initWords,t.tail,t.initialRead,t.initialWrite,t.irqMask,t.secure,t.sqeState,
                t.busy,t.rptr,t.wptr,t.seen,t.checked,t.bad,t.guardBad,t.fenceBad,t.firstPixel,t.lastPixel);
        }
        if (t.stage>=Cleanup) {
            journal.line("M7 fault gfx_fsr=%x gmu_fsr=%x gfx_syn=%x gmu_syn=%x controls=%u\n",
                t.faults[0].raw,t.faults[1].raw,t.faults[0].syndrome,t.faults[1].syndrome,unsigned(t.controlRestored));
            journal.line("M7 shutdown cp=%u slumber=%u halt=%u released=%u\n",
                unsigned(t.cpStopped),unsigned(t.slumber),unsigned(t.halted),unsigned(t.released));
            journal.line("M7 result stop=%u restore=%u rptr=%u wptr=%u cookie=%x seen=%x bad=%u cm3=%x cp=%x irq=%x elapsed=%u pass=%u\n",
                t.stopped,t.restored,t.rptr,t.wptr,t.cookie,t.seen,t.bad,t.gmuFault,t.gpuFault,
                t.status,t.elapsed,unsigned(t.stage==Complete));
        }
        journal.flush();
        return !journal.previousError && journal.fileID && !journal.used;
    }
    void start() {
        bool args=PE_parse_boot_argn("m7-gpu",&facts,sizeof(facts));
        args &= PE_parse_boot_argn("m66-id",&session,sizeof(session));
        // Wait for an actual desktop frame, then leave a quiet interval
        // for the login session. Do not block the SAM or USB workers.
        for (unsigned i=0;i<240 && !statValue("SurfaceM7Frames");i++) IOSleep(500);
        bool frames=statValue("SurfaceM7Frames")!=0;
        if (frames) IOSleep(5000);
        first=ticks();
        journal.gpuTrial=true;
        journal.line("M7 boot rev=6 session=%x evidence=%x display=%u args=%u gmu=%u sqe=%u aqe=%u\n",
                     session,facts,unsigned(display),unsigned(args),unsigned(sizeof(gmu)),
                     unsigned(sizeof(sqe)),unsigned(sizeof(aqe)));
        Wired pool;
        Trial<Device,Wired> trial(*this,pool,{gmu,sqe,aqe,sizeof(gmu),sizeof(sqe),sizeof(aqe)});
        bool passed=trial.run(display && frames && args && session ? facts:0);
        IOLog("Surface M7 GPU trial pass=%u stage=%u journal=%d CPU desktop retained\n",
            unsigned(passed),trial.stopped,journal.previousError);
    }
};

} // namespace m7

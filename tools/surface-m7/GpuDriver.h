// SPDX-License-Identifier: MIT
// 26C60, Surface 2076. This worker is independent of display matching and
// the SAM polling loop. A fresh, synced Data journal gates every epoch.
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
    bool display=false, cleanStop=false;
    CursorLayer *layer=nullptr;
    Broker *broker=nullptr;
    Broker *liveBroker() {return broker;}
    unsigned initialMoves=0,initialHides=0;
    unsigned firstTransfer=0;
    bool streamSample(const Broker &b,const Progress &p,unsigned event,unsigned tail) {
        const auto &d=b.dpu;
        const auto *w=b.wsStats;
        const auto &u=d.paths[0], &v=d.paths[1];
        const auto *fw=b.frontWS,*fa=b.frontApp;
        journal.line("M7 shader event=%u issued=%u wsok=%u appok=%u textured=%u over=%u gpuus=%u targetbytes=%llu "
                     "wps=%u wvs=%u wfs=%u wstate=%u wbound=%u wbusy=%u wcommit=%u wskip=%u "
                     "aps=%u avs=%u afs=%u astate=%u abound=%u abusy=%u acommit=%u askip=%u\n",
            event,p.layerIssued,p.layerWS,p.layerApp,p.layerTextured,p.layerOver,p.layerTime,
            (unsigned long long)p.layerBytes,
            Broker::read(fw[0]),Broker::read(fw[1]),Broker::read(fw[2]),Broker::read(fw[3]),
            Broker::read(fw[4]),Broker::read(fw[5]),Broker::read(fw[6]),Broker::read(fw[7]),
            Broker::read(fa[0]),Broker::read(fa[1]),Broker::read(fa[2]),Broker::read(fa[3]),
            Broker::read(fa[4]),Broker::read(fa[5]),Broker::read(fa[6]),Broker::read(fa[7]));
        journal.line("M7 airws event=%u reader=%u function=%u constants=%u raster=%u depth=%u format=%u blend=%u multi=%u vdata=%u vparse=%u vlower=%u fdata=%u fparse=%u flower=%u setup=%u publish=%u eligible=%u special=%u packed=%u passreject=%u deferred=%u opreject=%u drawreject=%u retry=%u\n",
            event,Broker::read(fw[8]),Broker::read(fw[9]),Broker::read(fw[10]),Broker::read(fw[11]),
            Broker::read(fw[12]),Broker::read(fw[13]),Broker::read(fw[14]),Broker::read(fw[15]),
            Broker::read(fw[16]),Broker::read(fw[17]),Broker::read(fw[18]),Broker::read(fw[19]),
            Broker::read(fw[20]),Broker::read(fw[21]),Broker::read(fw[22]),Broker::read(fw[23]),
            Broker::read(fw[24]),Broker::read(fw[25]),Broker::read(fw[26]),Broker::read(fw[27]),
            Broker::read(fw[28]),Broker::read(fw[29]),Broker::read(fw[30]),Broker::read(fw[31]));
        journal.line("M7 airapp event=%u reader=%u function=%u constants=%u raster=%u depth=%u format=%u blend=%u multi=%u vdata=%u vparse=%u vlower=%u fdata=%u fparse=%u flower=%u setup=%u publish=%u eligible=%u special=%u packed=%u passreject=%u deferred=%u opreject=%u drawreject=%u retry=%u\n",
            event,Broker::read(fa[8]),Broker::read(fa[9]),Broker::read(fa[10]),Broker::read(fa[11]),
            Broker::read(fa[12]),Broker::read(fa[13]),Broker::read(fa[14]),Broker::read(fa[15]),
            Broker::read(fa[16]),Broker::read(fa[17]),Broker::read(fa[18]),Broker::read(fa[19]),
            Broker::read(fa[20]),Broker::read(fa[21]),Broker::read(fa[22]),Broker::read(fa[23]),
            Broker::read(fa[24]),Broker::read(fa[25]),Broker::read(fa[26]),Broker::read(fa[27]),
            Broker::read(fa[28]),Broker::read(fa[29]),Broker::read(fa[30]),Broker::read(fa[31]));
        journal.line("M7 pipews event=%u nofs=%u dsdecl=%u mrtdecl=%u masked=%u srgb=%u floatfmt=%u otherfmt=%u dsactive=%u rtactive=%u attachment=%u loaded=%u replayed=%u queued=%u queueok=%u busy=%u partial=%u\n",
            event,Broker::read(b.stagesWS[0]),Broker::read(b.stagesWS[1]),Broker::read(b.stagesWS[2]),Broker::read(b.stagesWS[3]),
            Broker::read(b.stagesWS[4]),Broker::read(b.stagesWS[5]),Broker::read(b.stagesWS[6]),Broker::read(b.stagesWS[7]),
            Broker::read(b.stagesWS[8]),Broker::read(b.stagesWS[9]),Broker::read(b.stagesWS[10]),Broker::read(b.stagesWS[11]),
            Broker::read(b.stagesWS[12]),Broker::read(b.stagesWS[13]),Broker::read(b.stagesWS[14]),Broker::read(b.stagesWS[15]));
        journal.line("M7 pipeapp event=%u nofs=%u dsdecl=%u mrtdecl=%u masked=%u srgb=%u floatfmt=%u otherfmt=%u dsactive=%u rtactive=%u attachment=%u loaded=%u replayed=%u queued=%u queueok=%u busy=%u partial=%u\n",
            event,Broker::read(b.stagesApp[0]),Broker::read(b.stagesApp[1]),Broker::read(b.stagesApp[2]),Broker::read(b.stagesApp[3]),
            Broker::read(b.stagesApp[4]),Broker::read(b.stagesApp[5]),Broker::read(b.stagesApp[6]),Broker::read(b.stagesApp[7]),
            Broker::read(b.stagesApp[8]),Broker::read(b.stagesApp[9]),Broker::read(b.stagesApp[10]),Broker::read(b.stagesApp[11]),
            Broker::read(b.stagesApp[12]),Broker::read(b.stagesApp[13]),Broker::read(b.stagesApp[14]),Broker::read(b.stagesApp[15]));
        journal.line("M7 routews event=%u thin=%u fat=%u wrapped=%u nodata=%u noair=%u badlib=%u noentry=%u wrongstage=%u duplicate=%u badrange=%u badhash=%u badbc=%u vs=%u fs=%u halfps=%u narrowps=%u badtarget=%u badshape=%u badview=%u texture=%u sampler=%u matrix=%u indices=%u vertex=%u fragment=%u readback=%u mixed=%u instance=%u badattr=%u source=%u packed8=%u halfok=%u\n",
            event,Broker::read(b.routeWS[0]),Broker::read(b.routeWS[1]),Broker::read(b.routeWS[2]),Broker::read(b.routeWS[3]),
            Broker::read(b.routeWS[4]),Broker::read(b.routeWS[5]),Broker::read(b.routeWS[6]),Broker::read(b.routeWS[7]),
            Broker::read(b.routeWS[8]),Broker::read(b.routeWS[9]),Broker::read(b.routeWS[10]),Broker::read(b.routeWS[11]),
            Broker::read(b.routeWS[12]),Broker::read(b.routeWS[13]),Broker::read(b.routeWS[14]),Broker::read(b.routeWS[15]),
            Broker::read(b.routeWS[16]),Broker::read(b.routeWS[17]),Broker::read(b.routeWS[18]),Broker::read(b.routeWS[19]),
            Broker::read(b.routeWS[20]),Broker::read(b.routeWS[21]),Broker::read(b.routeWS[22]),Broker::read(b.routeWS[23]),
            Broker::read(b.routeWS[24]),Broker::read(b.routeWS[25]),Broker::read(b.routeWS[26]),Broker::read(b.routeWS[27]),
            Broker::read(b.routeWS[28]),Broker::read(b.routeWS[29]),Broker::read(b.routeWS[30]),p.halfWS);
        journal.line("M7 routeapp event=%u thin=%u fat=%u wrapped=%u nodata=%u noair=%u badlib=%u noentry=%u wrongstage=%u duplicate=%u badrange=%u badhash=%u badbc=%u vs=%u fs=%u halfps=%u narrowps=%u badtarget=%u badshape=%u badview=%u texture=%u sampler=%u matrix=%u indices=%u vertex=%u fragment=%u readback=%u mixed=%u instance=%u badattr=%u source=%u packed8=%u halfok=%u\n",
            event,Broker::read(b.routeApp[0]),Broker::read(b.routeApp[1]),Broker::read(b.routeApp[2]),Broker::read(b.routeApp[3]),
            Broker::read(b.routeApp[4]),Broker::read(b.routeApp[5]),Broker::read(b.routeApp[6]),Broker::read(b.routeApp[7]),
            Broker::read(b.routeApp[8]),Broker::read(b.routeApp[9]),Broker::read(b.routeApp[10]),Broker::read(b.routeApp[11]),
            Broker::read(b.routeApp[12]),Broker::read(b.routeApp[13]),Broker::read(b.routeApp[14]),Broker::read(b.routeApp[15]),
            Broker::read(b.routeApp[16]),Broker::read(b.routeApp[17]),Broker::read(b.routeApp[18]),Broker::read(b.routeApp[19]),
            Broker::read(b.routeApp[20]),Broker::read(b.routeApp[21]),Broker::read(b.routeApp[22]),Broker::read(b.routeApp[23]),
            Broker::read(b.routeApp[24]),Broker::read(b.routeApp[25]),Broker::read(b.routeApp[26]),Broker::read(b.routeApp[27]),
            Broker::read(b.routeApp[28]),Broker::read(b.routeApp[29]),Broker::read(b.routeApp[30]),p.halfApp);
        journal.line("M7 apps event=%u cr=%u id0=%u id1=%u id2=%u hits0=%u slot0=%u smr0=%u route0=%u cbar0=%u aux0=%u ctl0=%u fsr0=%u leaves0=%u error0=%u hits1=%u slot1=%u smr1=%u route1=%u cbar1=%u aux1=%u ctl1=%u fsr1=%u leaves1=%u error1=%u\n",
            event,d.control,d.id0,d.id1,d.id2,u.hits,u.slot,u.smr,u.route,u.cbar,u.cba2r,u.ctl,u.fsr,u.leaves,u.error,
            v.hits,v.slot,v.smr,v.route,v.cbar,v.cba2r,v.ctl,v.fsr,v.leaves,v.error);
        journal.line("M7 nested event=%u cb0=%u attr0=%u aux0=%u ctl0=%u fault0=%u tcr0=%u s10=%u walk0=%u bytes0=%u why0=%u denied0=%u level0=%u cb1=%u attr1=%u aux1=%u ctl1=%u fault1=%u tcr1=%u s11=%u walk1=%u bytes1=%u why1=%u denied1=%u level1=%u\n",
            event,u.second,u.attr,u.fmt,u.ctrl,u.fault,u.config,u.upstream,u.walked,u.bytes,u.why,u.denied,u.depth,
            v.second,v.attr,v.fmt,v.ctrl,v.fault,v.config,v.upstream,v.walked,v.bytes,v.why,v.denied,v.depth);
        const auto &mux=d.mux;
        journal.line("M7 mixer event=%u active=%u bg0=%u bg1=%u used0=%u used1=%u src0=%u src1=%u mode=%u stage=%u pipes=%u\n",
            event,mux.active,mux.bg[0],mux.bg[1],mux.used[0],mux.used[1],mux.src[0],mux.src[1],mux.mode,mux.stage,mux.pipes);
        journal.line("M7 final event=%u asked=%u draws=%u flips=%u checked=%u checkus=%u drawus=%u\n",
            event,p.indexAsked,p.indexed,p.indexFlips,p.indexChecked,p.indexCheckUs,p.indexUs);
        journal.line("M7 backing event=%u bgra=%u linear=%u tiled=%u other=%u small=%u pitch=%u unknown=%u plain=%u plane=%u tile=%u eligible=%u nomatch=%u nomap=%u replaced=%u expired=%u promoted=%u render=%u indices=%u six=%u\n",
            event,p.stores[0],p.stores[1],p.stores[2],p.stores[3],p.stores[4],p.stores[5],p.stores[6],
            p.formats[0],p.formats[1],p.formats[2],p.matchedLayout,p.noTicket,p.noMap,p.replaced,p.expired,p.reclassified,
            p.renderStores,p.indexStores,p.sixStores);
        journal.line("M7 flip event=%u posted=%u latched=%u abandoned=%u pending=%u waitus=%u postus=%u\n",
            event,p.submitted,p.confirmed,p.cancelled,unsigned(!!p.waiting),p.waitUs,p.postUs);
        journal.line("M7 blit event=%u attempt=%u mask=%u status=%u mismatch=%u waitms=%u\n",
            event,p.probeAttempt,p.probeMask,p.probeStatus,p.probeMismatch,p.probeWait);
        const auto &m=d.beam;
        journal.line("M7 beam event=%u prior=%u after=%u attempt=%u status=%u total=%u lines=%u wraps=%u frames=%u stride=%u unpack=%u left=%u right=%u mixer=%u mixerr=%u offset=%u\n",
            event,m.prior,m.after,m.attempt,m.status,m.total,m.lines,m.wraps,m.frames,
            m.stride,m.unpack,m.left,m.right,m.mixer,m.mixerR,m.offset);
        const auto *r=b.wsDetail;
        journal.line("M7 service event=%u ticks=%u end=%u checked=%u firstus=%u inactive=%u shape=%u backing=%u store=%u multi=%u resource=%u busy=%u encoded=%u retries=%u completed=%u quiet=%u\n",
            event,b.serviceTicks,b.endReason,p.verifyBytes,p.firstUs,
            Broker::read(r[0]),Broker::read(r[1]),Broker::read(r[2]),Broker::read(r[3]),Broker::read(r[4]),
            Broker::read(r[5]),Broker::read(r[6]),Broker::read(r[7]),Broker::read(r[8]),Broker::read(r[9]),b.quietTicks);
        journal.line("M7 window event=%u stores=%u matched=%u zerocopy=%u wsclear=%u wsdraw=%u passes=%u surfaces=%u screens=%u loads=%u clears=%u mixed=%u deferred=%u shaders=%u indexed=%u otherfmt=%u\n",
            event,Broker::read(b.wsStores),p.wsMatch,p.wsDirect,p.wsClear,p.wsDraw,
            Broker::read(w[0]),Broker::read(w[1]),Broker::read(w[2]),Broker::read(w[3]),Broker::read(w[4]),
            Broker::read(w[5]),Broker::read(w[6]),Broker::read(w[7]),Broker::read(w[8]),Broker::read(w[9]));
        journal.line("M7 source event=%u imported=%u check=%u direct=%u staged=%u reject=%u pinus=%u unpinus=%u verifyus=%u unmapped=%u\n",
            event,p.imports,p.verifiedSource,p.direct,p.stageFallback,p.pinReject,p.pinUs,p.unpinUs,p.verifyUs,p.unmaps);
        journal.line("M7 handoff event=%u snapshot=%u low=%u cover=%u clockmask=%u counter=%u checks=%u attempts=%u enabled=%u\n",
            event,d.copy,d.low,d.cover,d.clockMask,d.counter,d.checks,d.tries,Broker::read(d.enabled));
        journal.line("M7 dpu event=%u revision=%u proof=%u room=%u sids=%u walk=%u layout=%u fmt=%u route=%u reason=%u moves=%u hidden=%u restored=%u lost=%u targets=%u flips=%u latchus=%u\n",
            event,d.tag,d.proof,d.room,d.sids,d.walk,d.layout,d.fmt,d.mode,Broker::read(d.fail),
            Broker::read(d.moves)-initialMoves,Broker::read(d.hidden)-initialHides,Broker::read(d.restored),Broker::read(d.lost),
            p.targets,p.flips,p.latchUs);
        journal.line("M7 native event=%u draws=%u clears=%u drawtest=%u drawack=%u nativeus=%u fetchus=%u diffus=%u packus=%u\n",
            event,p.draw,p.clear,p.probeDraw,Broker::read(b.drawAck),p.nativeUs,p.readUs,p.diffUs,p.packUs);
        journal.line("M7 panel event=%u mapped=%u published=%u erases=%u traffic=%llu panelus=%u checkfill=%u checkcopy=%u cmdack=%u\n",
            event,unsigned(!!b.console),p.published,p.erases,(unsigned long long)p.panelTraffic,p.panelUs,p.testFills,p.testCopies,
            event==3 ? p.probeAck:Broker::read(b.commandAck));
        journal.line("M7 work event=%u round=%u partial=%u unchanged=%u framebytes=%llu blends=%u blendbytes=%llu softcursor=%u copies=%u fills=%u blitus=%u legacyrender=%u legacycompute=%u legacyblit=%u stageus=%u frameus=%u blendus=%u publishus=%u wallus=%u peakus=%u\n",
            event,b.round,p.partial,p.unchanged,(unsigned long long)p.frameBytes,p.blends,
            (unsigned long long)p.blendBytes,Broker::read(b.cursorFallback),p.copies,p.fills,
            p.blitUs,Broker::read(b.legacyRender),Broker::read(b.legacyCompute),Broker::read(b.legacyBlit),
            p.stageUs,p.frameUs,
            p.blendUs,p.publishUs,p.wallUs,p.wallPeak);
        journal.line("M7 access event=%u hello=%u wshello=%u polls=%u live=%u closes=%u requests=%u replies=%u checks=%u errors=%u rc=%x cursor=%u cold=%u conflict=%u invalid=%u rotated=%u failed=%u\n",
            event,Broker::read(b.handshakes),Broker::read(b.wsHello),Broker::read(b.polls),
            Broker::read(b.livePolls),Broker::read(b.closeCount),Broker::read(b.received),
            Broker::read(b.delivered),Broker::read(b.wsDelivered),Broker::read(b.errors),
            Broker::read(b.lastRC),p.cursorFrames,Broker::read(b.inactive),Broker::read(b.contention),
            Broker::read(b.badSurface),Broker::read(b.rotated),Broker::read(b.failed));
        journal.line("M7 stream event=%u begin=%u tail=%u count=%u ready=%u opened=%u ws=%u probe=%u returned=%u uploads=%u frames=%u busy=%u bytes=%llu dirty=%llu us=%u peak=%u job=%u err=%u bad=%u rp=%u wp=%u marker=%x rb=%x seen=%x wraps=%u cpu=%u\n",
            event,firstTransfer,tail,p.count,p.calibrated,Broker::read(b.clients),Broker::read(b.ws),
            p.probes,Broker::read(b.returned),p.uploads,p.frames,Broker::read(b.missed),
            (unsigned long long)p.bytes,(unsigned long long)p.dirty,p.gpuUs,p.peakUs,
            p.last,p.error,p.bad,p.rp,p.wp,p.token,p.rb,p.stamp,p.wraps,Broker::read(b.cpuFrames));
        journal.flush();
        return !journal.previousError && journal.fileID && !journal.used;
    }
    template<class T> bool recordStream(const T &t,const Broker &b,unsigned event) {
        if (!event) firstTransfer=t.render.end;
        return streamSample(b,b.p,event,t.tail);
    }
    void serve(Broker &b) {
        // Keep the service open until a real suspension, shutdown, error
        // or exhaustion of the unique command-cookie range. No idle test.
        unsigned last=0,active=0,next=100,samples=0;
        for (unsigned i=0;;i++) {
            b.serviceTicks=i;
            unsigned s=Broker::read(b.state);
            b.endReason=Broker::serviceEnd(s,Broker::read(b.suspended),Broker::read(b.terminating));
            if (b.endReason) break;
            unsigned count=Broker::read(b.completed)+Broker::read(b.dpu.moves);
            if (count!=last || s==Broker::Leased) active=i;
            last=count;
            b.quietTicks=i-active;
            if (i>=next && samples<60 && journal.offset<journal.limit-32768 &&
                b.take(Broker::Open,Broker::Leased)) {
                // Never issue filesystem I/O while holding the swap lease.
                b.harvest();
                Progress sample=b.p;
                sample.probeAck=Broker::read(b.commandAck);
                b.release();
                if (!streamSample(b,sample,3,sample.wp)) {
                    Broker::store(b.closing,1);
                    while (!b.detach()) IOSleep(2);
                    b.p.error=11;
                    return;
                }
                next=i+Broker::sampleInterval(++samples);
            }
            IOSleep(20);
        }
        Broker::store(b.closing,1);
    }
    CursorLayer *cursor() {return layer;}
    static void pauseLayer() {IOSleep(2);}
    static unsigned level() {
        uint64_t el;
        __asm__ volatile("mrs %0, CurrentEL":"=r"(el));
        return unsigned(el>>2);
    }
    static unsigned ticks() {
        uint64_t t,ns;
        clock_get_uptime(&t);
        absolutetime_to_nanoseconds(t,&ns);
        return unsigned(ns/1000);
    }
    static void delay(unsigned us) {IODelay(us);}
    static void cleanSource(const uint8_t *ptr,unsigned bytes) {
        for (uintptr_t i=uintptr_t(ptr)&~63ull;i<uintptr_t(ptr)+bytes;i+=64)
            __asm__ volatile("dc cvac, %0"::"r"(i):"memory");
        __asm__ volatile("dsb sy":::"memory");
    }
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
    template<class T> bool recordRaster(const T &t,unsigned done) {
        const auto &a=t.render;
        // First differing values are synthetic only. Never record desktop
        // content, a cursor position or a digest of a live tile.
        bool test=a.pass!=DesktopLayer;
        journal.line("M7 raster8 stage=%u op=%u index=%u done=%u why=%u begin=%u end=%u token=%x seen=%x mark=%u us=%u rp=%u wp=%u busy=%x irq=%x global=%x pipe=%x hw=%x sqe=%x checked=%u errors=%u guards=%u changed=%u at=%u want=%x got=%x rb=%x zero=%u poison=%u opaque=%u mid=%x endpx=%x limit=%x\n",
            t.stage,a.pass,a.index,done,a.why,a.begin,a.end,a.token,a.observed,a.point,a.us,
            a.rp,a.wp,a.busy,a.irq,a.global,a.pipe,a.hw,a.sqe,a.checked,a.errors,a.guards,
            a.changed,test?a.first:0,test?a.want:0,test?a.got:0,a.rb,
            test?a.zero:0,test?a.poison:0,test?a.opaque:0,test?a.middle:0,test?a.last:0,t.limit);
        if (a.pass==MetalTriangle) {
            journal.line("M7 triangle done=%u abi=1 compile=44070031 build=1e80bb6e vs=%u fs=%u ib=%u reloc=13 attrs=%x br=%x bv=%x covered=%u background=%u\n",
                         done,vsWords*4,fsWords*4,ibWords,a.programAttrs,
                         a.observed,a.rb,a.covered,a.background);
        }
        journal.flush();
        return !journal.previousError && journal.fileID && !journal.used;
    }
    template<class T> bool recordDrain(const T &t,unsigned event) {
        const auto &d=t.drain;
        journal.line("M7 drain stage=%u event=%u path=%u why=%u us=%u sqe0=%x sqe1=%x idle=%x client=%x arbiter=%x clear=%x counter=%x gx_off=%x rpmh=%x ao_busy=%x stable=%u reset=%x mismatch=%x routes=%x sync=%x banks=%x undo=%x req=%u initialack=%u redrive=%u beforedrop=%u afterack=%u heldus=%u gxreq=%x gxinit=%x gxack=%x gxclear=%x prime=%u latch=%u order=%u prepower=%u prereq=%u preack=%u postreq=%u postack=%u\n",
            t.stage,event,d.path,d.why,ticks()-d.start,d.first,d.last,d.idle,d.client,d.arbiter,
            d.clear,d.counter,d.power,d.rpmh,d.busy,d.stable,d.reset,d.mismatch,
            t.domain.routesBack,t.domain.synced,t.domain.banksBack,t.power.restoreError,
            d.request,d.initialAck,d.retry,d.beforeDrop,d.afterDrop,d.heldUs,
            d.gxRequest,d.gxInitial,d.gxAck,d.gxClear,d.prime,d.cxLatch,
            d.order,d.prePower,d.preReq,d.preAck,d.postReq,d.postAck);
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
        if (t.stage==Mapping || t.stage>=Cleanup) {
            journal.line("M7 wake round=%u ticket=%u oldfw=%u oldhfi=%u held=%u off=%u quiet=%u accepted=%u retained=%u fresh=%u\n",
                broker ? broker->round:0,t.resume,t.oldFw,t.oldHfi,t.held,t.off,t.quiet,t.accepted,t.retained,
                unsigned(t.bootResult==256 && (t.hfiResult&1) && t.acks>=5));
        }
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
            auto *sprite=cursor();
            journal.line("M7 cache8 uche=%x cche=%x ways=%x aperture=%x prior=%x limit=%x rejected=%x raster_error=%u\n",
                t.uche,t.cche,t.ways,t.aperture,t.priorLimit,t.limit,
                sprite ? __atomic_load_n(&sprite->rejected,__ATOMIC_RELAXED):0,t.render.why);
        }
        if (t.stage>=Cleanup) {
            journal.line("M7 layer attempts=%u presented=%u stale=%u skipped=%u ccu=%x\n",
                t.render.layers,t.render.presented,t.render.stale,t.render.skipped,cacheControl);
            auto *a=cursor();
            journal.line("M7 pointer plane=%u swaps=%u mapped=%u clears=%u failures=%u moves=%u captures=%u shown=%u cpu=%u waited=%u\n",
                a?a->advertised:0,a?CursorLayer::read(a->swaps):0,a?CursorLayer::read(a->maps):0,
                a?CursorLayer::read(a->clears):0,a?CursorLayer::read(a->failures):0,a?CursorLayer::read(a->motions):0,
                a?CursorLayer::read(a->captures):0,a?CursorLayer::read(a->shown):0,a?CursorLayer::read(a->cpu):0,
                a?a->warmup:0);
            journal.line("M7 recovery op=%u planned=%u confirmed=%u path=%u\n",
                t.render.pass,unsigned(t.render.pass==RecoveryCopy),unsigned(t.recoveryCheck),t.drain.path);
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
        for (unsigned i=0;layer && i<240 && !CursorLayer::read(layer->frames);i++) IOSleep(500);
        unsigned initial=layer ? CursorLayer::read(layer->frames):0;
        DesktopProgress progress{};
        journal.gpuTrial=true;
        journal.slot=broker->nextLog;
        // Reuse the exact first-boot observation, never fabricated swaps.
        if (broker->round) {initial=broker->initial;progress=broker->gate;}
        journal.line("M7 boot rev=23 session=%x evidence=%x display=%u args=%u gmu=%u sqe=%u aqe=%u\n",
                     session,facts,unsigned(display),unsigned(args),unsigned(sizeof(gmu)),
                     unsigned(sizeof(sqe)),unsigned(sizeof(aqe)));
        // A synced record precedes the wait as well as all MMIO. Leave
        // the CPU path untouched on missing frames or a missing journal.
        journal.flush();
        if (journal.previousError || !journal.fileID || journal.used) return;
        bool ready=false;
        if (display && initial && args && session && facts==M7_REQUIRED) {
            ready=progress.seconds>15 && progress.updates>=2 && progress.frames>=12;
            while (progress.seconds<75 && !ready) {
                IOSleep(1000);
                ready=progress.sample(CursorLayer::read(layer->frames));
            }
        }
        journal.line("M7 gate initial=%u frames=%u seconds=%u updates=%u enabled=%u\n",
                     initial,progress.frames,progress.seconds,progress.updates,unsigned(ready));
        journal.flush();
        if (!ready || journal.previousError || !journal.fileID || journal.used) return;
        first=ticks();
        broker->initial=initial;
        broker->gate=progress;
        broker->nextLog=journal.slot;
        if (Broker::read(broker->suspended)) return;
        if (broker->dpu.prepare && !Broker::read(broker->dpu.enabled) && !Broker::read(broker->dpu.lost))
            broker->dpu.prepare(broker->dpu.board,session);
        initialMoves=Broker::read(broker->dpu.moves);
        initialHides=Broker::read(broker->dpu.hidden);
        Wired pool;
        Trial<Device,Wired> trial(*this,pool,{gmu,sqe,aqe,sizeof(gmu),sizeof(sqe),sizeof(aqe)});
        trial.resume=broker->round && broker->wakeSession==session && broker->wakeRound==broker->round;
        broker->wakeSession=broker->wakeRound=0;
        if (broker->round && !trial.resume) return;
        bool passed=trial.run(facts);
        cleanStop=passed && trial.released && trial.restored && trial.cpStopped && trial.halted &&
            trial.slumber && trial.controlRestored && trial.drain.reset==1 && trial.drain.stable>=2 &&
            trial.domain.synced==3 && trial.domain.banksBack==3 && trial.domain.routesBack==7;
        if (cleanStop) {
            broker->wakeSession=session;
            broker->wakeRound=broker->round+1;
        }
        if (passed && layer && trial.render.presented==8)
            layer->take(CursorLayer::Closed,CursorLayer::Cached);
        IOLog("Surface M7 GPU trial pass=%u stage=%u journal=%d CPU desktop retained\n",
            unsigned(passed),trial.stopped,journal.previousError);
    }
};

} // namespace m7

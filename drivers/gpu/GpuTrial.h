// SPDX-License-Identifier: BSD-2-Clause-Patent
// Gen8 cold-start experiment. Register and message formats are described in
// docs/en/surface-m7.md. The X1E bring-up order is adapted for the X2-85.
// This path never publishes a Metal service or touches the panel.
#pragma once
#define M7_KERNEL
#include "GpuBoot.h"
#undef M7_KERNEL
#include "GpuMetal.h"
#include "GpuNative.h"
#ifdef SURFACE_TURNIP
#include "turnip/SurfaceTurnip.h"
#endif

namespace m7 {
enum Stage : unsigned {
    Evidence=1, Payload, Allocation, CommandDb, Power, Clocks, Ownership,
    Mapping, Firmware, HfiReady, Performance, Bandwidth, Core, Start, Vote,
    Graphics, Engine, Ring, Fill, Readback, Cleanup, Complete
};
enum RenderPhase : unsigned {
    NoRender, Inspect, BusReady, Program, StartCp, InitRing, InitIdle,
    CheckTarget, SubmitFill, FenceWait, FillIdle, Compare, Verified, ModeCheck, ModeReadback
};
enum CpEvent : unsigned { Entry=1, Configured, InitDone, NormalMode, BeforeFill, FillDone, StopCp };
struct CpState {
    unsigned mode=0, region=0, control=0, sqe=0, rb=0, rp=0, wp=0, irq=0, fault=0, busy=0;
};
enum DrainError : unsigned {
    DrainOk, SqeHalt, GmuIdle, BusInUse, ClientAck, ArbiterAck, BusRelease, Counter,
    SleepReply, AoBusy, GxLive, ResetCm3, Controls, Detach, Unwire, ClocksBack, DeviceFault,
    GxHalt, GxRelease
};
struct DrainState {
    unsigned start=0, path=0, why=0, first=0, last=0, idle=0;
    unsigned client=0, arbiter=0, clear=0, counter=0, power=0, rpmh=0, busy=0;
    unsigned stable=0, reset=0, mismatch=0;
    unsigned request=0, initialAck=0, retry=0, beforeDrop=0, afterDrop=0, heldUs=0;
    unsigned gxRequest=0, gxInitial=0, gxAck=0, gxClear=0;
    unsigned prime=0, cxLatch=0;
    enum : unsigned { IdleCx=1, RecoveryGx=2, GmuOnly=3 };
    unsigned order=0, prePower=0, preReq=0, preAck=0, postReq=0, postAck=0;
    bool error(DrainError code) {
        if (!why) why=code;
        return false;
    }
};

// Of the adaptive clock (Trial::adaptive).
enum : unsigned { AcdOff, AcdWanted, AcdOn, AcdRefused };
template<class IO> struct PowerState {
    IO &io;
    struct Change {unsigned reg,mask,old;};
    Change undo[40]{};
    unsigned n=0, fail=0, last=0, initial=0, pll=0;
    unsigned before[3]{}, after[3]{}, on=0, indirect=0, locked=0;
    unsigned failedValue=0, restoreError=0, hubCfg=0, gmuCfg=0;
    // GPUCC offsets in bytes. Only explicitly owned vote bits are restored
    // on shared GCC registers. The window selector is private to this code.
    static constexpr unsigned gcc=0x100000, gpll=0x200000;
    bool error(unsigned reg,unsigned value) {
        if (!fail) {fail=reg+1;failedValue=value;}
        return false;
    }
    bool set(unsigned reg,unsigned mask,unsigned value) {
        unsigned prior=io.clk(reg);
        if (prior==~0u || n>=40) return error(reg,prior);
        if (!((prior^value)&mask)) return true;
        undo[n++]={reg,mask,prior};
        io.clk(reg,(prior&~mask)|(value&mask));
        return true;
    }
    bool wait(unsigned reg,unsigned mask,unsigned expect) {
        for (unsigned k=0;k<2000;k++) {
            last=io.clk(reg);
            if (last==~0u) break;
            if ((last&mask)==expect) return true;
            io.delay(5);
        }
        return error(reg,last);
    }
    // CBCR bit zero is a request. It is not the branch's run status.
    // On the r1 Surface CXO_AON read back 0x08000000 after the request.
    static bool running(unsigned value) {
        return value!=~0u && (!(value>>31) || ((value>>28)&7)==2);
    }
    bool settle(unsigned reg,unsigned bit) {
        for (unsigned i=0;i<2000;i++) {
            last=io.clk(reg);
            if (last==~0u) break;
            if (running(last)) {
                on|=1u<<bit;
                if (!(last&1)) indirect|=1u<<bit;
                return true;
            }
            io.delay(5);
        }
        return error(reg,last);
    }
    bool branch(unsigned reg,unsigned bit) {
        return set(reg,1,1) && settle(reg,bit);
    }
    bool up() {
        if (!branch(gcc+4,0)) return false;
        initial=io.clk(0x9080);
        if (initial==~0u || (initial&2)) return error(0x9080,initial);
        if (!set(0x9080,1,0) || !wait(0x9080,0x80000001,0x80000000)) return false;
        // CB, CXO_AON and RSCC_XO_AON are a group. Issue all three votes
        // before waiting, then check the hardware state of each branch.
        constexpr unsigned critical[]={0x93a4,0x9008,0x9004};
        for (unsigned i=0;i<3;i++) {
            before[i]=io.clk(critical[i]);
            if (before[i]==~0u) return error(critical[i],before[i]);
            if (!set(critical[i],1,1)) return false;
        }
        for (unsigned i=0;i<3;i++) {
            bool ok=settle(critical[i],i+1);
            after[i]=last;
            if (!ok) return false;
        }
        return true;
    }
    bool mux(unsigned cmd,unsigned cfg) {
        if (!wait(cmd,1,0) || !set(cmd+4,0x71f,cfg)) return false;
        io.clk(cmd,last|1);
        return wait(cmd,1,0) && wait(cmd+4,0x71f,cfg);
    }
    bool clocks() {
        // 600 MHz GPLL0 / 3 for the HUB. PLL0 even output is 575 MHz.
        if (!set(gpll+0x38,1,1) || !settle(gcc+0x24,4) ||
            !mux(0x93f0,0x505)) return false;
        hubCfg=last;
        if (!branch(0x90bc,5) || !branch(0x90e4,6) ||
            !branch(gcc+0x10,7) || !branch(0x90e8,8) || !branch(0x93e8,9) ||
            !branch(0x7000,10)) return false;
        pll=io.clk(0);
        if (pll==~0u) return error(0,pll);
        if (pll&1) {
            // Leave firmware clocks alone unless their rate is already right.
            if (!(pll>>31) || (io.clk(0x10)&65535)!=59 ||
                (io.clk(0x14)&65535)!=0xe555 || (io.clk(0x18)&0x3c00)!=0x400)
                return error(0,pll);
        } else {
            unsigned ctl=io.clk(0x18), op=io.clk(4);
            if (ctl&(1u<<25)) return error(0x18,ctl);
            if (op&3u) return error(4,op);
            if (!set(0x10,~0u,0x44003b) || !set(0x14,65535,0xe555) ||
                !set(0x20,~0u,0x25c400e7) || !set(0x24,~0u,0x0a8060e0) ||
                !set(0x28,~0u,0xf51dea20) || !set(0x18,~0u,0x408) || !set(0x1c,~0u,2) ||
                !set(0,4,4) || !set(4,3,1) || !wait(0,1u<<31,1u<<31) ||
                !set(0x18,7,7) || !set(0,1,1)) return false;
        }
        if (!wait(0,0x80000001,0x80000001)) return false;
        locked=last;
        if (!mux(0x9318,0x201)) return false;
        gmuCfg=last;
        return branch(0x90d4,11);
    }
    bool down() {
        bool ok=true;
        while (n) {
            auto v=undo[--n];
            unsigned cur=io.clk(v.reg);
            if (cur==~0u) {restoreError=v.reg+1;ok=false;continue;}
            io.clk(v.reg,(cur&~v.mask)|(v.old&v.mask));
            if (v.reg==0x931c || v.reg==0x93f4) {
                unsigned cmd=io.clk(v.reg-4);
                if (cmd==~0u) {restoreError=v.reg-3;return false;}
                io.clk(v.reg-4,cmd|1);
                if (!wait(v.reg-4,1,0)) {restoreError=v.reg-3;return false;}
            }
            unsigned check=io.clk(v.reg);
            if (check==~0u || ((check^v.old)&v.mask)) {
                restoreError=v.reg+1;ok=false;
                if (v.reg==0x931c || v.reg==0x93f4) return false;
            }
        }
        return ok;
    }
};

template<class IO, class Pool> struct Trial {
    IO &io;
    Tables<Pool> mem;
    Domain<IO> domain;
    PowerState<IO> power;
    Queue q{};
    Votes votes{};
    const Images images;
    unsigned stage=0, stopped=0, elapsed=0, raw=0, reg=0, mask=0, chip=0, gmem=0, version=0;
    unsigned request=0, intr=0, rptr=0, wptr=0, cookie=0, seen=0, bad=0, gx=0;
    unsigned phase=NoRender, initialRead=0, initialWrite=0, irqMask=0, secure=0;
    unsigned sqeState=0, busy=0, checked=0, guardBad=0, fenceBad=0, firstPixel=0, lastPixel=0;
    unsigned el=0, transition=0;
    // GX-local state. Only the cold, single-owner X2-85 path reaches it.
    unsigned uche=0, cche=0, ways=0, aperture=0, priorLimit=0, limit=0;
    CpState cp{};
    DrainState drain{};
    unsigned mmuFault=0, gmuFault=0, gpuFault=0, global=0, status=0, restored=0;
    unsigned resume=0, retained=0, oldFw=0, oldHfi=0, held=0, off=0, quiet=0, accepted=0;
    // Gmu cold/warm boot sequence from X1EAdrenoGmu.cpp, eaa3489.
    // The 26C60 worker rebuilds both the DMA pool and HFI queues. Never
    // treat a sticky HFI_CTRL_STATUS as an acknowledgement of a new vote.
    bool ownership() {
        oldFw=raw=io.rd(0x1f81c);
        oldHfi=intr=io.rd(0x1f980);
        held=io.rd(0x1f800);
        if (!resume) return !oldFw && !oldHfi;
        if (held!=1 || (oldFw && oldFw!=0x100) || oldHfi>1) return false;
        for (unsigned i=0;i<2;i++) {
            unsigned powerState=io.rd(0x1f7e8),busy=io.rd(0x23b0c);
            off=powerState!=~0u && (powerState&1u);
            quiet=busy!=~0u && !(busy&(1u<<30)) && !(io.rd(0x23b05)&0x29) &&
                !(io.rd(0x1f992)&0x80800001u) && !io.rd(0x1f986) && !io.rd(0x1f984) && !io.rd(0x1f985);
            if (!off || !quiet || io.rd(0x1f800)!=1 || io.rd(0x1f81c)!=oldFw || io.rd(0x1f980)!=oldHfi)
                return false;
            io.delay(10);
        }
        retained=!!(oldFw || oldHfi);
        return true;
    }
    unsigned sub=0, bootResult=0, hfiResult=0, ao=0, priorAo=0, logIndex=0;
    unsigned txRead=0, txWrite=0, rxRead=0, rxWrite=0, elapsedAck=0, acks=0;
    FaultRecord faults[2]{};
    unsigned prevMasks[2]{}, gbif[6]{}, fal[2]{};
    unsigned prevRange=0, prevDebug=0, prevFence=0, prevCounter=0;
    bool configured=false, armed=false, controlRestored=true;
    bool firmware=false, ready=false, oob=false, engine=false, mapped=false, commands=false;
    bool otherServes=false;     // the other route runs (turnipServe): the GPU's bank is not this driver's
    unsigned initWords=0, tail=0;
    bool durable=true, cpStopped=true, slumber=true, halted=true, released=false;
    Trial(IO &bus,Pool &pool,Images files) : io(bus), mem{pool},domain{bus},power{bus},images(files) {}
    // 27.3-0.0.13. Once a client has drawn, an address without a page is one of a client's own commands or shaders, which nobody
    // inspects. It is counted and the GPU goes on, as in Linux (arm-smmu-qcom, adreno_fault_handler) and upstream eaa3489:
    // the read brought nothing, that picture is wrong, and nobody else notices. Until 27.3-0.0.12 the first one ended the service:
    // one wrong read of ControlCenter's, and the desktop never came. A submission that does not end still does.
    bool drawn=false;
    bool clientFault(const FaultRecord &f) {
        if (!nativeUp || !drawn || screen->p.error || !f.valid || f.raw&~(fsrFormat|fsrMany|fsrClient)) return false;
        if (!screen->trace.data || !screen->trace.data->stalls) return true;
        auto &log=*screen->trace.data->stalls;
        const Flight *at=flightCount ? &flights[flightHead]:nullptr;
        log.late={!at ? 254:at->scan ? 255:at->who,f.hi,f.lo,f.syndrome};
        if (!log.strays) log.first=log.late;
        log.crowds+=f.raw>>31;
        ++log.strays;
        return true;
    }
    bool memoryOK() {
        if (!mapped) return true;
        global|=domain.read(0x48);
        for (unsigned i=0;i<2;i++) {
            // 27.3-0.0.22: a vote looks here too, and on the other route the GPU's bank is the core's: turnipServe() finds a program's
            // page fault there in its next round, and goes on.
            if (i==Gfx && otherServes) continue;
            if (!domain.capture(i,mem,faults[i])) continue;
            if (i==Gfx && clientFault(faults[i])) {domain.forget(i,faults[i]);continue;}
            mmuFault|=faults[i].error();
            // Sync the first address before stopping CM3 or detaching the tables.
            durable=io.trap(stage,i,faults[i]) && durable;
        }
        return !(mmuFault|global);
    }
    bool mark(unsigned next) {
        if (!memoryOK()) return false;
        stage=next;
        durable=io.checkpoint(*this) && durable;
        return durable;
    }
    bool wait(unsigned word,unsigned bits,unsigned target,unsigned tries=2000) {
        reg=word;
        for (unsigned j=0;j<tries;j++) {
            raw=io.rd(word);
            if (raw==~0u || (!(j&31) && !memoryOK())) return false;
            if ((raw&bits)==target) return true;
            io.delay(10);
        }
        return false;
    }
    bool healthy() {
        intr=io.rd(0x1f992);
        ao=io.rd(0x23b05);
        // Watchdog, fence error, host bus error and CM3 fault.
        return !(intr&(1u<<23)) && !(ao&0x29);
    }
    void indices(const unsigned *base) {
        txRead=base[16];txWrite=base[17];rxRead=base[28];rxWrite=base[29];
    }
    // Poll only. No interrupt handler or GPU thread survives the trial.
    bool message(unsigned id,const unsigned *packetWords,unsigned n) {
        bool ok=exchange(id,packetWords,n);
        // Includes rejected packets and the slumber reply, even when cleanup
        // subsequently restores an earlier failure for the summary.
        durable=io.recordReply(*this,id) && durable;
        return ok && (durable || id==33);
    }
    bool exchange(unsigned id,const unsigned *packetWords,unsigned n) {
        auto *base=mem.at(hfi);
        unsigned begin=io.ticks();
        elapsedAck=0;
        io.invalidate(base,page*4);
        indices(base);
        request=q.send(base,id,packetWords,n);
        if (!request) return false;
        io.clean(base+1024,page);
        base[17]=q.publish;
        io.clean(base,64*2);
        io.wr(0x1f994,1);
        for (unsigned i=0;i<5000;i++) {
            elapsedAck=io.ticks()-begin;
            bool ok=healthy() && ((i&31) || memoryOK());
            io.invalidate(base,192);
            indices(base);
            if (rxWrite!=rxRead) io.invalidate(base+2048,page);
            int result=q.response(base,request,rxRead,rxWrite);
            if (!ok) {q.reason=8;return false;}
            if (result) {
                if (result>0) {
                    io.clean(base+28,4);
                    io.wr(0x1f991,1);
                    acks++;
                }
                return result>0;
            }
            if (elapsedAck>=100000) break;
            io.delay(20);
        }
        q.reason=9;
        return false;
    }
    // 27.3-0.0.3. The adaptive clock, between the tables and the start of the core
    // as Linux sends it (a6xx_hfi_enable_acd). The always-on processor has been
    // told before (GpuDriver.h). Firmware that refuses it runs as until
    // 27.3-0.0.2; no answer ends the start, and the next one leaves this out.
    unsigned acd=AcdOff, acdAcks=0;
    bool adaptive() {
        if (acd!=AcdWanted) return true;
        unsigned table[Votes::adaptiveWords], feature[4]={0,12,1,0};
        if (!votes.adaptive(table)) {acd=AcdRefused;return true;}
        if (message(11,feature,4)) {
            ++acdAcks;
            if (message(7,table,Votes::adaptiveWords)) {++acdAcks;acd=AcdOn;return true;}
        }
        acd=AcdRefused;
        auto *base=mem.at(hfi);
        if (!q.refused(base)) return false;
        io.clean(base+28,4);
        io.wr(0x1f991,1);
        return healthy();
    }
    bool stageMemory() {
        auto *display=io.liveBroker();
        if (!mem.build(display ? display->console:0,display ? display->slots:0)) return false;
        auto *base=mem.at(hfi);
        q.init(base);
        memcpy(mem.at(sqeBase),images.sq+1,images.sqSize-4);
        if (images.aqSize-4>metalBase-aqeBase) return false;
        auto *program=mem.at(metalBase);
        for (unsigned i=0;i<metalWords;i++) program[i]=metalWord(i);
        for (unsigned n=0;n<3;n++) {
            auto *data=mem.at(windowVA+n*windowStride);
            for (unsigned i=0;i<windowStride/4;i++) data[i]=windowWord(n,i);
        }
        for (unsigned n=0;n<layerSlots;n++) {
            auto *data=mem.at(layerSlot(n));
            for (unsigned i=0;i<layerStride(n)/4;i++) data[i]=layerWord(n,i);
        }
        memcpy(mem.at(aqeBase),images.aq+1,images.aqSize-4);
        auto *dst=mem.at(pixels);
        for (unsigned j=0;j<page/4;j++) dst[j]=signature;
        cookie=finish^(io.ticks()&0xffff);
        initWords=initPackets(mem.at(ring));
        // Keep the rest of the ring empty until non-secure operation is confirmed.
        if (initWords!=10) return false;
        io.clean(mem.pool.ptr(0),bytesTotal);
        return true;
    }
    bool startMicro() {
        // Reset only an unused CM3. Firmware TCM and external cache are
        // disjoint. No PCI, radio or display address enters this path.
        sub=1;
        priorAo=io.rd(0x23b05);
        if ((priorAo&0x29) || (io.rd(0x1f992)&0x80800001u) ||
            io.rd(0x1f986) || io.rd(0x1f984) || io.rd(0x1f985)) return false;
        prevMasks[0]=io.rd(0x1f993); prevMasks[1]=io.rd(0x23b06);
        fal[0]=io.rd(0x1f7ed); fal[1]=io.rd(0x1f7ec);
        if ((fal[0]|fal[1])&~1u) return false;
        for (unsigned i=0;i<4;i++) gbif[i]=io.rd(0x3c03+i);
        gbif[4]=io.rd(0x3c00); gbif[5]=io.rd(0x1f50b);
        for (unsigned word:gbif) if (word==~0u) return false;
        prevRange=io.rd(0x23b11); prevDebug=io.rd(0x1f9c8);
        prevFence=io.rd(0x23b10); prevCounter=io.rd(0x1fc10);
        if (prevRange==~0u || prevDebug==~0u || prevFence==~0u || prevCounter==~0u) return false;
        sub=2;
        io.wr(0x1f800,1);
        if (!wait(0x1f800,1,1)) return false;
        firmware=true;
        io.wr(0x1f993,~0u);
        io.wr(0x23b06,~0u);
        io.wr(0x1f7ed,1); io.wr(0x1f7ec,1);
        sub=3;
        if (!images.load([&](unsigned address,const unsigned *src,unsigned bytes) {
            if (address==code) {
                auto *dst=mem.at(code);
                memcpy(dst,src,bytes); io.clean(dst,bytes);
                return true;
            }
            unsigned off=address ? 0x1c400+(address-0x10004000)/4 : 0x1b400;
            for (unsigned i=0;i<bytes/4;i++) io.wr(off+i,src[i]);
            for (unsigned i=0;i<bytes/4;i++) {
                reg=off+i;
                if (io.rd(reg)!=src[i]) return false;
            }
            return true;
        })) return false;
        sub=4;
        version=io.rd(0x1d3f8);
        if (version!=0x50020026) return false;
        io.wr(0x1f81c,0); io.wr(0x1f801,2);
        io.wr(0x1f985,hfi); io.wr(0x1f984,1);
        io.wr(0x23b11,0x80000000u|(0x32u<<18)|0x8c0u);
        io.wr(0x1f40f,1); io.wr(0x1f400,1); io.wr(0x1f401,1);
        io.wr(0x1f82d,0x4052);
        io.wr(0x1f9ca,0x080a0000); io.wr(0x1f9c8,logBase|3);
        // X2-85 has four GBIF request ports. Configure CX before releasing
        // reset. AOP owns the power sequencer and PDC program on Gen8.
        configured=true;
        for (unsigned i=0;i<4;i++) io.wr(0x3c03+i,0x71e20);
        io.wr(0x3c00,0x20023000); io.wr(0x1f50b,0x33);
        io.wr(0x1f9c9,0);
        sub=5;
        if (!wait(0x1f81c,~0u,0) || !wait(0x1f985,~0u,hfi) ||
            !wait(0x1f984,1,1) || !wait(0x1f9ca,~0u,0x080a0000) || !healthy()) return false;
        if (!memoryOK() || !mem.verify() || !io.arm(*this)) return false;
        armed=true;
        sub=6;
        io.wr(0x1f800,0);
        bool boot=wait(0x1f81c,0x1ff,0x100,10000);
        bootResult=raw;
        if (!healthy() || !boot || !mark(HfiReady)) return false;
        sub=7;
        io.wr(0x1f986,1);
        bool started=wait(0x1f980,1,1,10000);
        hfiResult=raw;
        if (!healthy() || !started) return false;
        sub=8;
        unsigned simple[4]={0,0,0,0};
        if (!mark(Performance) || !message(15,votes.perf,votes.perfWords) ||
            !mark(Bandwidth) || !message(3,votes.bw,160) || !adaptive() ||
            !mark(Core) || !message(14,simple,2) || !mark(Start) || !message(10,simple,1))
            return false;
        ready=true;
        // rc21. A row of the table above the lowest (Votes::start) and its
        // bandwidth; up to rc20 the lowest, 310 MHz. Sent where Linux sends
        // its first vote (a6xx_gmu_set_initial_freq), before GX is on: the
        // GMU brings it up at this level.
        unsigned vote[]={0,1,votes.start(),votes.bwOf[votes.start()]};
        if (!votes.levels || !mark(Vote) || !message(30,vote,4) || !mark(Graphics)) return false;
        sub=9;
        if (!healthy() || (intr&0x80000000u)) return false;
        oob=true;
        io.wr(0x1f994,1u<<30);
        if (!wait(0x1f992,1u<<31,1u<<31,10000)) return false;
        io.wr(0x1f991,1u<<31);
        sub=10;
        bool powered=wait(0x1f7e8,3,0,10000);
        gx=raw;
        return powered && healthy();
    }
    void address(unsigned off,unsigned va) {io.wr(off,va);io.wr(off+1,0);}
    bool snapshot(unsigned event) {
        cp.mode=io.rd(0xf400);
        cp.region=io.rd(0xf802); cp.control=io.rd(0xf803);
        cp.sqe=io.rd(0x815); cp.rb=io.rd(0x802);
        cp.rp=io.rd(0x806); cp.wp=io.rd(0x807);
        cp.fault=io.rd(0x8b5); cp.irq=io.rd(0x6a); cp.busy=io.rd(0x12);
        durable=io.recordCp(*this,event) && durable;
        return durable && cp.mode<=1 && !cp.region && !cp.control && !cp.fault &&
               !(cp.irq&~1u) && cp.busy!=~0u && cp.rp==wptr && cp.wp==wptr &&
               !(cp.sqe&~3u) && (event<=Configured ? cp.sqe!=1 : cp.sqe==1) &&
               io.rd(0xf400)==cp.mode && !io.rd(0x62) && healthy() && memoryOK();
    }
    bool ringSetup() {
        return io.rd(0x800)==ring && !io.rd(0x801) && io.rd(0x816)==sqeBase && !io.rd(0x817) &&
               io.rd(0x818)==aqeBase && !io.rd(0x819) && io.rd(0x804)==shadow && !io.rd(0x805) &&
               (io.rd(0x802)&0x3f3f)==0x20c;
    }
    bool normalMode() {
        // Gen8 on the EL2 Mahua notebook profile uses no external ZAP image.
        // Only the fixed CP initialization can precede this point. Never
        // change a trusted buffer region or attempt another path on failure.
        phase=ModeCheck;
        if (!snapshot(InitDone) || cp.mode>secure || cp.busy&~1u ||
            !ringSetup() || !mem.verify() || io.level()!=2 || io.rd(0xf400)!=cp.mode ||
            io.rd(0xf802) || io.rd(0xf803) || !idle()) return false;
        phase=ModeReadback;
        if (cp.mode==1) {
            transition=1;
            io.wr(0xf400,0); // Normal graphics mode after CP_ME_INIT on this profile.
        }
        bool normal=wait(0xf400,~0u,0,100);
        return snapshot(NormalMode) && normal && !cp.mode && idle();
    }
    bool submit(unsigned tail,unsigned polls=10000,bool wrap=false) {
        if (!healthy() || !memoryOK() || io.rd(0x8b5) || (io.rd(0x6a)&~1u)) return false;
        constexpr unsigned capacity=(shadow-ring)/4;
        if (tail>=capacity || wptr>=capacity || io.rd(0x806)!=wptr || io.rd(0x807)!=wptr)
            return false;
        if (wrap) {
            // The previous RB fence and both hardware pointers must have
            // retired. Publish a single CP_NOP for the end gap together
            // with the complete new packet at offset zero, never half a job.
            if (!tail || tail%90 || tail>maxChain*90 || wptr<=capacity-90-maxPacketWords ||
                wptr>capacity-maxPacketWords || rptr!=wptr || !idle()) return false;
            unsigned *pad=mem.at(ring)+wptr;
            unsigned gap=capacity-wptr;
            pad[0]=packet(0x10,gap-1);
            memset(pad+1,0,4*(gap-1));
            io.clean(pad,gap*4);
            io.clean(mem.at(ring),tail*4);
        } else {
            if (tail<=wptr) return false;
            io.clean(mem.at(ring)+wptr,(tail-wptr)*4);
        }
        if (!ringSetup() || io.rd(0xf802) || io.rd(0xf803) || io.rd(0x62) ||
            io.rd(0xf400)!=(tail==initWords ? secure:0u)) return false;
        wptr=tail;
        io.wr(0x807,tail);
        if (!wait(0x806,~0u,tail,polls)) return false;
        rptr=raw;
        return true;
    }
    bool idle() {
        // The CX master can be busy just from polling RBBM_STATUS.
        bool ok=wait(0x12,~1u,0,10000);
        busy=raw;
        return ok && healthy() && memoryOK() && !io.rd(0x8b5) && !(io.rd(0x6a)&~1u);
    }
    static constexpr unsigned renderPipe=1u<<12;
    template<class F> bool onRenderPipe(F access) {
        // Only this worker touches GX. Never borrow a selected slice or
        // leave a host aperture selected for the global CP stop sequence.
        aperture=io.rd(0x81c);
        if (aperture) return false;
        io.wr(0x81c,renderPipe);
        bool ok=io.rd(0x81c)==renderPipe && access();
        io.wr(0x81c,0);
        aperture=io.rd(0x81c);
        return ok && !aperture;
    }
    bool initCaches() {
        aperture=io.rd(0x81c);
        if (chip!=0x44060030 || mask!=7 || gmem!=gmemBytes || aperture ||
            io.rd(0x1f7e8)&3 || !healthy()) return false;
        // The special UCHE/CCHE trap and write-through windows belong
        // above all trial IOVAs. No translation is installed for them.
        for (unsigned i=0;i<4;i++) {
            unsigned at=(i<2 ? 0xe06:0xf04)+2*(i&1);
            io.wr(at,0xfffff000);io.wr(at+1,0x1ffff);
        }
        io.wr(0x440,1);io.wr(0x5ec,1); // non-coherent linear data
        io.wr(0x10,48);io.wr(0x11,48);
        io.wr(0xe10,32);io.wr(0xe11,0x81);io.wr(0xe12,0x010240e0);
        io.wr(0xe01,0x80080000);
        io.wr(0xf01,0x1000);io.wr(0xf02,0x800);
        uche=io.rd(0xe01); cche=io.rd(0xf01); ways=io.rd(0xf02);
        if (uche!=0x80080000 || cche!=0x1000 || ways!=0x800) return false;
        io.wr(0xb600,0x10000000);io.wr(0xb602,0x06000720);
        return onRenderPipe([&]() {
            io.wr(0x8702,0x800);io.wr(0x8600,0x200000);
            io.wr(0x8f01,7);io.wr(0x8f02,0x4000);
            return true;
        });
    }
    bool configureColor() {
        // RB's local GMEM boundary is in pages, relative to the GC base.
        // Apply it only in normal mode. No LPAC or trusted buffers.
        if (phase!=Verified || !idle() || !mem.verify() || io.rd(0xf400) ||
            io.rd(0xf802) || io.rd(0xf803) || io.rd(0x1f7e8)&3) return false;
        return onRenderPipe([&]() {
            priorLimit=io.rd(0x8e09);
            if (priorLimit==~0u || priorLimit==0xdeafbead) return false;
            io.wr(0x8e09,gmemLimit);
            limit=io.rd(0x8e09);
            return limit==gmemLimit;
        });
    }
    bool runRing() {
        if (!mark(Engine)) return false;
        // A cold Gen8 can start in mode 1. An unknown mode, a live SQE,
        // a firmware-owned ring or an active trusted region vetoes the test.
        phase=Inspect;
        initialRead=io.rd(0x806); initialWrite=io.rd(0x807);
        secure=io.rd(0xf400); irqMask=io.rd(0x62);
        if (!snapshot(Entry) || cp.mode!=secure || initialRead || initialWrite || irqMask ||
            io.rd(0x800) || io.rd(0x801) || !mem.verify()) return false;
        phase=BusReady;
        io.wr(0x3c45,0);
        if (!wait(0x3c45,~0u,0)) return false;
        io.wr(0xa,0);
        if (!wait(0xa,~0u,0)) return false;
        phase=Program;
        address(0xf08,0x4000000); address(0xae10,0x4000000);
        if (!initCaches()) return false;
        address(0x816,sqeBase); address(0x818,aqeBase);
        address(0x800,ring); io.wr(0x802,0x20c);
        address(0x804,shadow); address(0x808,shadow+64);
        if (!snapshot(Configured) || cp.mode!=secure || !ringSetup()) return false;
        phase=StartCp;
        engine=true;
        io.wr(0x815,1);
        sqeState=io.rd(0x815);
        if ((sqeState&3)!=1) return false;
        phase=InitRing;
        if (!mark(Ring) || !submit(initWords)) return false;
        phase=InitIdle;
        if (!idle() || !normalMode()) return false;
        phase=CheckTarget;
        if (!mark(Fill)) return false;
        if (!snapshot(BeforeFill) || cp.mode || !ringSetup() || !mem.verify()) return false;
        auto *dst=mem.at(pixels), *done=mem.at(fence);
        io.invalidate(dst,2*page);
        for (unsigned i=0;i<page/4;i++) if (done[i] || dst[i]!=signature) return false;
        phase=SubmitFill;
        tail=initWords+testPackets(mem.at(ring)+initWords,cookie);
        if (tail!=277 || !submit(tail)) return false;
        phase=FenceWait;
        for (unsigned i=0;i<5000;i++) {
            if (!(i&31) && (!healthy() || !memoryOK())) return false;
            io.invalidate(done,64);
            seen=*reinterpret_cast<volatile unsigned *>(done);
            if (seen==cookie) break;
            io.delay(10);
        }
        if (seen!=cookie) return false;
        phase=FillIdle;
        if (!idle()) return false;
        phase=Compare;
        if (!mark(Readback)) return false;
        io.invalidate(dst,2*page);
        seen=done[0];
        firstPixel=dst[0]; lastPixel=dst[count-1];
        for (;checked<count;checked++) bad+=dst[checked]!=color;
        for (unsigned i=count;i<page/4;i++) guardBad+=dst[i]!=signature;
        for (unsigned i=1;i<page/4;i++) fenceBad+=done[i]!=0;
        if (!snapshot(FillDone) || cp.mode || seen!=cookie || bad || guardBad || fenceBad) return false;
        phase=Verified;
        return true;
    }
    Raster render{};
    bool logRaster(unsigned done) {
        durable=io.recordRaster(*this,done) && durable;
        return durable || render.fail(LostJournal);
    }
    bool graphicsOK(bool requireColor=true) {
        auto &a=render;
        a.rp=io.rd(0x806);a.wp=io.rd(0x807);
        a.busy=io.rd(0x12);a.irq=io.rd(0x6a);
        a.global=io.rd(0x8b5);
        if (io.rd(0x1f7e8)&3 || !onRenderPipe([&]() {
            a.pipe=io.rd(0x8b7);a.hw=io.rd(0x8b3);a.sqe=io.rd(0x8bb);
            if (requireColor) limit=io.rd(0x8e09);
            return !requireColor || limit==gmemLimit;
        })) return false;
        return a.rp==wptr && a.wp==wptr && !(a.busy&~1u) && !(a.irq&~1u) &&
            !a.global && !a.pipe && !a.hw && a.sqe!=~0u && io.rd(0x815)==1 &&
            !io.rd(0x62) && !io.rd(0xf400) && !io.rd(0xf802) && !io.rd(0xf803) &&
            ringSetup() && healthy() && memoryOK();
    }
    bool rasterPass(unsigned op,CursorLayer *live) {
        auto &a=render;
        unsigned layers=a.layers,presented=a.presented,stale=a.stale,skipped=a.skipped;
        a={};a.layers=layers;a.presented=presented;a.stale=stale;a.skipped=skipped;
        a.pass=op;a.index=op==DesktopLayer ? ++a.layers:0;
        a.begin=wptr;
        a.token=cookie^(0x51000000u|(op<<16)|a.index);
        const bool metal=op==MetalTriangle;
        if (gmem!=gmemBytes || (op==DesktopLayer)!=bool(live) ||
            a.begin+maxPacketWords>(shadow-ring)/4 || !mem.verify() || !graphicsOK())
            return a.fail(BadInput);
        if (metal) {
            io.invalidate(mem.at(metalBase),ring-metalBase);
            a.changed=checkMetal(mem.at(metalBase));
            a.programAttrs=mem.attrs(Gfx,snapIB);
            if (a.changed || a.programAttrs!=metalReadOnly) return a.fail(ChangedSource);
        }
        auto *done=mem.at(fence),*out=mem.at(target),*src=mem.at(texture);
        io.invalidate(done,rasterEnd-fence);
        if (done[0]!=cookie) return a.fail(BadInput);
        for (unsigned k=0;k<tileCount;k++) {
            if (op==TextureCopy && out[k]!=pattern(k)) return a.fail(BadInput);
            if (op==AlphaOver && (out[k]!=pattern(k) || src[k]!=pattern(k))) return a.fail(BadInput);
            if (live) {out[k]=live->bg[k];src[k]=live->fg[k];}
            else if (metal || op==Rectangles) {out[k]=signature;src[k]=~signature;}
            else if (op==Swatches) {out[k]=signature;src[k]=swatch(k);}
            else if (op==RecoveryCopy) {out[k]=signature;src[k]=recoveryInput(k);}
            else if (op==TextureCopy) src[k]=~signature;
            else if (op==AlphaOver) src[k]=alphaPattern(k);
        }
        for (unsigned i=0;i<page/4;i++)
            mem.at(guard0)[i]=mem.at(guard1)[i]=mem.at(guard2)[i]=signature;
        done[16]=done[32]=done[48]=0;
        io.clean(done,rasterEnd-fence);
        BlitStream stream{mem.at(ring)+a.begin,maxPacketWords};
        unsigned words=metal ? metalCommands(stream,a.token):stream.build(op,a.token);
        if (!words) return a.fail(BadStream);
        a.end=a.begin+words;
        if (!logRaster(0)) return false;
        unsigned start=io.ticks();
        if (!graphicsOK()) return a.fail(ChangedState);
        tail=a.end;
        bool sent=submit(tail);
        if (!sent) a.fail(BadSubmit);
        for (unsigned i=0;i<5000;i++) {
            io.invalidate(done,256);
            auto *v=reinterpret_cast<volatile unsigned *>(done);
            a.observed=v[16];a.point=v[32];a.rb=v[48];
            if (!sent || (a.observed==a.token && a.rb==a.token && a.point==3)) break;
            if (!(i&31) && (!healthy() || !memoryOK())) break;
            io.delay(10);
        }
        if (a.observed!=a.token || a.rb!=a.token || a.point!=3) a.fail(FenceTimeout);
        if (sent && !idle()) a.fail(ActiveEngine);
        if (!graphicsOK()) a.fail(ChangedState);
        a.us=io.ticks()-start;
        if (a.why) return false;
        io.invalidate(mem.at(pixels),rasterEnd-pixels);
        a.guards+=done[16]!=a.token || done[32]!=3 || done[48]!=a.token;
        for (unsigned i=0;i<page/4;i++) {
            if (i!=16 && i!=32 && i!=48) a.guards+=done[i]!=(i ? 0:cookie);
            a.guards+=mem.at(pixels)[i]!=(i<count ? color:signature);
            a.guards+=mem.at(guard0)[i]!=signature;
            a.guards+=mem.at(guard1)[i]!=signature;
            a.guards+=mem.at(guard2)[i]!=signature;
        }
        if (metal) {
            io.invalidate(mem.at(metalBase),ring-metalBase);
            a.changed+=checkMetal(mem.at(metalBase));
        }
        for (unsigned k=0;k<tileCount;k++) {
            unsigned original=live ? live->fg[k]:(metal || op==Rectangles) ? ~signature:
                              op==RecoveryCopy ? recoveryInput(k):
                              op==Swatches ? swatch(k):op==TextureCopy ? pattern(k):alphaPattern(k);
            unsigned bg=live ? live->bg[k]:pattern(k);
            unsigned want=metal ? trianglePixel(k):(op==AlphaOver || live) ? CursorLayer::over(original,bg):bg;
            unsigned got=op==TextureCopy ? src[k]:out[k];
            if (metal) {a.covered+=got==face; a.background+=got==clearBG;}
            if (!live) {
                a.zero+=!got;a.opaque+=(got>>24)==255;
                a.poison+=got==(op==TextureCopy ? ~signature:signature);
                if (k==32*tileSide+32) a.middle=got;
                if (k==tileCount-1) a.last=got;
            }
            a.changed+=(op==TextureCopy ? out[k]:src[k])!=original;
            if (got!=want) {
                if (!a.errors && !live) {a.first=k;a.want=want;a.got=got;}
                a.errors++;
            }
            a.checked++;
            if (live) live->image[k]=got;
        }
        if (a.guards) return a.fail(DamagedGuard);
        if (a.changed) return a.fail(ChangedSource);
        if (!mem.verify() || !graphicsOK()) return a.fail(ChangedState);
        return !a.errors || a.fail(WrongPixels);
    }
    // A comparison failure alone is not a GPU hang. Recheck *both*
    // completions, pointers, mode and the DMA domain before retry or idle
    // shutdown. No retries on faults, guard damage or missing progress.
    bool completedMismatch() {
        auto &a=render;
        if (!durable || phase!=Verified || a.why!=WrongPixels || a.checked!=tileCount ||
            !a.errors || a.guards || a.changed || !a.token || a.observed!=a.token ||
            a.rb!=a.token || a.point!=3 || tail!=a.end || wptr!=tail || seen!=cookie ||
            !graphicsOK() || !mem.verify()) return false;
        auto *done=mem.at(fence);
        io.invalidate(done,256);
        return done[0]==cookie && done[16]==a.token && done[32]==3 && done[48]==a.token;
    }
    bool idleBeforeDraw() {
        // Configuration failed before a single blit was submitted. Only
        // the earlier CP fill can be outstanding. Prove that it is complete
        // without depending on a working color buffer.
        if (!durable || phase!=Verified || render.pass || render.why!=ChangedState ||
            tail!=277 || checked!=count || bad || guardBad || fenceBad || !cookie ||
            !graphicsOK(false) || !mem.verify()) return false;
        auto *done=mem.at(fence);
        io.invalidate(done,page);
        if (done[0]!=cookie) return false;
        for (unsigned i=1;i<page/4;i++) if (done[i]) return false;
        return true;
    }
    bool recoveryCheck=false;
    bool checkRecovery() {
        // Do not alter a live cursor or the CPU comparison. Submit a real
        // texture copy after the display mailbox has been closed. Only
        // this specific one-pixel failure is eligible for trial success.
        bool ok=rasterPass(RecoveryCopy,nullptr);
        if (!logRaster(1) || ok) return false;
        recoveryCheck=render.why==WrongPixels && render.errors==1 && !render.first &&
            render.want==scene[0].rgba && render.got==recoveryColor && render.opaque==tileCount &&
            !render.poison && !render.zero && completedMismatch();
        return recoveryCheck;
    }
    Broker *screen=nullptr;
    FrameSource heldSource{};
    const uint8_t *readback=nullptr;
    bool probing=false,fastRead=false;
    unsigned importAttr() const {return fastRead ? snoopReadOnly:metalReadOnly;}
    bool wbBank() {
        return domain.banks==2 && (domain.read(0x1000)&0x3f300)==0x1f300 &&
               (domain.read(domain.cb+0x38)&0xffff)==0xff44;
    }
    // Read direction only. X1E's OwnedCoherent bit is not a Surface
    // contract. Use paired negative controls instead of borrowing EL2 PMU
    // counters from XNU. Also test the case where both leaf types
    // snoop, as in Snapintosh 940eeb9 compat/adreno-coherent.h.
    static constexpr unsigned witnessBytes=256*1024, witnessAttempts=3;
    static unsigned before(unsigned i) {return 0x11ac7703u+i*0x1050107u;}
    static unsigned delta(unsigned round) {return round ? 0x59533b37u:0xa6347f1du;}
    static void dirty(unsigned *src,unsigned round) {
        // One word per 64-byte line. Adjacent WB and NC pages see the
        // same store sequence. Avoid streaming full-line stores.
        for (unsigned i=round*7;i<witnessBytes/4;i+=16)
            static_cast<volatile unsigned *>(src)[i]=before(i)^delta(round);
    }
    // Bound the chain to 64 KiB of our own wired calibration allocation.
    // A 1024-element full-period permutation follows one dependent word
    // per cache line, alternating page classes. Never index outside it,
    // even on an unexpected value. No registers or PMU settings change.
    static unsigned chase(const volatile unsigned *src,unsigned lane,unsigned mask) {
        unsigned n=0,bad=0;
        for (unsigned i=0;i<1024;i++) {
            unsigned pos=n*16+lane;
            unsigned diff=src[pos]^(before(pos)^mask);
            bad|=diff;
            n=(5*n+1+diff)&1023;
        }
        return bad|n;
    }
    unsigned measureLines(const unsigned *src,unsigned k,unsigned mask,unsigned phase) {
        io.sourceBarrier();
        unsigned start=io.witnessTime(phase);
        unsigned bad=chase(src,7*k,mask);
        io.sourceBarrier();
        unsigned duration=io.witnessTime(phase)-start;
        return bad || duration>1000000 ? 0:duration;
    }
    // Calibrate on the same physical lines immediately before each draw.
    // Use the faster cold pass, the slower hot pass and an independent
    // measurement after the GPU fence. Reject preemption and weak contrast.
    static bool resident(unsigned cold,unsigned hot,unsigned after) {
        return cold>=20000 && cold<=500000 && hot>=500 && after>=500 &&
               hot<=cold/3 && after<=cold/2;
    }
    bool measureRead() {
        if (!io.canWitness() || !mem.reserve || !mem.scan || !wbBank()) return true;
        auto &p=screen->p;
        auto *src=mem.at(sourceVA);
        unsigned begin=io.ticks();
        probing=true;
        bool passed=true,warm=false;
        for (unsigned attempt=0;;attempt++) {
            passed=true;
            for (unsigned k=0;k<2;k++) {
                unsigned last=p.controlStale;
                if (!idle() || !graphicsOK() || !mem.witnessPages(k) || !publishLeaves()) {p.error=15;return false;}
                if (!transfer(Calibration,{panelWidth,panelHeight})) return false;
                if (p.controlStale-last<witnessBytes/256 || p.wbStale || p.unexpected) passed=false;
                mem.clearSource();
                if (!publishLeaves()) {p.error=16;return false;}
                for (unsigned i=0;i<witnessBytes/4;i++) src[i]=before(i);
                io.clean(src,witnessBytes);
            }
            // No inference from a mix of unexplained partial controls. Two
            // fully matching jobs need two independent residency witnesses.
            warm=!p.controlStale && !p.wbStale && !p.unexpected && p.resident==3;
            // A witness is one read of a few microseconds, and an interrupt
            // in it looks like a line that was not resident (rc3, Surface:
            // after0 24 µs against 22 µs allowed). So both rounds run again,
            // with the same thresholds, and only while every byte of the
            // controls matched. Each attempt stands alone.
            if (passed || warm || p.controlStale || p.wbStale || p.unexpected ||
                attempt+1==witnessAttempts) break;
            p.resident=0;
        }
        probing=false;
        p.trialUs=io.ticks()-begin;
        p.method=passed ? 1:warm ? 2:0;
        p.proven=p.method!=0;
        return true;
    }
    void releaseSource() {
        if (heldSource.memory) heldSource.drop(heldSource.memory);
        heldSource={};readback=nullptr;fastRead=false;
        if (released) for (unsigned i=0;i<LayerWindows;i++) if (layers[i].memory) dropLayer(i);
    }
    bool publishLeaves() {
        io.clean(mem.leaves(),mem.regions*page);
        return domain.sync(domain.cb) && memoryOK();
    }
    bool pinFrame(const FrameSource &src,const uint8_t *pixels) {
        auto &p=screen->p;
        unsigned begin=io.ticks();
        if (!src.hold || !src.drop || !src.memory || !src.segment || !pixels ||
            !mem.reserve || (src.offset&(page-1)) || !src.hold(src.memory)) {
            p.pinReject=1;
            return false;
        }
        if (heldSource.memory || !steady()) {
            src.drop(src.memory);
            p.error=14;
            return false;
        }
        heldSource=src;
        unsigned held=io.ticks(),segments=0;
        // rc22. The native route has no ticket that says who drew the surface
        // (drawFrame), so until rc21 all 22 MB were cleaned from the caches
        // for every frame: 3.7 ms of each on the Surface. There the client
        // draws into these pages through the caches (rc14) and the same read
        // sees them: from the second frame, which is compared once.
        fastRead=p.proven && (src.layout==1 || src.layout==2) && wbBank() &&
                 (screen->onNative() ? p.verifiedSource && !nativeView().snoopOff:
                                       screen->drawFrame && (!p.indexChecked || p.verifiedWB));
        unsigned reason=mem.mapSource(src,&segments,fastRead);
        unsigned mapped=io.ticks();
        if (reason) {
            p.pinReject=reason;
            mem.clearSource();
            if (!publishLeaves() || reason==2 || reason==4) p.error=15;
            else releaseSource();
            return false;
        }
        // First coherent frame is still compared in the private buffer.
        // Keep full maintenance for different formats, unproved paths,
        // GPU writes and every translation page. No CPU attribute changes.
        if (fastRead) io.sourceBarrier();
        else io.cleanSource(pixels,panelBytes);
        unsigned clean=io.ticks();
        if (!publishLeaves()) {p.error=15;return false;}
        unsigned synced=io.ticks();
        readback=pixels;
        if (fastRead) ++p.cached; else ++p.cleaned;
        ++p.pinSamples;
        p.pinSegments+=segments;
        p.holdUs+=held-begin;
        p.mapUs+=mapped-held;
        p.cleanUs+=clean-mapped;
        p.syncUs+=synced-clean;
        if (mapped-held>p.maxMap) p.maxMap=mapped-held;
        if (clean-mapped>p.maxClean) p.maxClean=clean-mapped;
        p.pinUs+=synced-begin;
        return true;
    }
    bool unpinFrame() {
        auto &p=screen->p;
        unsigned begin=io.ticks();
        if (!heldSource.memory || !steady()) {p.error=16;return false;}
        mem.clearSource();
        if (!publishLeaves()) {p.error=16;return false;}
        releaseSource();
        ++p.unmaps;
        p.unpinUs+=io.ticks()-begin;
        return true;
    }
    // Images of a layer request. The pages stay wired until the window is
    // empty again and the translation is gone. On any doubt they are kept
    // until shutdown, like the display's.
    FrameSource layers[LayerWindows]{};
    bool publishTable(void *table,unsigned bytes) {
        io.clean(table,bytes);
        return domain.sync(domain.cb) && memoryOK();
    }
    // Never replace one valid table by another without an invalid one between.
    bool routeSource(bool image) {
        return publishTable(mem.linkSource(false,false),page) && publishTable(mem.linkSource(true,image),page);
    }
    bool placeLayer(unsigned window,const FrameSource &src,unsigned bytes) {
        auto &p=screen->p;
        if (window>=LayerWindows || p.error || !p.proven || !mem.reserve || !wbBank() ||
            layers[window].memory || heldSource.memory || readback || !src.hold || !src.drop || !src.memory) return false;
        if (nativeDrain() || !idle() || !graphicsOK()) {p.error=14;return false;}
        if (!src.hold(src.memory)) return false;
        layers[window]=src;
        const unsigned why=mem.mapWindow(window,src,bytes);
        if (why) {
            mem.clearWindow(window);
            if (!publishTable(mem.leaves(window),mem.regions*page) || why==2 || why==4) p.error=15;
            else dropLayer(window);
            return false;
        }
        // The same snooped read as a verified display frame. A store goes to
        // memory. Its owner writes back and drops its own lines around it.
        io.sourceBarrier();
        if (!publishTable(mem.leaves(window),mem.regions*page) ||
            (window==ImageWindow && !routeSource(true))) {p.error=15;return false;}
        return true;
    }
    bool liftLayer(unsigned window) {
        auto &p=screen->p;
        if (window>=LayerWindows || !layers[window].memory) return false;
        if (nativeDrain() || !idle() || !graphicsOK() || (window==ImageWindow && !routeSource(false))) {p.error=16;return false;}
        mem.clearWindow(window);
        if (!publishTable(mem.leaves(window),mem.regions*page)) {p.error=16;return false;}
        dropLayer(window);
        return true;
    }
    void dropLayer(unsigned window) {
        layers[window].drop(layers[window].memory);
        layers[window]={};
    }
    static_assert(2*maxPacketWords+90 < (shadow-ring)/4);
    // The bytes of the private result that a layer job may read or write.
    template<class F> void layerWindow(Shape shape,const F &f) {
        const auto &span=screen->span;
        const unsigned row=packedRow<<(shape.x>>1&1),rows=shape.bytes()/row;
        auto *start=reinterpret_cast<uint8_t *>(mem.at(resultVA));
        if (!span.bytes || span.bytes==row) f(start,row*rows,row*rows,1u);
        else f(start+span.left,row,span.bytes,rows);
    }
    bool transfer(Job job,Shape shape) {
        if (!screen || !shape.valid(job)) return false;
        auto &p=screen->p;
        auto fail=[&](unsigned why) {
            p.error=why;
            p.rp=io.rd(0x806);p.wp=io.rd(0x807);
            return false;
        };
        if (nativeDrain()) return false;
        const unsigned bytes=shape.bytes();
        auto *src=mem.at(sourceVA), *dst=mem.at(resultVA), *done=mem.at(fence);
        const bool move=job==LayerLoad || job==LayerStore || job==LayerFill;
        const bool layerImage=job==LayerDraw && screen->span.imported;
        if (!p.calibrated && job!=Calibration) return fail(1);
        if (p.count>=maxTransfers || !graphicsOK() || wptr!=tail ||
            wptr+maxPacketWords>(shadow-ring)/4 || mem.attrs(Gfx,sourceVA)!=(layerImage ? snoopReadOnly:metalReadOnly) ||
            bool(layers[ImageWindow].memory)!=layerImage || mem.attrs(Gfx,resultVA)!=sharedPage) return fail(1);
        // No page descriptor, user pointer, or arbitrary dword enters the
        // stream. Only a blend loads its destination. Retain the input
        // background in the unused portion of the private staging area.
        const bool blend=job==CursorOver,fill=job==BufferFill || job==MetalClear;
        const bool draw=job==MetalDraw, scan=job==ScanA || job==ScanB;
        const bool layer=job==LayerDraw;
        const bool indexed=screen->drawFrame && readback && (scan || job==WindowFrame);
        unsigned package=job==ScanA ? 1:job==ScanB ? 2:0;
        if (probing && (job!=Calibration || readback || bytes!=panelBytes ||
            p.tests>=2*witnessAttempts || !intactWindow(mem.at(windowVA),0))) return fail(13);
        if (indexed && (bytes!=panelBytes || (!mem.scan && scan) ||
            (scan && !p.indexChecked) || mem.attrs(Gfx,importVA)!=importAttr() ||
            mem.attrs(Gfx,importVA+panelBytes-page)!=importAttr() ||
            mem.attrs(Gfx,windowVA+package*windowStride)!=metalReadOnly ||
            !intactWindow(mem.at(windowVA+package*windowStride),package))) return fail(13);
        const unsigned color=fill ? src[0]:0;
        const bool panel=job==Publish || job==Erase;
        if (layer) {
            auto *base=mem.at(layerSlot(shape.x));
            if (readback || screen->uniforms!=mem.at(uniformVA) ||
                mem.attrs(Gfx,uniformVA)!=metalReadOnly ||
                mem.attrs(Gfx,layerSlot(shape.x))!=metalReadOnly ||
                !intactLayer(base,shape.x)) return fail(13);
            // Inputs are only written by the CPU, so cleaning is enough. The
            // command is LOAD/STORE and stays inside its scissor. Between two
            // jobs of a batch the CPU never touches the result, so clean its
            // window once before the first and drop it once after the last.
            // Upstream does the same for a resource of a whole submission
            // (Snapintosh 940eeb9 adreno-resource-tail.h).
            io.cleanSource(reinterpret_cast<const uint8_t *>(screen->uniforms),page);
            if (screen->span.source) io.cleanSource(reinterpret_cast<const uint8_t *>(src),shape.layerSourceBytes());
            if (screen->span.enter) layerWindow(shape,[&](uint8_t *p,unsigned row,unsigned n,unsigned rows) {
                io.cleanRows(p,row,n,rows);
            });
        } else if (move) {
            // Neither side is touched by the CPU. See placeLayer().
            const unsigned window=job==LayerStore ? ExportWindow:ImportWindow,va=job==LayerStore ? exportVA:importVA;
            // Only the pages of the rows it moves are mapped.
            const unsigned first=(shape.y*shape.w*4)&~(page-1),last=((shape.y+shape.visibleH)*shape.w*4-1)&~(page-1);
            if (readback || heldSource.memory || (job!=LayerFill && (!layers[window].memory ||
                mem.attrs(Gfx,va+first)!=(job==LayerStore ? sharedPage:snoopReadOnly) || mem.attrs(Gfx,va+last)!=mem.attrs(Gfx,va+first))))
                return fail(12);
        } else if (scan) {
            const unsigned slot=job==ScanA ? 0:1;
            if (!mem.scan || mem.scan!=screen->dpu.base || screen->dpu.slot==slot+1 ||
                mem.descriptor(Gfx,flipVA+slot*flipStep)!=((mem.scan+slot*panelBytes)|panelXN|sharedPage))
                return fail(12);
            if (!readback) io.clean(src,bytes);
        } else if (draw) {
            if (checkMetal(mem.at(metalBase))) return fail(13);
            memset(mem.at(target),0,tileBytes);
            for (unsigned i=0;i<page/4;i++)
                mem.at(guard0)[i]=mem.at(guard1)[i]=mem.at(guard2)[i]=signature;
            io.clean(mem.at(guard0),rasterEnd-guard0);
        } else if (panel) {
            if (!mem.console || mem.console!=screen->console ||
                mem.descriptor(Gfx,panelVA)!= (mem.console|panelXN|sharedPage) ||
                mem.descriptor(Gfx,panelVA+panelBytes-page)!=
                    ((mem.console+panelBytes-page)|panelXN|sharedPage)) return fail(12);
            if (job==Erase) io.clean(src,bytes);
        } else {
            if (probing) memset(dst,0,bytes);
            if (blend) memcpy(src+bytes/4,dst,bytes);
            else if (fill) dst[0]=dst[bytes/4-1]=~color;
            else if (!probing && !readback && (job!=WindowFrame || !p.frames))
                for (unsigned i=0;i<bytes/4;i++) dst[i]=~src[i];
            if (bytes<panelBytes) dst[bytes/4]=signature;
            if (!fill && !readback && !probing) io.clean(src,bytes);
            io.clean(dst,bytes+(bytes<panelBytes ? 64:0));
        }
        io.invalidate(done,256);
        if (done[0]!=cookie) return fail(2);
        done[16]=done[32]=done[48]=0;
        io.clean(done,256);
        p.token=cookie^(0x3d000000u|unsigned(p.count+1));
        bool wrap=wptr+90+maxPacketWords>(shadow-ring)/4;
        unsigned start=wrap ? 0:wptr;
        if (wrap && (!mem.verify() || !idle() || rptr!=wptr)) return fail(10);
        BlitStream stream{mem.at(ring)+start,maxPacketWords};
        unsigned pass=job==ScanA ? RenderA:job==ScanB ? RenderB:job==Publish ? PresentPanel:job==Erase ? RestorePanel:
                      job==LayerLoad ? LoadLayer:job==LayerStore ? StoreLayer:job==LayerFill ? FillLayer:blend ? LiveBlend:fill ? LiveFill:TextureCopy;
        if (draw || indexed || layer || probing) {
            // Fixed ring slots keep rollover and recovery independent of
            // the operation. CP_NOP pad precedes the pinned SnapMetal IB.
            constexpr unsigned pad=90-triangleWords;
            stream.word(packet(0x10,pad-1));
            while (stream.n<pad) stream.word(0);
            BlitStream tri{stream.dst+pad,triangleWords};
            if (metalCommands(tri,p.token,(indexed || probing) ? package+1:0,layer ? shape.x+1:0)!=triangleWords) return fail(3);
        } else if (stream.build(pass,p.token,shape,move ? screen->span.color:color,readback!=nullptr)!=90) return fail(3);
        if (probing) {
            unsigned k=p.tests&1;
            for (unsigned i=0;i<2;i++) {
                io.clean(src,65536);
                unsigned t=measureLines(src,k,0,0);
                if (!i || t<p.coldNs[k]) p.coldNs[k]=t;
            }
            dirty(src,k);
            // Re-dirty the measured set last. These writes change the
            // value seen by both page classes, including the WB leaves.
            for (unsigned i=k*7;i<65536/4;i+=16)
                static_cast<volatile unsigned *>(src)[i]=before(i)^delta(k);
            unsigned t=measureLines(src,k,delta(k),1);
            unsigned u=measureLines(src,k,delta(k),1);
            p.hotNs[k]=t && u ? (t>u ? t:u):0;
            io.sourceBarrier();
        }
        unsigned begin=io.ticks();
        ++p.count;p.last=unsigned(job);
        tail=start+90;
        if (!submit(tail,2000,wrap)) return fail(4);
        if (wrap) ++p.wraps;
        // programBudget bounds the work of a traced shader, not its duration.
        const unsigned polls=layer && shape.x>=4 ? 10000:2000;
        for (unsigned i=0;i<polls;i++) {
            io.invalidate(done,256);
            auto *v=reinterpret_cast<volatile unsigned *>(done);
            p.stamp=v[16];p.rb=v[48];
            if (p.stamp==p.token && p.rb==p.token && v[32]==3) break;
            if (!(i&31) && (!healthy() || !memoryOK())) return fail(5);
            // Do not round a short draw up to the next ten microseconds.
            io.delay(layer && i<64 ? 2:10);
        }
        if (p.stamp!=p.token || p.rb!=p.token || done[32]!=3 || done[0]!=cookie) return fail(6);
        if (!idle() || !graphicsOK()) return fail(7);
        unsigned us=io.ticks()-begin;
        if (probing) {
            unsigned k=p.tests&1;
            p.afterNs[k]=measureLines(src,k,delta(k),2);
            if (resident(p.coldNs[k],p.hotNs[k],p.afterNs[k])) p.resident|=1u<<k;
        }
        p.gpuUs+=us;
        if (blend) p.blendUs+=us;
        if (job==BufferCopy || job==BufferFill) p.blitUs+=us;
        if (draw || layer || job==MetalClear) p.nativeUs+=us;
        if (layer) p.layerTime+=us;
        if (job==WindowFrame || scan) p.frameUs+=us;
        if (p.peakUs<us) p.peakUs=us;
        p.rp=rptr;p.wp=wptr;
        if (indexed) {
            ++p.indexed; p.indexUs+=us;
        }
        if (layer) {
            if (screen->span.leave) layerWindow(shape,[&](uint8_t *p,unsigned row,unsigned n,unsigned rows) {
                io.invalidateRows(p,row,n,rows);
            });
            if (!intactLayer(mem.at(layerSlot(shape.x)),shape.x)) return fail(13);
            p.bytes+=bytes;
            return true;
        }
        if (move) {
            p.bytes+=shape.visibleW*shape.visibleH*4;
            p.directBytes+=shape.visibleW*shape.visibleH*4;p.directUs+=us;
            return true;
        }
        if (scan) {p.bytes+=bytes;return true;}
        if (draw) {
            io.invalidate(mem.at(guard0),rasterEnd-guard0);
            if (checkMetal(mem.at(metalBase))) return fail(13);
            for (unsigned i=0;i<page/4;i++)
                if (mem.at(guard0)[i]!=signature || mem.at(guard1)[i]!=signature ||
                    mem.at(guard2)[i]!=signature) return fail(8);
            auto *image=mem.at(target);
            for (unsigned i=0;i<tileCount;i++) if (image[i]!=trianglePixel(i)) {
                ++p.bad;return fail(9);
            }
            memcpy(dst,image,tileBytes);p.bytes+=tileBytes;
            return true;
        }
        if (panel) {
            // The scanout is write-only. Record fence completion separately
            // from the private byte-for-byte render comparison.
            p.bytes+=shape.visibleW*shape.visibleH*4;
            p.panelUs+=us;
            return true;
        }
        io.invalidate(dst,bytes+(bytes<panelBytes ? 64:0));
        if (probing) {
            for (unsigned i=0;i<panelBytes/4;i++) {
                if (dst[i]==src[i]) continue;
                if (i>=witnessBytes/4 || i%16!=(p.tests&1)*7 || dst[i]!=before(i)) ++p.unexpected;
                else if (mem.witnessWB(i/(page/4),p.tests&1)) ++p.wbStale;
                else ++p.controlStale;
            }
            ++p.tests;p.bytes+=bytes;
            return true;
        }
        if (bytes<panelBytes && dst[bytes/4]!=signature) return fail(8);
        if (blend) {
            // Verify every pixel on first use, then a rotating sample.
            // UNORM blending can differ by one LSB at a rounding boundary.
            const unsigned pixels=bytes/4;
            const unsigned checks=p.blends ? 32:pixels;
            for (unsigned i=0;i<checks;i++) {
                unsigned k=p.blends ? (i*2053u+p.count*103u)%pixels:i;
                unsigned expected=CursorLayer::over(src[k],src[pixels+k]);
                bool ok=(dst[k]>>24)==255;
                for (unsigned c=0;c<24;c+=8) {
                    unsigned a=(expected>>c)&255,b=(dst[k]>>c)&255;
                    if (a>b+1 || b>a+1) ok=false;
                }
                if (!ok) {++p.bad;return fail(9);}
            }
        } else if (fill) {
            for (unsigned i=0;i<bytes/4;i++) if (dst[i]!=color) {++p.bad;return fail(9);}
        } else if (readback) {
            if (job!=WindowFrame || bytes!=panelBytes) return fail(17);
            if (!p.verifiedSource || (indexed && !p.indexChecked) || (fastRead && !p.verifiedWB)) {
                unsigned begin=io.ticks();
                if (!samePanel(readback,reinterpret_cast<const uint8_t *>(dst))) {
                    if (fastRead) ++p.refusedWB;
                    if (fastRead && screen->onNative()) {
                        // The copy itself is private and done. Clean the caches for every frame, as before.
                        nativeView().snoopOff=1;
                        return false;
                    }
                    ++p.bad;
                    return fail(17);
                }
                if (fastRead) ++p.verifiedWB;
                p.verifyBytes=panelBytes;
                unsigned elapsed=io.ticks()-begin;
                if (indexed) {p.indexChecked=1;p.indexCheckUs=elapsed;}
                if (!p.verifiedSource) {p.verifyUs=elapsed;p.verifiedSource=1;}
            }
        } else if (memcmp(src,dst,bytes)) {++p.bad;return fail(9);}
        p.bytes+=bytes;
        return true;
    }
    // Several layer jobs with one doorbell. The checks before and after are
    // those of transfer(), once for all jobs instead of once for each. A store
    // is never in a chain: if anything here fails, no image of the caller has
    // been written, and none can be.
    bool chain(const Link *link,unsigned n) {
        if (!screen || !link || !n || n>maxChain) return false;
        auto &p=screen->p;
        const auto fail=[&](unsigned why) {
            p.error=why;p.rp=io.rd(0x806);p.wp=io.rd(0x807);
            return false;
        };
        if (nativeDrain()) return false;
        if (!p.calibrated || p.count+n>maxTransfers || readback || probing || heldSource.memory ||
            layers[ImageWindow].memory || layers[ExportWindow].memory ||
            screen->lanes!=reinterpret_cast<uint8_t *>(mem.at(laneVA)) ||
            mem.attrs(Gfx,sourceVA)!=metalReadOnly || mem.attrs(Gfx,resultVA)!=sharedPage) return fail(1);
        const Link *draw=nullptr;
        for (unsigned i=0,intact=0;i<n;i++) {
            const auto &l=link[i];
            const auto &shape=l.shape;
            if (!shape.valid(l.job)) return fail(1);
            if (l.job==LayerFill) continue;
            if (l.job!=LayerDraw && l.job!=LayerLoad) return fail(1);
            const bool staged=l.job==LayerDraw && l.window==LayerWindows;
            const unsigned base=staged ? sourceVA:windowBase(l.window);
            const unsigned need=l.job==LayerDraw ? shape.layerSourceBytes():(shape.y+shape.visibleH)*shape.w*4;
            const unsigned first=l.job==LayerDraw ? l.offset:(shape.y*shape.w*4)&~(page-1);
            if (!base || l.window==ExportWindow || (l.offset&(page-1)) || (l.job==LayerLoad && l.offset) ||
                l.offset>panelBytes || need>panelBytes-l.offset || l.fresh>panelBytes-l.offset ||
                (!staged && !layers[l.window].memory)) return fail(12);
            const unsigned how=staged ? metalReadOnly:snoopReadOnly;
            if (mem.attrs(Gfx,base+first)!=how || mem.attrs(Gfx,base+((l.offset+need-1)&~(page-1)))!=how) return fail(12);
            if (l.job==LayerLoad) continue;
            if (!draw) draw=&l;
            const unsigned slot=shape.x,lane=laneAddress(i);
            if (!(intact>>slot&1) && (mem.attrs(Gfx,layerSlot(slot))!=metalReadOnly ||
                !intactLayer(mem.at(layerSlot(slot)),slot))) return fail(13);
            intact|=1u<<slot;
            if (mem.attrs(Gfx,lane)!=metalReadOnly || mem.attrs(Gfx,lane+2*page)!=metalReadOnly ||
                !buildLane(mem.at(lane),i,slot,base+l.offset)) return fail(13);
            io.cleanSource(reinterpret_cast<const uint8_t *>(mem.at(lane)),laneStride);
            if (l.fresh) io.cleanSource(reinterpret_cast<const uint8_t *>(mem.at(sourceVA))+l.offset,l.fresh);
        }
        if (draw && screen->span.enter) layerWindow(draw->shape,[&](uint8_t *p,unsigned row,unsigned n,unsigned rows) {
            io.cleanRows(p,row,n,rows);
        });
        // Where transfer() would wrap, so does this, between two jobs.
        constexpr unsigned end=(shadow-ring)/4-90-maxPacketWords;
        for (unsigned i=0;i<n;) {
            const unsigned fit=1+(end-(wptr>end ? 0:wptr))/90,k=n-i<fit ? n-i:fit;
            if (!kick(link,i,k)) return false;
            i+=k;
        }
        if (draw && screen->span.leave) layerWindow(draw->shape,[&](uint8_t *p,unsigned row,unsigned n,unsigned rows) {
            io.invalidateRows(p,row,n,rows);
        });
        return true;
    }
    bool kick(const Link *link,unsigned first,unsigned n) {
        auto &p=screen->p;
        const auto fail=[&](unsigned why) {
            p.error=why;p.rp=io.rd(0x806);p.wp=io.rd(0x807);
            return false;
        };
        if (!graphicsOK() || wptr!=tail || wptr+maxPacketWords>(shadow-ring)/4) return fail(1);
        const bool wrap=wptr+90+maxPacketWords>(shadow-ring)/4;
        const unsigned start=wrap ? 0:wptr;
        if (wrap && (!mem.verify() || !idle() || rptr!=wptr)) return fail(10);
        auto *done=mem.at(fence);
        io.invalidate(done,256);
        if (done[0]!=cookie) return fail(2);
        p.token=cookie^(0x3d000000u|unsigned(p.count+n));
        // The render thread waits until a job's value is reached, by a signed
        // difference. So the values of a chain have to rise, from here on.
        done[16]=done[48]=p.token-n;done[32]=0;
        io.clean(done,256);
        bool drawn=false;
        for (unsigned i=0;i<n;i++) {
            const auto &l=link[first+i];
            const unsigned token=p.token-(n-1-i);
            BlitStream stream{mem.at(ring)+start+90*i,maxPacketWords};
            if (l.job==LayerDraw) {
                constexpr unsigned pad=90-triangleWords;
                stream.word(packet(0x10,pad-1));
                while (stream.n<pad) stream.word(0);
                BlitStream tri{stream.dst+pad,triangleWords};
                if (metalCommands(tri,token,0,l.shape.x+1,laneAddress(first+i))!=triangleWords) return fail(3);
                drawn=true;
            } else if (stream.build(l.job==LayerLoad ? LoadLayer:FillLayer,token,l.shape,l.color,false,
                                    l.job==LayerLoad ? windowBase(l.window):importVA)!=90) return fail(3);
        }
        const unsigned begin=io.ticks();
        p.count+=n;p.last=unsigned(link[first+n-1].job);
        tail=start+90*n;
        if (!submit(tail,2000*n,wrap)) return fail(4);
        if (wrap) ++p.wraps;
        for (unsigned i=0;i<10000;i++) {
            io.invalidate(done,256);
            auto *v=reinterpret_cast<volatile unsigned *>(done);
            p.stamp=v[16];p.rb=v[48];
            if (p.stamp==p.token && p.rb==p.token && v[32]==3) break;
            if (!(i&31) && (!healthy() || !memoryOK())) return fail(5);
            io.delay(i<64 ? 2:10);
        }
        if (p.stamp!=p.token || p.rb!=p.token || done[32]!=3 || done[0]!=cookie) return fail(6);
        if (!idle() || !graphicsOK()) return fail(7);
        const unsigned us=io.ticks()-begin;
        p.gpuUs+=us;
        if (p.peakUs<us) p.peakUs=us;
        // The time of a chain is not divided between its jobs.
        if (drawn) {p.nativeUs+=us;p.layerTime+=us;}
        else p.directUs+=us;
        p.rp=rptr;p.wp=wptr;
        ++p.chains;
        for (unsigned i=0;i<n;i++) {
            const auto &s=link[first+i].shape;
            const unsigned bytes=link[first+i].job==LayerDraw ? s.bytes():s.visibleW*s.visibleH*4;
            p.bytes+=bytes;
            if (link[first+i].job!=LayerDraw) p.directBytes+=bytes;
        }
        return true;
    }
    // ---- The native route, stage 1 (GpuNative.h). Under the lease only. ----
    NativeSpace<Pool> native{};
    // rc23: one for each application. Its tables are made at its first mapping and go when it leaves.
    using AppSpace=NativeSpace<Pool,nativeAppRoots,false>;
    AppSpace appSpaces[NativeApps::most]{};
    NativeApps spareApps{};
    NativeApps &nativeApps() {return screen && screen->trace.data ? screen->trace.data->apps:spareApps;}
    NativeStats spareStats{};
    unsigned nativeSequence=0;
    bool nativeUp=false;    // the window is linked
    unsigned nativeStages=0;            // bit i: stage i of the opening is done
    unsigned nativeParts=NativeFrameAll;
    NativeStats &nativeStats() {return screen && screen->trace.data ? screen->trace.data->native:spareStats;}
    template<class F> bool onPipe(unsigned pipe,F access) {
        aperture=io.rd(0x81c);
        if (aperture || pipe>2) return false;
        if (!pipe) return access();
        io.wr(0x81c,pipe<<12);
        bool ok=io.rd(0x81c)==pipe<<12 && access();
        io.wr(0x81c,0);
        aperture=io.rd(0x81c);
        return ok && !aperture;
    }
    bool nativeForeign(uint64_t pa) {
        return mem.overlapsTable(pa,page) || (mem.console && pa>=mem.console && pa-mem.console<panelBytes) ||
               (mem.scan && pa>=mem.scan && pa-mem.scan<2*panelBytes);
    }
    // Where the CP and the three words of the fence page stand. Kept for the
    // first failure only: later ones follow from it.
    unsigned nativeLost(unsigned why) {
        auto &s=nativeStats().v;
        if (!s[NativeStats::Fail]) {
            s[NativeStats::Fail]=why;
            s[NativeStats::Rptr]=io.rd(0x806);s[NativeStats::Wptr]=io.rd(0x807);
            s[NativeStats::Status]=io.rd(0x12);s[NativeStats::Irq]=io.rd(0x6a);s[NativeStats::Global]=io.rd(0x8b5);
            s[NativeStats::Status1]=io.rd(0x13);s[NativeStats::GfxStatus]=io.rd(0x15);
            s[NativeStats::BrStatus]=io.rd(0x1a);s[NativeStats::BvStatus]=io.rd(0x1c);s[NativeStats::MiscStatus]=io.rd(0x1e);
            if (flightCount) {
                const Flight &f=flights[flightHead];
                s[NativeStats::LostWho]=f.scan ? 255:f.who;
                s[NativeStats::LostOf]=f.count;
                s[NativeStats::LostUs]=io.ticks()-(int(flightLast-f.begin)>0 ? flightLast:f.begin);
                // How far the CP has read the ring says which command buffer it took
                // last. It reads ahead: the one that hangs is that one or shortly before.
                const unsigned read=s[NativeStats::Rptr]-f.start;
                if (!f.scan && nativeParts==NativeFrameAll && s[NativeStats::Rptr]>=f.start && read>=nativeFrameHead+4) {
                    const unsigned taken=(read-nativeFrameHead)/4<f.count ? (read-nativeFrameHead)/4:f.count;
                    const unsigned *packet=mem.at(ring)+f.start+nativeFrameHead+4*(taken-1);
                    s[NativeStats::LostTaken]=taken;
                    s[NativeStats::LostLow]=packet[1];s[NativeStats::LostHigh]=packet[2];s[NativeStats::LostWords]=packet[3];
                }
            }
            s[NativeStats::LostFlying]=flightCount;
            s[NativeStats::LostLevel]=s[NativeStats::Level];
            s[NativeStats::Sequence]=nativeSequence;
            if (native.ready) {
                auto *end=native.status();
                io.invalidate(end,192);
                s[NativeStats::Stamp]=end[0];s[NativeStats::BvStamp]=end[16];s[NativeStats::Done]=end[32];
            }
        }
        screen->p.error=why;
        return 3;
    }
    // rc24: what is behind the pipe select, by the worker once the service has
    // ended and what nativeLost() kept is on the disk (GpuDriver.h, beat()).
    // Upstream eaa3489 recovers from a hang without choosing a pipe.
    void nativePipes() {
        auto &s=nativeStats().v;
        if (!s[NativeStats::Fail]) return;
        // The CP has these once for each pipe on this generation (Mesa's a6xx.xml:
        // CP_IB1_BASE 0x900 and what follows, A8XX): choose the pipe first.
        for (unsigned pipe=1;pipe<3;pipe++) onPipe(pipe,[&] {
            unsigned *at=&s[pipe==1 ? NativeStats::BrIb1High:NativeStats::BvIb1High];
            at[1]=io.rd(0x900);at[0]=io.rd(0x901);at[2]=io.rd(0x902);
            at[4]=io.rd(0x904);at[3]=io.rd(0x905);at[5]=io.rd(0x906);
            if (pipe==1) {
                s[NativeStats::PipeHw]=io.rd(0x8b3);s[NativeStats::PipeIrq]=io.rd(0x8b7);
                s[NativeStats::Protect]=io.rd(0x84f);
            }
            return true;
        });
        s[NativeStats::Ib1]=s[NativeStats::BrIb1Low];s[NativeStats::Ib1Left]=s[NativeStats::BrIb1Left];
        s[NativeStats::Ib2]=s[NativeStats::BrIb2Low];s[NativeStats::Ib2Left]=s[NativeStats::BrIb2Left];
    }
    // One stage of the opening (GpuNative.h), once for a service: the
    // window's tables, their link, then in groups what a general client needs
    // of the hardware beyond the fixed jobs of the display. The tables and the
    // link come first; the groups may be taken in any order, or left out.
    unsigned nativeStage(unsigned which) {
        auto &s=nativeStats().v;
        if (screen->p.error) return 2;
        if (!which || which>nativeStageCount || which==nativeStageSkipped) return 1;
        if (nativeStages>>which&1) return 0;
        if (nativeDrain()) return 3;
        if ((which>1 && !(nativeStages&2)) || (which>2 && !(nativeStages&4))) return 1;
        if (!idle() || !graphicsOK()) return nativeLost(21);
        auto *l1=mem.table(Gfx);
        if (which==1) {
            if (native.held) return 2;      // one attempt for a service
            bool taken=false;
            for (unsigned r=0;r<nativeRoots;r++) taken|=l1[(nativeVA>>30)+r]!=0;
            if (taken || !native.build([&](uint64_t pa) {return nativeForeign(pa);})) {
                // Nothing of it was linked. A pool that cannot be returned stays.
                native.release();
                s[NativeStats::State]=2;
                return 2;
            }
            io.clean(native.pool.ptr(0),native.poolBytes);
        } else if (which==2) {
            for (unsigned r=0;r<nativeRoots;r++) if (l1[(nativeVA>>30)+r]) return nativeLost(22);
            for (unsigned r=0;r<nativeRoots;r++) l1[(nativeVA>>30)+r]=native.root(r)|3;
            if (!publishTable(l1,page)) return nativeLost(22);
            s[NativeStats::State]=1;
            nativeUp=true;
        } else {
            unsigned writes=0,wrong=0;
            const bool late=which>=10;
            const unsigned from=late ? nativeLateStage[which-10]:nativeStageRegs[which-3];
            const unsigned to=late ? nativeLateStage[which-9]:nativeStageRegs[which-2];
            for (unsigned i=from;i<to;i++) {
                const auto &r=late ? nativeLateRegs[i]:nativeRegs[i];
                if (!onPipe(r.pipe,[&] {
                    // What the hardware had: nobody wrote these before.
                    if (late) s[NativeStats::Before+i]=io.rd(r.reg);
                    io.wr(r.reg,r.value);
                    ++writes;
                    // The protected ranges and their control are write-only here.
                    if (r.reg<0x84d || r.reg>0x8af) {
                        const unsigned back=io.rd(r.reg);
                        wrong+=back!=r.value;
                        if (late) s[NativeStats::After+i]=back;
                    }
                    return true;
                })) return nativeLost(23);
            }
            s[NativeStats::Writes]+=writes;s[NativeStats::Mismatch]+=wrong;
            if (!idle() || !graphicsOK()) return nativeLost(24);
        }
        nativeStages|=1u<<which;
        s[NativeStats::Stages]=nativeStages;s[NativeStats::Parts]=nativeParts;
        return 0;
    }
    // A client that asks for no stages gets the default ones. One that the
    // test tool opened in stages keeps what the tool chose.
    unsigned nativeOpen() {
        flightOwner=nobody;
        if (screen->p.error) return 2;
        if (nativeUp) return 0;
        for (unsigned which=1;which<=nativeStageCount;which++)
            if (nativeStagesDefault>>which&1)
                if (const unsigned code=nativeStage(which)) return code;
        return 0;
    }
    unsigned nativeSetParts(unsigned parts) {
        if (parts&~unsigned(NativeFrameMask)) return 1;
        nativeParts=parts;
        nativeStats().v[NativeStats::Parts]=parts;
        return 0;
    }
    unsigned nativeMap(uint64_t iova,unsigned bytes,unsigned access,uint64_t (*phys)(void *,unsigned),void *who) {
        auto &s=nativeStats().v;
        if (!nativeUp || screen->p.error) return 2;
        if (!phys || !native.inside(iova,bytes)) return 1;
        // A leaf through the CPU's caches needs the context's write-back bank, as the display's own.
        if (access&2 && !wbBank()) return 1;
        if (!steady()) return nativeLost(25);
        if (native.map(iova,bytes,access,[&](unsigned offset) {return phys(who,offset);},
                       [&](uint64_t pa) {return nativeForeign(pa);})) return 1;
        unsigned size=0;
        void *tables=native.tables(iova,bytes,size);
        if (!publishTable(tables,size)) return nativeLost(26);
        ++s[NativeStats::Maps];s[NativeStats::Pages]=native.pages;
        if (s[NativeStats::MostPages]<native.pages) s[NativeStats::MostPages]=native.pages;
        if (access&2) ++s[NativeStats::Snooped];
        return 0;
    }
    unsigned nativeUnmap(uint64_t iova,unsigned bytes) {
        auto &s=nativeStats().v;
        if (!nativeUp || screen->p.error) return 2;
        if (!native.inside(iova,bytes)) return 1;
        // A submission that still runs may read the pages of its own buffers:
        // the client keeps those until their fence (Turnip's retire list).
        if (!steady()) return nativeLost(27);
        if (native.unmap(iova,bytes)) return 1;
        unsigned size=0;
        void *tables=native.tables(iova,bytes,size);
        // The GPU's own caches forget the pages at the next submission.
        if (!publishTable(tables,size)) return nativeLost(28);
        ++s[NativeStats::Unmaps];s[NativeStats::Pages]=native.pages;
        return 0;
    }
    // rc22. What the ring still holds, oldest first: submissions of the
    // client, and at most one copy to a scan buffer. Until rc21 the ring was
    // empty between any two calls.
    //
    // Linux msm does the same with a ring per priority (a6xx_flush writes the
    // write pointer and returns; space comes from the read pointer; a hang is
    // noticed by a timer). It takes the end of a submission from an interrupt.
    // This driver has none, so the words are looked at by whoever waits.
    // WHO: 0 for WindowServer, otherwise the place of the application. START and
    // COUNT: where its frame begins in the ring, and its command buffers.
    struct Flight {unsigned scan,sequence,begin,who,start,count;};
    // Eight of WindowServer's, as Turnip counts, and the copy. rc23: and three
    // of applications, at most two of one. The ring runs in order and nothing
    // here can interrupt a submission, so what applications have in it is what
    // a frame of the desktop waits for.
    static constexpr unsigned desktopFlights=8,appFlights=3,oneAppFlights=2,mostFlights=desktopFlights+appFlights+1;
    static constexpr unsigned flightLimit=4000000;  // microseconds for one, counted from the end of the one before
    Flight flights[mostFlights]{};
    unsigned flightHead=0,flightCount=0,flightLast=0,flightLook=0;
    // rc24: whose frame was the last in the ring (nativeFrame's FRESH).
    static constexpr unsigned nobody=~0u;
    unsigned flightOwner=nobody;
    NativeView spareView{};
    NativeView &nativeView() {return screen && screen->trace.data ? screen->trace.data->view:spareView;}
    // The checks that hold also while the GPU works.
    bool running() {
        return healthy() && memoryOK() && !io.rd(0x8b5) && !(io.rd(0x6a)&~1u) && io.rd(0x807)==wptr;
    }
    bool steady() {return flightCount ? running():idle() && graphicsOK();}
    // Room for a frame of WORDS at the write pointer, or, behind one CP_NOP,
    // at the start of the ring. The part the CP has not read stays untouched.
    bool roomFor(unsigned words,unsigned &start,bool &wrap) {
        constexpr unsigned capacity=(shadow-ring)/4;
        wrap=wptr+words+90+maxPacketWords>capacity;
        start=wrap ? 0:wptr;
        const unsigned at=io.rd(0x806);
        if (at>=capacity) return false;
        if (at>wptr) return !wrap && wptr+words<at;
        return !wrap || words<at;
    }
    unsigned launch(unsigned start,unsigned end,bool wrap,Flight f) {
        constexpr unsigned capacity=(shadow-ring)/4;
        if (!running() || !end || end>capacity-90-maxPacketWords || wptr>=capacity || flightCount==mostFlights) return 32;
        if (wrap) {
            if (start || wptr>capacity-1) return 32;
            unsigned *pad=mem.at(ring)+wptr;
            const unsigned gap=capacity-wptr;
            pad[0]=packet(0x10,gap-1);
            memset(pad+1,0,4*(gap-1));
            io.clean(pad,gap*4);
            io.clean(mem.at(ring),end*4);
            ++screen->p.wraps;
        } else {
            if (start!=wptr || end<=wptr) return 32;
            io.clean(mem.at(ring)+wptr,(end-wptr)*4);
        }
        if (!ringSetup() || io.rd(0xf802) || io.rd(0xf803) || io.rd(0x62) || io.rd(0xf400)) return 32;
        f.begin=io.ticks();
        f.start=start;
        flights[(flightHead+flightCount++)%mostFlights]=f;
        working();
        auto &s=nativeStats().v;
        if (s[NativeStats::Flying]<flightCount) s[NativeStats::Flying]=flightCount;
        // The display's own jobs continue from the end of this frame.
        tail=wptr=end;
        io.wr(0x807,end);
        return 0;
    }
    // Since when the GPU has been at what it does now, for GpuScale.h. One that
    // hangs is busy: rc22 counted only what had ended, took a hung GPU for an
    // idle one and lowered its frequency meanwhile.
    void working() {
        unsigned since=0;
        if (flightCount) {
            const unsigned begin=flights[flightHead].begin;
            since=int(flightLast-begin)>0 ? flightLast:begin;
            if (!since) since=1;
        }
        __atomic_store_n(&nativeView().since,since,__ATOMIC_RELEASE);
    }
    unsigned flying(unsigned who) const {
        unsigned n=0;
        for (unsigned i=0;i<flightCount;i++) {
            const Flight &f=flights[(flightHead+i)%mostFlights];
            n+=!f.scan && f.who==who;
        }
        return n;
    }
    unsigned flyingApps() const {
        unsigned n=0;
        for (unsigned i=0;i<flightCount;i++) n+=flights[(flightHead+i)%mostFlights].who!=0;
        return n;
    }
    // Notes what has ended. Never waits.
    unsigned nativePoll() {
        auto &s=nativeStats().v;
        auto &view=nativeView();
        if (screen->p.error) return 3;
        const auto reached=[](unsigned now,unsigned want) {return int(now-want)>=0;};
        while (flightCount) {
            const Flight f=flights[flightHead];
            const unsigned looked=io.ticks();
            if (f.scan) {
                auto *done=mem.at(fence);
                io.invalidate(done,256);
                auto *v=reinterpret_cast<volatile unsigned *>(done);
                if (v[16]!=f.sequence || v[48]!=f.sequence || v[32]!=3) break;
                if (v[0]!=cookie) return nativeLost(30);
                screen->p.stamp=v[16];screen->p.rb=v[48];
            } else {
                auto *end=native.status();
                io.invalidate(end,192);
                auto *v=reinterpret_cast<volatile unsigned *>(end);
                if (!reached(v[0],f.sequence) || !reached(v[16],f.sequence) || !reached(v[32],f.sequence)) break;
            }
            // A frame ends its stamps also behind a page fault: whose it was is noted here (clientFault).
            if (!healthy() || !memoryOK()) return nativeLost(33);
            const unsigned from=int(flightLast-f.begin)>0 ? flightLast:f.begin;
            unsigned us=looked-from;
            if (!us) us=1;
            flightLast=looked;
            flightHead=(flightHead+1)%mostFlights;--flightCount;
            view.busyUs+=us;
            if (us>=20000) Broker::stalled(screen->trace.data->stalls,Stalls::Gpu+16*f.who,looked,us,Broker::read(s[NativeStats::Submits]));
            working();
            if (f.scan) {
                auto &p=screen->p;
                p.gpuUs+=us;p.frameUs+=us;p.bytes+=panelBytes;
                if (p.peakUs<us) p.peakUs=us;
                p.rp=io.rd(0x806);p.wp=wptr;
                s[NativeStats::ScanUs]+=us;
                __atomic_store_n(&view.scanned,1u,__ATOMIC_RELEASE);
            } else {
                if (f.who) {
                    auto &a=nativeApps().app[f.who-1];
                    a.gpuUs+=us;
                    if (a.peakUs<us) a.peakUs=us;
                    ++a.done;
                } else {
                    s[NativeStats::GpuUs]+=us;
                    if (s[NativeStats::PeakUs]<us) s[NativeStats::PeakUs]=us;
                    ++s[NativeStats::Completed];
                }
                __atomic_store_n(&view.done,f.sequence,__ATOMIC_RELEASE);
            }
        }
        if (!flightCount) return 0;
        if (!(++flightLook&7) && (!healthy() || !memoryOK())) return nativeLost(33);
        const unsigned begin=flights[flightHead].begin;
        const unsigned since=int(flightLast-begin)>0 ? flightLast:begin;
        if (io.ticks()-since>flightLimit) {
            // As the two waits of rc21 told them apart: the CP never read the frame, or it did not end.
            return nativeLost(io.rd(0x806)==wptr ? 34:32);
        }
        return 0;
    }
    // Everything has ended and the GPU is idle, or the service is lost.
    unsigned nativeDrain() {
        if (!flightCount) {
            // Where the ring stands now, for the record.
            if (nativeUp && !screen->p.error) {screen->p.rp=io.rd(0x806);screen->p.wp=wptr;}
            return 0;
        }
        for (unsigned i=0;flightCount;i++) {
            if (const unsigned code=nativePoll()) return code;
            if (!flightCount) break;
            if (i<20) io.delay(10);
            else io.pauseLayer();
        }
        if (!wait(0x806,~0u,wptr)) return nativeLost(32);
        rptr=raw;
        if (!idle() || !graphicsOK()) return nativeLost(35);
        screen->p.rp=rptr;screen->p.wp=wptr;
        return 0;
    }
    unsigned nativeSubmit(const NativeCall *calls,unsigned count,unsigned *fenceOut) {return submitFor(0,native,calls,count,fenceOut);}
    template<class Space> unsigned submitFor(unsigned who,Space &space,const NativeCall *calls,unsigned count,unsigned *fenceOut) {
        auto &s=nativeStats().v;
        if (!nativeUp || screen->p.error) return 2;
        if (!calls || !fenceOut || !count || count>nativeMostCalls) return 1;
        for (unsigned i=0;i<count;i++)
            if (!calls[i].words || calls[i].words>nativeMostWords || (calls[i].iova&3) ||
                !space.mapped(calls[i].iova,uint64_t(calls[i].words)*4)) return 1;
        if (const unsigned code=nativePoll()) return code;
        if (!steady()) return nativeLost(29);
        auto *done=mem.at(fence);
        io.invalidate(done,64);
        if (done[0]!=cookie) return nativeLost(30);
        const unsigned room=nativeFrameWords(count),sequence=nativeSequence+1;
        unsigned start=0;
        bool wrap=false;
        // One place stays free for the copy of a frame.
        if (who ? flying(who)>=oneAppFlights || flyingApps()>=appFlights || !roomFor(room,start,wrap):false) return 4;
        if (!who && (flying(0)>=desktopFlights || !roomFor(room,start,wrap))) {++s[NativeStats::NoRoom];return 4;}
        const unsigned need=!sequence ? 0:nativeFrame(mem.at(ring)+start,room,calls,count,sequence,nativeParts,flightOwner!=who);
        if (!need) return nativeLost(31);
        nativeSequence=sequence;
        flightOwner=who;
        // In this order, and before the completion: gpu_report.py.
        if (who) ++nativeApps().app[who-1].submits;
        else {s[NativeStats::Calls]+=count;++s[NativeStats::Submits];}
        if (const unsigned code=launch(start,start+need,wrap,{0,sequence,0,who,0,count})) return nativeLost(code);
        drawn=true;
        *fenceOut=sequence;
        return nativePoll();
    }
    // The copy of a surface to a scan buffer, behind the rendering that is in
    // the ring. The same commands as transfer() gives for ScanA and ScanB,
    // which has checked and run them first. 1: not this surface.
    unsigned nativeScan(const FrameSource &src,unsigned slot) {
        auto &p=screen->p;
        auto &view=nativeView();
        if (p.error) return 3;
        if (const unsigned code=nativePoll()) return code;
        unsigned start=0;
        bool wrap=false;
        if (flightCount==mostFlights || !roomFor(90,start,wrap)) return 4;
        if (slot<1 || slot>2 || heldSource.memory || !p.calibrated || p.count>=maxTransfers || !mem.scan ||
            mem.scan!=screen->dpu.base || screen->dpu.slot==slot ||
            mem.descriptor(Gfx,flipVA+(slot-1)*flipStep)!=((mem.scan+(slot-1)*panelBytes)|panelXN|sharedPage)) return 1;
        auto *done=mem.at(fence);
        // The pointer is only looked at where the CPU compares or cleans, and neither happens here.
        if (!pinFrame(src,reinterpret_cast<const uint8_t *>(done))) return p.error ? 3:1;
        if (!fastRead) return unpinFrame() ? 1:3;
        io.invalidate(done,256);
        if (done[0]!=cookie) return nativeLost(30);
        done[16]=done[32]=done[48]=0;
        io.clean(done,256);
        const unsigned token=p.token=cookie^(0x3d000000u|unsigned(p.count+1));
        BlitStream stream{mem.at(ring)+start,maxPacketWords};
        if (stream.build(slot==1 ? RenderA:RenderB,token,{panelWidth,panelHeight},0,true)!=90) return nativeLost(31);
        ++p.count;p.last=unsigned(slot==1 ? ScanA:ScanB);
        __atomic_store_n(&view.scanned,0u,__ATOMIC_RELEASE);
        if (const unsigned code=launch(start,start+90,wrap,{slot,token,0,0,0,0})) return nativeLost(code);
        return 0;
    }
    unsigned nativeUnscan() {
        nativeView().scanned=0;
        return unpinFrame() ? 0:3;
    }
    // A row of the frequency table, voted for as Linux's a6xx_hfi_set_freq()
    // does, also while the GPU works. Without the record that message() puts
    // on the disk for each reply: this runs again and again.
    unsigned nativeVote(unsigned level) {
        if (screen->p.error) return 3;
        if (!level || level>votes.levels) return 1;
        unsigned vote[]={0,1,level,votes.bwOf[level]};
        // The answers of the bring-up are counted (run()); these are not among them.
        const unsigned kept=acks;
        const bool ok=exchange(30,vote,4);
        acks=kept;
        return ok ? 0:2;
    }
    // ---- rc23: the same for applications ----
    static bool known(unsigned app) {return app && app<=NativeApps::most;}
    uint64_t *appLinks(unsigned app) {return mem.table(Gfx)+nativeAppFirst+(app-1)*nativeAppRoots;}
    unsigned appOpen(unsigned app) {
        auto &space=appSpaces[app-1];
        if (space.ready) return 0;
        if (space.held) return 2;           // a pool that could not be returned stays, and its place with it
        auto *links=appLinks(app);
        for (unsigned r=0;r<nativeAppRoots;r++) if (links[r]) return nativeLost(36);
        space.base=nativeAppVA(app);
        if (!space.build([&](uint64_t pa) {return nativeForeign(pa) || native.mine(pa);})) {space.release();return 2;}
        io.clean(space.pool.ptr(0),space.poolBytes);
        for (unsigned r=0;r<nativeAppRoots;r++) links[r]=space.root(r)|3;
        return publishTable(mem.table(Gfx),page) ? 0:nativeLost(36);
    }
    unsigned appMap(unsigned app,uint64_t iova,unsigned bytes,unsigned access,uint64_t (*phys)(void *,unsigned),void *who) {
        if (!nativeUp || screen->p.error) return 2;
        if (!known(app) || !phys) return 1;
        if (access&2 && !wbBank()) return 1;
        if (!steady()) return nativeLost(25);
        if (const unsigned code=appOpen(app)) return code;
        auto &space=appSpaces[app-1];
        if (space.map(iova,bytes,access,[&](unsigned offset) {return phys(who,offset);},
                      [&](uint64_t pa) {return nativeForeign(pa) || native.mine(pa);})) return 1;
        unsigned size=0;
        void *tables=space.tables(iova,bytes,size);
        return publishTable(tables,size) ? 0:nativeLost(26);
    }
    unsigned appUnmap(unsigned app,uint64_t iova,unsigned bytes) {
        if (!nativeUp || screen->p.error) return 2;
        if (!known(app)) return 1;
        if (!steady()) return nativeLost(27);
        auto &space=appSpaces[app-1];
        if (space.unmap(iova,bytes)) return 1;
        unsigned size=0;
        void *tables=space.tables(iova,bytes,size);
        return publishTable(tables,size) ? 0:nativeLost(28);
    }
    unsigned appSubmit(unsigned app,const NativeCall *calls,unsigned count,unsigned *fenceOut) {
        return known(app) ? submitFor(app,appSpaces[app-1],calls,count,fenceOut):1;
    }
    // The application goes, with all it had: its entries leave the table at
    // once, and only then may its pages be used for something else.
    unsigned appLeave(unsigned app) {
        if (!known(app)) return 1;
        auto &space=appSpaces[app-1];
        if (!space.held) return 0;
        if (!nativeUp || screen->p.error) return 2;
        if (const unsigned code=nativePoll()) return code;
        if (flying(app)) return 4;
        // Who takes the place next is somebody else.
        if (flightOwner==app) flightOwner=nobody;
        if (!steady()) return nativeLost(37);
        auto *links=appLinks(app);
        for (unsigned r=0;r<nativeAppRoots;r++) links[r]=0;
        if (!publishTable(mem.table(Gfx),page)) return nativeLost(37);
        space.pages=0;
        return space.release() ? 0:2;
    }
    bool releaseApps() {
        bool ok=true;
        for (auto &space:appSpaces) ok&=space.release();
        return ok;
    }
    static unsigned gateAppMap(void *o,unsigned app,uint64_t iova,unsigned bytes,unsigned access,uint64_t (*phys)(void *,unsigned),void *who) {
        return static_cast<Trial *>(o)->appMap(app,iova,bytes,access,phys,who);
    }
    static unsigned gateAppUnmap(void *o,unsigned app,uint64_t iova,unsigned bytes) {return static_cast<Trial *>(o)->appUnmap(app,iova,bytes);}
    static unsigned gateAppSubmit(void *o,unsigned app,const NativeCall *calls,unsigned count,unsigned *fence) {
        return static_cast<Trial *>(o)->appSubmit(app,calls,count,fence);
    }
    static unsigned gateAppLeave(void *o,unsigned app) {return static_cast<Trial *>(o)->appLeave(app);}
    static unsigned gatePoll(void *o) {return static_cast<Trial *>(o)->nativePoll();}
    static unsigned gateDrain(void *o) {return static_cast<Trial *>(o)->nativeDrain();}
    static unsigned gateScan(void *o,const FrameSource &src,unsigned slot) {return static_cast<Trial *>(o)->nativeScan(src,slot);}
    static unsigned gateUnscan(void *o) {return static_cast<Trial *>(o)->nativeUnscan();}
    static unsigned gateVote(void *o,unsigned level) {return static_cast<Trial *>(o)->nativeVote(level);}
    static unsigned gateOpen(void *o) {return static_cast<Trial *>(o)->nativeOpen();}
    static unsigned gateMap(void *o,uint64_t iova,unsigned bytes,unsigned access,uint64_t (*phys)(void *,unsigned),void *who) {
        return static_cast<Trial *>(o)->nativeMap(iova,bytes,access,phys,who);
    }
    static unsigned gateUnmap(void *o,uint64_t iova,unsigned bytes) {return static_cast<Trial *>(o)->nativeUnmap(iova,bytes);}
    static unsigned gateSubmit(void *o,const NativeCall *calls,unsigned count,unsigned *fence) {
        return static_cast<Trial *>(o)->nativeSubmit(calls,count,fence);
    }
    static unsigned gateStage(void *o,unsigned which) {return static_cast<Trial *>(o)->nativeStage(which);}
    static unsigned gateParts(void *o,unsigned parts) {return static_cast<Trial *>(o)->nativeSetParts(parts);}
    static constexpr NativeGate nativeGate{&gateOpen,&gateMap,&gateUnmap,&gateSubmit,&gateStage,&gateParts,
                                           &gatePoll,&gateDrain,&gateScan,&gateUnscan,&gateVote,
                                           &gateAppMap,&gateAppUnmap,&gateAppSubmit,&gateAppLeave};
    bool presentService(Broker &b) {
        reached(Drew);
        if (Broker::read(b.state)!=Broker::Cold || !mem.verify()) return false;
        screen=&b;
        b.uniforms=mem.at(uniformVA);
        b.input=reinterpret_cast<uint8_t *>(mem.at(sourceVA));
        b.output=reinterpret_cast<uint8_t *>(mem.at(resultVA));
        b.context=this;
        b.now=[](void *opaque) {return static_cast<Trial *>(opaque)->io.ticks();};
        b.pin=[](void *opaque,const FrameSource &s,const uint8_t *ptr) {
            return static_cast<Trial *>(opaque)->pinFrame(s,ptr);
        };
        b.unpin=[](void *opaque) {return static_cast<Trial *>(opaque)->unpinFrame();};
        b.place=[](void *opaque,unsigned window,const FrameSource &s,unsigned bytes) {
            return static_cast<Trial *>(opaque)->placeLayer(window,s,bytes);
        };
        b.lift=[](void *opaque,unsigned window) {return static_cast<Trial *>(opaque)->liftLayer(window);};
        b.expose=[](void *opaque,unsigned left,unsigned bytes,unsigned top,unsigned rows) {
            auto &t=*static_cast<Trial *>(opaque);
            t.io.invalidateRows(reinterpret_cast<uint8_t *>(t.mem.at(resultVA))+top*packedRow+left,packedRow,bytes,rows);
        };
        b.tidy=[](void *opaque,uint8_t *p,unsigned row,unsigned bytes,unsigned rows) {
            static_cast<Trial *>(opaque)->io.cleanRows(p,row,bytes,rows);
        };
        b.settle=[](void *opaque) {
            auto &t=*static_cast<Trial *>(opaque);
            t.io.clean(t.mem.at(resultVA),panelBytes);
        };
        b.run=[](void *opaque,Job job,Shape shape) {
            return static_cast<Trial *>(opaque)->transfer(job,shape);
        };
        if (b.trace.data) {b.trace.data->gate=&nativeGate;b.trace.data->view={};}
        b.lanes=reinterpret_cast<uint8_t *>(mem.at(laneVA));
        b.chain=[](void *opaque,const Link *link,unsigned n) {
            return static_cast<Trial *>(opaque)->chain(link,n);
        };
        // Hold one DMA lease during calibration. Do not publish until
        // the first full-size copy is visible and bit-exact.
        reached(Prepared);
        auto *src=mem.at(sourceVA);
        for (unsigned i=0;i<panelBytes/4;i++) src[i]=0x11ac7703u+i*0x1050107u;
        if (!io.recordStream(*this,b,0)) durable=false;
        reached(Filled);
        bool ok=durable && b.execute(Calibration,{panelWidth,panelHeight});
        reached(Copied);
        if (ok) ok=measureRead();
        reached(Measured);
        if (!io.recordStream(*this,b,1)) durable=false;
        if (ok && durable) {
            Broker::store(b.state,Broker::Open);
            io.serve(b);
        } else Broker::store(b.state,Broker::Failed);
        // A closing worker must never free DMA while an in-flight client
        // still holds the lease. No I/O path waits for this worker.
        while (!b.detach()) io.pauseLayer();
        nativePipes();
        screen=nullptr;
        if (!io.recordStream(*this,b,2)) durable=false;
        return durable && ok && !b.p.error && graphicsOK() && mem.verify();
    }
    // rc29, for the journal (GpuDriver.h, startup()): the ring's first fence is
    // done; the pictures of the check are drawn; the service has its memory; the
    // test picture is in it; copied and compared; the reads are measured.
    enum Point : unsigned { Began, Drew, Prepared, Filled, Copied, Measured, Points };
    unsigned at[Points]{};
    void reached(Point p) {at[p]=io.ticks();}
    bool rasterize() {
        reached(Began);
        if (!configureColor()) return render.fail(ChangedState);
        for (unsigned op=Rectangles;op<=AlphaOver;op++) {
            bool ok=rasterPass(op,nullptr);
            if (!logRaster(1)) return false;
            if (!ok) {
                if (op!=Rectangles || !completedMismatch()) return false;
                ok=rasterPass(Swatches,nullptr);
                if (!logRaster(1) || !ok) return false;
            }
        }
        // No live surface is bound. Never retry or submit the recovery
        // copy after an IB failure, even if only one pixel differed.
        bool drawn=rasterPass(MetalTriangle,nullptr);
        if (!logRaster(1) || !drawn) return false;
        // The worker alone owns the ring. A stationary cursor is enough
        // to exercise the real path. A hidden or oversized cursor skips it.
        auto *layer=io.cursor();
        if (!layer || !layer->advertised) {
            render.skipped=1;
            auto *bridge=io.liveBroker();
            if (bridge && !presentService(*bridge)) return false;
            return checkRecovery();
        }
        unsigned begin=io.ticks();
        bool ok=true;
        for (unsigned j=0;j<maxLayers && io.ticks()-begin<12000000;j++) {
            layer->publish(CursorLayer::Wanted);
            for (unsigned k=0;k<(j ? 250u:4000u) && layer->get()!=CursorLayer::Ready;k++)
                io.pauseLayer();
            if (layer->get()!=CursorLayer::Ready) {render.skipped=2;break;}
            ok=rasterPass(DesktopLayer,layer);
            if (!logRaster(1) || !ok) {ok=false;break;}
            layer->publish(CursorLayer::Rendered);
            for (unsigned k=0;k<250;k++) {
                unsigned state=layer->get();
                if (state==CursorLayer::Used || state==CursorLayer::Stale) break;
                io.pauseLayer();
            }
            unsigned state=layer->get();
            if (state==CursorLayer::Used) render.presented++;
            else if (state==CursorLayer::Stale) render.stale++;
            else {render.skipped=3;break;}
            if (render.presented>=8) break;
        }
        layer->publish(CursorLayer::Closed);
        return ok && checkRecovery();
    }
#ifdef SURFACE_TURNIP
    // 27.3-0.0.16. The other route, since 27.3-0.0.17 the one of every start (GpuDriver.h): TurnipMetal's kernel core on four
    // rings (drivers/gpu/turnip/SurfaceTurnip.h). The GPU is powered, the GMU runs and both SMMU banks are bound as before;
    // where runRing() would begin, this does. ROUTE 1 has CP_APRIV_CNTL written before the CP starts, as Linux and upstream
    // have it, and 2 leaves it as it resets. The display stays with the CPU: nothing here opens the Broker.
    unsigned route=0;
    turnip::Report other{};
    unsigned otherFaults=0, otherRounds=0, otherEnd=0, otherSaid=0;
    // The registers of the groups that did not read as they had been written: before the CP started, when it had, and after a
    // second write; the first of them (its pipe above bit 16) with what it read as.
    unsigned unset[3]{}, unsetAt=0, unsetRead=0;
    // What runRing() does before it has a ring (Inspect, BusReady, Program), in its order and with its checks. Then the groups of
    // registers that every client of the old route got before its first frame (nativeStage, GpuNative.h): there on a CP that
    // ran, here before it starts, where a8xx_hw_init and upstream write them. Neither reads one back, and the old route only
    // counts what does not read as written: RB_CMP_NC_MODE_CNTL, 6 for 0x20006, in every start since rc9. 27.3-0.0.16 ended the
    // start for it. Now it is counted here too, and turnipNormal() looks again. EACH gets the pipe, the register and its value.
    template<class F> bool turnipGroups(bool privileged,F each) {
        for (unsigned which=3;which<=nativeStageCount;which++) {
            // Stage 7 is CP_APRIV_CNTL: after the CP had started, rc7 reset the machine with it.
            if (!(nativeStagesDefault>>which&1) && !(privileged && which==nativeStageSkipped)) continue;
            const bool late=which>=10;
            const unsigned from=late ? nativeLateStage[which-10]:nativeStageRegs[which-3];
            const unsigned to=late ? nativeLateStage[which-9]:nativeStageRegs[which-2];
            for (unsigned i=from;i<to;i++) {
                const auto &r=late ? nativeLateRegs[i]:nativeRegs[i];
                if (!onPipe(r.pipe,[&] {each(r.pipe,r.reg,r.value);return true;})) return false;
            }
        }
        // 27.3-0.0.18: what Linux writes for this GPU besides (x285_nonctxt_regs, and RBBM_PERFCTR_CNTL in a8xx_hw_init), and the old
        // route never has: the streams of LPAC, the bus's priorities, a clock gate's delay, the performance counters.
        constexpr unsigned rest[][2]={{0x814,0x101},{0x8,0x22122212},{0x9d,0x40},{0x460,1},{0x500,1},{0xae0f,0x3f}};
        return onPipe(0,[&] {for (const auto &r:rest) each(0,r[0],r[1]);return true;});
    }
    bool turnipReads(unsigned when,unsigned pipe,unsigned reg,unsigned value) {
        const unsigned got=io.rd(reg);
        if (got==value) return true;
        if (!unset[0] && !unset[1] && !unset[2]) {unsetAt=pipe<<16|reg;unsetRead=got;}
        ++unset[when];
        return false;
    }
    bool turnipPrepare(bool privileged) {
        phase=Inspect;
        initialRead=io.rd(0x806); initialWrite=io.rd(0x807);
        secure=io.rd(0xf400); irqMask=io.rd(0x62);
        if (!snapshot(Entry) || cp.mode!=secure || initialRead || initialWrite || irqMask ||
            io.rd(0x800) || io.rd(0x801) || !mem.verify()) return false;
        phase=BusReady;
        io.wr(0x3c45,0);
        if (!wait(0x3c45,~0u,0)) return false;
        io.wr(0xa,0);
        if (!wait(0xa,~0u,0)) return false;
        phase=Program;
        address(0xf08,0x4000000); address(0xae10,0x4000000);
        if (!initCaches()) return false;
        if (!turnipGroups(privileged,[&](unsigned pipe,unsigned reg,unsigned value) {
            io.wr(reg,value);
            // CP_APRIV_CNTL is taken as written, as on the old route.
            if (reg!=0x84d) turnipReads(0,pipe,reg,value);
        })) return false;
        phase=StartCp;
        return healthy() && memoryOK();
    }
    // normalMode() and configureColor() without what they check of the old ring: out of the mode the CP comes up in (this
    // platform has no ZAP image), then the GMEM's end, which belongs behind that.
    bool turnipNormal() {
        phase=ModeCheck;
        cp.mode=io.rd(0xf400);
        if (cp.mode>secure || io.rd(0xf802) || io.rd(0xf803) || io.level()!=2 || !idle()) return false;
        phase=ModeReadback;
        if (cp.mode==1) {
            transition=1;
            io.wr(0xf400,0);
        }
        if (!wait(0xf400,~0u,0,100) || !idle()) return false;
        // On a CP that runs, in this mode and idle, all but that one have read back on the Surface; the last six were never written.
        if (!turnipGroups(false,[&](unsigned pipe,unsigned reg,unsigned value) {
            if (turnipReads(1,pipe,reg,value)) return;
            io.wr(reg,value);
            turnipReads(2,pipe,reg,value);
        })) return false;
        phase=Verified;
        if (!onRenderPipe([&]() {
            priorLimit=io.rd(0x8e09);
            if (priorLimit==~0u || priorLimit==0xdeafbead) return false;
            io.wr(0x8e09,gmemLimit);
            limit=io.rd(0x8e09);
            return limit==gmemLimit;
        })) return false;
        turnipGate();
        return healthy();
    }
    // 27.3-0.0.23. The hardware's clock gating: blocks of the GPU without work get no clock. Linux switches it on as the last step
    // of the GPU's start (a8xx_gpu.c, a8xx_set_hwcg, with the values for the X2-85 and its smaller sibling, which is this chip:
    // read as a specification), and so does upstream's driver for its tablet (A830Cp::enableHwcg). Nobody did here until now: every
    // block ran all the time, at 1350 MHz too. GATED: what the transfer's status read, with bit 31 once the override is off;
    // where the transfer does not end the clocks stay on, as in Linux.
    unsigned gated=0;
    void turnipGate() {
        io.wr(0x10b,0x702);
        io.wr(0x23b09,0); io.wr(0x23b0a,0x110111); io.wr(0x23b0b,0x55555);
        io.wr(0x9a,1); io.wr(0x9b,1); io.wr(0x9c,1);
        for (unsigned i=0;i<10 && !((gated=io.rd(0x9f))&1);i++) io.delay(1);
        if (!(gated&1)) return;
        io.wr(0x9a,0);
        gated|=1u<<31;
    }
    // 27.3-0.0.21: the desktop's frames, as the native route has had them since rc22 (MetalBridge.h, presentNative): the GPU copies a
    // frame to the one of two pictures that is not on the screen, and the display engine changes over between two refreshes. Of that
    // route's gate only what the display calls is here; its clients never get that far (NativeService.h answers them by otherRoute).
    // Everything runs under the lease of the Broker.
    // 27.3-0.0.22: the frames that took long, for the journal (GpuDriver.h). The display's thread writes one and then counts it.
    static constexpr unsigned longKept=32;
    struct Long {unsigned at,us;char who[88];} longs[longKept]{};
    unsigned longCount=0, longSince=0;
    // A row of the frequency table, as nativeVote(). Of the service's thread.
    unsigned otherVote(unsigned level) {
        if (!level || level>votes.levels) return 1;
        unsigned vote[]={0,1,level,votes.bwOf[level]};
        const unsigned kept=acks;
        const bool ok=exchange(30,vote,4);
        acks=kept;
        return ok ? 0:2;
    }
    enum : unsigned { NotShown, Tried, Showing };
    unsigned showing=NotShown, showCode=0, showLost=0;
    unsigned otherPoll() {
        auto &view=nativeView();
        if (!view.scan || Broker::read(view.scanned)) return screen->p.error ? 3:0;
        const int there=turnip::shown();
        if (there<0) return otherLost();
        const unsigned took=io.ticks()-view.since;
        auto &slow=longs[longCount%longKept];
        if (took>=50000 && longSince!=view.since) {
            longSince=view.since;
            slow.at=io.ticks();slow.us=0;
            slow.who[0]=0;
            turnip::busyWith(slow.who,sizeof(slow.who));
        }
        if (there) {
            if (longSince==view.since) {slow.us=took;__atomic_store_n(&longCount,longCount+1,__ATOMIC_RELEASE);}
            view.busyUs+=took;
            Broker::store(view.since,0);
            Broker::store(view.scanned,1);
        }
        return 0;
    }
    // From here on the CPU copies.
    unsigned otherLost() {
        ++showLost;
        screen->p.error=60;
        return 3;
    }
    unsigned otherDrain() {
        auto &view=nativeView();
        for (unsigned i=0;view.scan && !Broker::read(view.scanned);i++) {
            if (const unsigned code=otherPoll()) return code;
            if (Broker::read(view.scanned)) break;
            // A second, as the display waits for a picture it reads itself.
            if (i>=1000) return otherLost();
            io.pause(1);
        }
        return 0;
    }
    unsigned otherScan(const FrameSource &src,unsigned slot) {
        if (screen->p.error) return 3;
        const unsigned code=turnip::show(src.memory,src.offset,slot);
        if (code==turnip::ShowLost) return otherLost();
        if (code) return code;
        auto &view=nativeView();
        Broker::store(view.scanned,0);
        const unsigned now=io.ticks();
        Broker::store(view.since,now ? now:1);
        return 0;
    }
    static unsigned otherRefuse(void *) {return 2;}
    static constexpr NativeGate otherGate{otherRefuse,
        [](void *,uint64_t,unsigned,unsigned,uint64_t (*)(void *,unsigned),void *) {return 2u;},
        [](void *,uint64_t,unsigned) {return 2u;},[](void *,const NativeCall *,unsigned,unsigned *) {return 2u;},
        [](void *,unsigned) {return 2u;},[](void *,unsigned) {return 2u;},
        [](void *o) {return static_cast<Trial *>(o)->otherPoll();},[](void *o) {return static_cast<Trial *>(o)->otherDrain();},
        [](void *o,const FrameSource &src,unsigned slot) {return static_cast<Trial *>(o)->otherScan(src,slot);},
        [](void *o) {Broker::store(static_cast<Trial *>(o)->nativeView().scanned,0);return 0u;},[](void *,unsigned) {return 2u;},
        [](void *,unsigned,uint64_t,unsigned,unsigned,uint64_t (*)(void *,unsigned),void *) {return 2u;},
        [](void *,unsigned,uint64_t,unsigned) {return 2u;},[](void *,unsigned,const NativeCall *,unsigned,unsigned *) {return 2u;},
        [](void *,unsigned) {return 2u;}};
    // Once the display is lit and its engine looked at (GpuDriver.h, attach): its pictures become the GPU's, and the display's thread
    // may use them. Until then, and where any of it fails, the CPU copies.
    void turnipShow() {
        auto *b=io.liveBroker();
        if (showing==Tried || !b || !b->trace.data || !b->console || !io.lit(*b) || showing==Showing) return;
        showing=Tried;
        showCode=Broker::read(b->state)!=Broker::Cold ? ~0u:turnip::showOpen(b->dpu.base,panelWidth,panelHeight,packedRow);
        if (!showCode) {
            screen=b;
            b->context=this;
            b->now=[](void *o) {return static_cast<Trial *>(o)->io.ticks();};
            // Asked for by nativeReady(), and never called: present(), erase() and compose() refuse on this route.
            b->run=[](void *,Job,Shape) {return false;};
            // What the native route finds out with its first two frames: a surface can be read where it is, and through the caches.
            b->p.verifiedSource=b->p.verifiedWB=1;
            b->trace.data->view={};
            b->trace.data->gate=&otherGate;
            Broker::store(b->trace.data->nativeDesktop,1);
            showing=Showing;
            Broker::store(b->state,Broker::Open);
        }
        io.recordShow(*this);
    }
    // Before the GPU goes: no copy is under way, and the display's thread starts none.
    void turnipHide() {
        if (showing!=Showing) return;
        Broker::store(screen->closing,1);
        while (!screen->detach()) io.pauseLayer();
        Broker::store(screen->trace.data->nativeDesktop,0);
        showing=Tried;
        screen=nullptr;
    }
    // The service thread stands in for the interrupts this driver does not take. A page fault of a program's is the core's to
    // deal with; one of the GMU's, or the GMU's own alarm, ends the service.
    bool turnipServe() {
        unsigned said=io.ticks();
        otherServes=true;
        for (;;otherRounds++) {
            if (io.leaving()) {otherEnd=1;break;}
            if (!turnip::round()) {otherEnd=2;break;}
            io.turnipHeard();
            if (domain.capture(Gfx,mem,faults[Gfx])) {
                if (++otherFaults<=8) durable=io.trap(stage,Gfx,faults[Gfx]) && durable;
                if (faults[Gfx].valid) turnip::faulted(uint64_t(faults[Gfx].hi)<<32|faults[Gfx].lo);
                domain.forget(Gfx,faults[Gfx]);
            }
            global|=domain.read(0x48);
            if (domain.capture(Micro,mem,faults[Micro])) {
                mmuFault|=faults[Micro].error();
                durable=io.trap(stage,Micro,faults[Micro]) && durable;
            }
            if (mmuFault || global || !healthy()) {otherEnd=3;break;}
            turnipShow();
            io.turnipTune(*this);
            // What the core says of itself: every ten seconds in the first minute, every minute after.
            const unsigned now=io.ticks();
            if (now-said>=(otherSaid<6 ? 10000000u:60000000u)) {
                said=now;++otherSaid;
                io.recordTurnip(*this,turnip::Running,otherRounds);
            }
            io.pause(turnip::pending() ? 1:4);
        }
        turnipHide();
        io.turnipCool(*this,otherEnd!=1);
        otherServes=false;
        turnip::stop();
        durable=io.recordTurnip(*this,turnip::Stopped,otherEnd) && durable;
        return otherEnd==1;
    }
    bool turnipRun() {
        if (!mark(Engine)) return false;
        using T=Trial;
        turnip::Setup s{};
        s.bus={this,
            [](void *c,uint32_t at) -> uint32_t {return static_cast<T *>(c)->io.rd(at);},
            [](void *c,uint32_t at,uint32_t value) {static_cast<T *>(c)->io.wr(at,value);},
            [](void *c,uint32_t at) -> uint32_t {return static_cast<T *>(c)->domain.read(at);},
            [](void *c,uint32_t at,uint32_t value) {static_cast<T *>(c)->domain.put(at,value);},
            [](void *c,uint32_t at,uint64_t value) {static_cast<T *>(c)->io.mmuWide(at,value);},
            [](void *c,uint32_t us) {static_cast<T *>(c)->io.delay(us);},
            [](void *c,bool privileged) {return static_cast<T *>(c)->turnipPrepare(privileged);},
            [](void *c) {return static_cast<T *>(c)->turnipNormal();},
            [](void *c) {T *t=static_cast<T *>(c);return t->healthy() && t->memoryOK();},
            [](void *c,uint32_t step,uint64_t value) {
                T *t=static_cast<T *>(c);
                // From here on the microcode may run, and shutdown() has to halt it.
                if (step>=turnip::Engine) t->engine=true;
                t->durable=t->io.recordTurnip(*t,step,value) && t->durable;
            },
            [](void *c,const char *line) {static_cast<T *>(c)->io.turnipLine(line);}};
        s.id0=domain.id0; s.id1=domain.id1; s.id2=domain.id2; s.contexts=domain.cb;
        s.bank=Gfx; s.asid=Gfx+1;
        // Domain::bind gave its first two free slots to streams 0 and 1, the GPU's and LPAC's, both on the GPU's bank.
        s.slot=domain.slots[0]/4; s.lpacSlot=domain.slots[1]/4;
        s.sqe=images.sq+1; s.aqe=images.aq+1; s.sqeBytes=images.sqSize-4; s.aqeBytes=images.aqSize-4;
        s.privileged=route==1;
        // What NativeService.h has told Turnip of this GPU since rc8: Mesa's id of it (shader_abi.h of drivers/gpu/turnip has
        // the same), the GMEM as measured, the layout of stage 10. The shader cores are Mesa's count for the X2-85.
        s.chip=0x44070031; s.gmemBytes=gmem; s.gmemBase=0x4000000; s.trapBase=0x1fffffffff000ull;
        s.highestBankBit=layout::highestBankBit;
        s.swizzle=(layout::level2Off ? 0:2)|(layout::level3Off ? 0:4);
        s.ubwc=5; s.macrotile=1; s.cores=6;
        s.compressor=layout::compressor; s.caches=cacheControl;
        // Upstream's default for its tablet (board/Sm8750Gpu.h): three quarters of the memory, 2 GiB left over, 4 GiB at least.
        const uint64_t all=io.memoryBytes()>>20, most=all*3/4, spare=all>2048 ? all-2048:0;
        const uint64_t cap=(most<spare ? most:spare)/256*256;
        s.budget=(cap<4096 ? 4096:cap)<<20;
        s.service=io.service();
        const unsigned code=turnip::start(s,other);
        durable=io.recordTurnip(*this,turnip::Idle,code) && durable;
        // Stopped before shutdown() takes the GPU's power, whatever the start had reached.
        if (code) turnip::stop();
        return !code && turnipServe();
    }
#endif
    bool execute(unsigned facts) {
        el=io.level();
        if (!mark(Evidence) || facts!=M7_REQUIRED || el!=2 ||
            !mark(Payload) || !images.valid() || !mark(Allocation) || !stageMemory() ||
            !mark(CommandDb) || !io.readVotes(votes) || !io.open() ||
            !mark(Power) || !power.up() || !mark(Clocks) || !power.clocks() ||
            !mark(Ownership)) return false;
        accepted=ownership();
        if (!accepted || !io.initPlatform()) return false;
        mask=io.rd(0x9e000/4+0x87);
        chip=M7GpuGeometry(0x44060000,mask,&gmem);
        if (chip!=0x44060030 || !mark(Mapping) || !domain.bind(mem)) return false;
        mapped=true;
        if (domain.id0!=0x7c017e19 || domain.id1!=0x40000019 || domain.id2!=0x5522) return false;
        if (!mark(Firmware) || !startMicro()) return false;
#ifdef SURFACE_TURNIP
        if (route) return turnipRun();
#endif
        return runRing() && rasterize();
    }
    void recordDrain(unsigned event) {
        durable=io.recordDrain(*this,event) && durable;
    }
    // Keep the last execution poll intact. Shutdown has its own bounded
    // polls and raw values, even if an earlier command failed.
    bool pollStop(unsigned word,unsigned bits,unsigned target,unsigned &value) {
        for (unsigned i=0;i<2000;i++) {
            value=io.rd(word);
            if (value==~0u) break;
            if ((value&bits)==target) return true;
            io.delay(5);
        }
        return false;
    }
    bool finishRing() {
        if (!engine) return true;
        cpStopped=false;
        bool live=snapshot(StopCp);
        rptr=io.rd(0x806); gpuFault=io.rd(0x8b5); status=io.rd(0x6a);
        drain.first=drain.last=cp.sqe;
        // The final fence, pointers and idle status are checked while the
        // OOB vote is held. SQE halt is a recovery request, not an idle ACK.
        if (live && !cp.mode && !(cp.busy&~1u) && rptr==tail &&
            wptr==tail && seen==cookie && !gpuFault && !(status&~1u) &&
            !(io.rd(0x12)&~1u) && io.rd(0x807)==tail && ringSetup()) {
            if (completedMismatch()) drain.path=3;
            else if (render.pass==RecoveryCopy && !render.why && graphicsOK()) drain.path=1;
            else if (!commands && idleBeforeDraw()) drain.path=4;
            if (drain.path) return true;
        }
        commands=false;
        drain.path=2;
        if (io.rd(0x1f7e8)&3) return drain.error(SqeHalt);
        io.wr(0x815,3);
        drain.first=io.rd(0x815);
        drain.last=drain.first;
        return (drain.first!=~0u && pollStop(0x815,3,3,drain.last)) || drain.error(SqeHalt);
    }
    // X2-85 A8xx CX. Read back each request and require a fresh ACK
    // after a low baseline. Never write to a foreign halt request.
    bool cxCycle(bool prime) {
        if (io.rd(0x3c45)) return drain.error(BusInUse);
        unsigned client=0,arbiter=0;
        io.wr(0x3c45,1);
        bool first=io.rd(0x3c45)==1;
        if (!first || !pollStop(0x3c46,1,1,client)) drain.error(ClientAck);
        else {
            io.wr(0x3c45,2);
            bool second=io.rd(0x3c45)==2;
            if (!second || !pollStop(0x3c46,2,2,arbiter)) drain.error(ArbiterAck);
            else if (!prime) drain.cxLatch=3;
        }
        if (!prime) {drain.client=client;drain.arbiter=arbiter;}
        io.wr(0x3c45,0);
        if (io.rd(0x3c45) || !pollStop(0x3c46,3,0,drain.clear))
            drain.error(prime ? BusInUse:BusRelease);
        return !drain.why;
    }
    bool drainBus() {
        if (!oob) return drain.error(BusInUse);
        unsigned start=io.ticks();
        drain.request=io.rd(0x3c45);
        drain.initialAck=drain.clear=io.rd(0x3c46);
        if (drain.request || drain.initialAck==~0u) return drain.error(BusInUse);
        drain.gxRequest=io.rd(0xa);
        drain.gxInitial=io.rd(0xb);
        if (drain.gxRequest || drain.gxInitial) return drain.error(GxHalt);
        if (drain.path!=2) {
            // Like X1E enterSlumberLocked, keep the CP fenced and drop
            // OOB before waiting for GMU idle. RBBM is for hangs only.
            drain.order=DrainState::IdleCx;
            return true;
        }
        // Snapintosh X2-85 hard recovery uses GX 0xa/b, not X1E 0x16/17.
        drain.order=DrainState::RecoveryGx;
        drain.retry=!!(drain.initialAck&3);
        io.wr(0xa,1);
        if (io.rd(0xa)!=1 || !pollStop(0xb,1,1,drain.gxAck)) drain.error(GxHalt);
        else {
            // r20 saw 0/3 before the first request. A zero write alone
            // cannot clear a latched ACK. Prime once if needed, require a
            // zero baseline, then collect evidence from a *fresh* cycle.
            drain.clear=io.rd(0x3c46);
            if (io.rd(0x3c45) || drain.clear==~0u) drain.error(BusInUse);
            else if (drain.clear&3) {
                drain.prime=1;
                cxCycle(true);
            }
            if (!drain.why) {
                if (io.rd(0x3c46)&3) drain.error(BusInUse);
                else cxCycle(false);
            }
        }
        // Always unwind our own GX request, even after a CX timeout.
        io.wr(0xa,0);
        drain.gxRequest=io.rd(0xa);
        if (!pollStop(0xb,1,0,drain.gxClear) || drain.gxRequest) drain.error(GxRelease);
        drain.heldUs=io.ticks()-start;
        if (drain.why) return false;
        drain.beforeDrop=1;
        return true;
    }
    bool idleBus() {
        drain.prePower=drain.power;
        drain.preReq=io.rd(0x3c45);
        drain.preAck=io.rd(0x3c46);
        if (drain.preReq || drain.preAck==~0u) return drain.error(BusInUse);
        if (drain.order==DrainState::RecoveryGx) return true;
        // On this board HALT_ACK can already be 3 with HALT=0 while
        // the CP runs. Do not manufacture an ACK edge or use this level
        // as proof. A fenced, healthy live GX may instead enter slumber
        // entirely via GMU. Require a real power transition below.
        if (drain.path==3 && recoveryCheck && commands && !drain.idle &&
            !(drain.prePower&3) && drain.initialAck==3 && drain.afterDrop==3 &&
            drain.preAck==3 && !io.rd(0x3c45) && io.rd(0x3c46)==3) {
            drain.order=DrainState::GmuOnly;
            return true;
        }
        unsigned start=io.ticks();
        if (drain.preAck&3) {
            drain.retry=drain.prime=1;
            if (!cxCycle(true)) return false;
        }
        if (io.rd(0x3c46)&3) return drain.error(BusInUse);
        bool ok=cxCycle(false);
        drain.heldUs=io.ticks()-start;
        return ok;
    }
    bool stoppedBus() {
        // Called only after HFI 33 and two independent AO/GX samples.
        // A stale ACK alone, a partial halt or an acquired request is
        // never sufficient for reusing the address space.
        drain.postReq=io.rd(0x3c45);
        drain.postAck=io.rd(0x3c46);
        if (drain.postReq || (drain.postAck!=0 && drain.postAck!=3))
            return drain.error(BusRelease);
        return ((drain.power&1) && !io.rd(0x3c45) && io.rd(0x3c46)==drain.postAck)
            || drain.error(BusRelease);
    }
    bool waitIdle() {
        // From OOB release onwards use CX/GMU registers only. The trial
        // does not enable IFPC. Accept IFPC only with GX already off.
        bool idle=false;
        for (unsigned i=0;i<10000;i++) {
            drain.idle=io.rd(0x1f7e9);
            drain.power=io.rd(0x1f7e8);
            if (drain.idle==~0u || drain.power==~0u) break;
            if (!drain.idle || (drain.idle==3 && (drain.power&1))) {idle=true;break;}
            io.delay(10);
        }
        if (!idle) return drain.error(GmuIdle);
        drain.counter=io.rd(0x1fc10);
        if (drain.counter==~0u) return drain.error(Counter);
        if (drain.counter) io.wr(0x1fc10,0);
        return !io.rd(0x1fc10) || drain.error(Counter);
    }
    bool sleepGmu() {
        unsigned stop[3]{};
        // Keep the failing command's summary. The sixth reply is logged
        // separately regardless of the outcome of the render attempt.
        unsigned prev=request, irq=intr, duration=elapsedAck;
        unsigned savedIndices[]={txRead,txWrite,rxRead,rxWrite};
        Queue saved=q;
        bool ack=message(33,stop,3);
        if (!commands) {
            request=prev; intr=irq; q=saved; elapsedAck=duration;
            txRead=savedIndices[0];txWrite=savedIndices[1];
            rxRead=savedIndices[2];rxWrite=savedIndices[3];
        }
        return ack || drain.error(SleepReply);
    }
    bool collapsed() {
        io.wr(0x23b10,0);
        for (unsigned i=0;i<10000;i++) {
            drain.busy=io.rd(0x23b0c);
            drain.power=io.rd(0x1f7e8);
            drain.rpmh=io.rd(0x1f7e9);
            if (drain.busy==~0u || drain.power==~0u || drain.rpmh==~0u)
                return drain.error(DeviceFault);
            if (!(drain.busy&(1u<<30)) && (drain.power&1)) {
                if (++drain.stable==2) return true;
            } else drain.stable=0;
            io.delay(10);
        }
        return drain.error(drain.busy&(1u<<30) ? AoBusy:GxLive);
    }
    bool faultFree() {
        bool ok=memoryOK();
        if (firmware) {
            gmuFault|=io.rd(0x1f992)&(1u<<23);
            ao|=io.rd(0x23b05);
        }
        return (ok && !gmuFault && !(ao&0x29)) || drain.error(DeviceFault);
    }
    void restoreWord(unsigned word,unsigned value,unsigned bit) {
        io.wr(word,value);
        if (io.rd(word)!=value) drain.mismatch|=1u<<bit;
    }
    void restoreControls() {
        restoreWord(0x1f986,0,0);
        restoreWord(0x1f984,0,1);
        restoreWord(0x1f985,0,2);
        if (configured) {
            for (unsigned i=0;i<4;i++) restoreWord(0x3c03+i,gbif[i],3+i);
            restoreWord(0x3c00,gbif[4],7);
            restoreWord(0x1f50b,gbif[5],8);
            restoreWord(0x1f9c8,prevDebug,9);
            restoreWord(0x23b11,prevRange,10);
            restoreWord(0x1fc10,prevCounter,11);
            restoreWord(0x23b10,prevFence,12);
        }
        restoreWord(0x1f7ec,fal[1],13);
        restoreWord(0x1f7ed,fal[0],14);
        // Restore interrupt masks last, only if the device is quiet.
        if (faultFree() && slumber && !drain.mismatch) {
            restoreWord(0x1f993,prevMasks[0],15);
            restoreWord(0x23b06,prevMasks[1],16);
            controlRestored=!drain.mismatch;
        }
        if (!controlRestored) drain.error(Controls);
    }
    void shutdown() {
        drain.start=io.ticks();
        bool drained=finishRing();
        if (armed) logIndex=io.rd(0x1f9c9);
        if (!faultFree()) drained=false;
        recordDrain(1);
        if (engine && drained) drained=drainBus() && faultFree();
        if (oob) io.wr(0x1f994,1u<<31);
        if (engine && drained) {
            // Diagnostic only. A post-release ACK is not a new request.
            drain.afterDrop=io.rd(0x3c46);
            drained=drain.afterDrop!=~0u && waitIdle() && faultFree() && idleBus() && faultFree();
            if (!drained && !drain.why) drain.error(DeviceFault);
        }
        recordDrain(2);
        if (ready) {
            slumber=drained && oob && !q.reason && sleepGmu();
            if (engine && slumber) cpStopped=collapsed() && stoppedBus() && faultFree();
        }
        recordDrain(3);
        if (firmware) {
            controlRestored=false;
            halted=false;
            if (cpStopped) {
                io.wr(0x1f800,1);
                halted=pollStop(0x1f800,~0u,1,drain.reset);
                if (!halted) drain.error(ResetCm3);
                else restoreControls();
            }
        }
        faultFree();
        recordDrain(4);
        // Retain the mappings, votes and wired pages on any uncertain
        // stop. Never put pages back into circulation under live DMA.
        if (cpStopped && halted) {
            if (!domain.restore()) drain.error(Detach);
            else if (!mem.pool.release() || !releaseApps() || !native.release()) drain.error(Unwire);
            else {
                released=true;
                releaseSource();
                if (!power.down()) drain.error(ClocksBack);
                else restored=controlRestored;
            }
        }
        recordDrain(5);
    }
    bool run(unsigned facts) {
        unsigned begin=io.ticks();
        commands=execute(facts);
        stopped=stage;
        shutdown();
        io.close();
        elapsed=io.ticks()-begin;
        stage=durable && commands && recoveryCheck && drain.path==3 && restored && !drain.why && slumber && acks==6+acdAcks &&
              !(ao&0x29) && !global && !mmuFault && !gmuFault &&
              !gpuFault && !(status&~1u) && rptr==wptr ? Complete:Cleanup;
        return io.checkpoint(*this) && stage==Complete;
    }
};
} // namespace m7

// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The GPU's start on the Surface: power, clocks, both banks of its SMMU, the GMU and its firmware, and the way back. Then the
// kernel core of turnip/ gets the GPU (turnipRun), and this driver goes on to look after its health, its clock and the frames
// that the display shows. Register and message formats are described in docs/en/surface-m7.md; the X1E bring-up order is adapted
// for the X2-85. Up to 27.3-0.0.23 two older ways to use the GPU were here as well: see deprecated/gpu.
#pragma once
#define M7_KERNEL
#include "GpuBoot.h"
#undef M7_KERNEL
#include "GpuRegisters.h"
#include "Broker.h"
#include "GpuEase.h"
#include "GpuOff.h"
#include "turnip/SurfaceTurnip.h"
#include "../../platform/QuietPace.h"

namespace m7 {
enum Stage : unsigned {
    Evidence=1, Payload, Allocation, CommandDb, Power, Clocks, Ownership,
    Mapping, Firmware, HfiReady, Performance, Bandwidth, Core, Start, Vote,
    Graphics, Engine, Cleanup=21, Complete        // as the journals have counted them since M7
};
enum Phase : unsigned { NoPhase, Inspect, BusReady, Program, StartCp, Verified=12, ModeCheck, ModeReadback };
enum CpEvent : unsigned { Entry=1, Configured, StopCp=7 };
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
    enum : unsigned { RecoveryGx=2 };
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
    // 27.3-0.1.1: what the chip says of its own highest frequency (CX_MISC_SW_FUSE_FREQ_LIMIT_STATUS, whose low nine bits Linux reads as
    // 0, 284, 357 or 388 for 0, 1350, 1700 and 1850 MHz: a6xx_read_speedbin). For the journal.
    unsigned rated=0;
    unsigned request=0, intr=0, rptr=0, wptr=0, gx=0;
    unsigned phase=NoPhase, initialRead=0, initialWrite=0, irqMask=0, secure=0, sqeState=0, busy=0;
    unsigned el=0, transition=0;
    // GX-local state. Only the cold, single-owner X2-85 path reaches it.
    unsigned uche=0, cche=0, ways=0, aperture=0, priorLimit=0, limit=0;
    CpState cp{};
    DrainState drain{};
    unsigned mmuFault=0, gmuFault=0, gpuFault=0, global=0, status=0, restored=0;
    unsigned oldFw=0, oldHfi=0, held=0, accepted=0;
    // The GMU as a cold boot leaves it (X1EAdrenoGmu.cpp, eaa3489). Never treat a sticky HFI_CTRL_STATUS as an answer to a new vote.
    bool ownership() {
        oldFw=raw=io.rd(0x1f81c);
        oldHfi=intr=io.rd(0x1f980);
        held=io.rd(0x1f800);
        return !oldFw && !oldHfi;
    }
    unsigned sub=0, bootResult=0, hfiResult=0, ao=0, priorAo=0, logIndex=0;
    unsigned txRead=0, txWrite=0, rxRead=0, rxWrite=0, elapsedAck=0, acks=0;
    FaultRecord faults[2]{};
    unsigned prevMasks[2]{}, gbif[6]{}, fal[2]{};
    unsigned prevRange=0, prevDebug=0, prevFence=0, prevCounter=0;
    bool configured=false, armed=false, controlRestored=true;
    bool firmware=false, ready=false, oob=false, engine=false, mapped=false, ended=false;
    bool serving=false;         // the core of turnip/ runs (turnipServe): the GPU's bank is not this driver's
    bool durable=true, cpStopped=true, slumber=true, halted=true, released=false;
    Trial(IO &bus,Pool &pool,Images files) : io(bus), mem{pool},domain{bus},power{bus},images(files) {}
    bool memoryOK() {
        if (!mapped) return true;
        global|=domain.read(0x48);
        for (unsigned i=0;i<2;i++) {
            // 27.3-0.0.22: a vote looks here too, and while the core runs the GPU's bank is the core's: turnipServe() finds a
            // program's page fault there in its next round, and goes on.
            if (i==Gfx && serving) continue;
            if (!domain.capture(i,mem,faults[i])) continue;
            mmuFault|=faults[i].error();
            // Sync the first address before stopping CM3 or detaching the tables.
            durable=io.trap(stage,i,faults[i]) && durable;
        }
        return !(mmuFault|global);
    }
    bool mark(unsigned next) {
        if (!memoryOK()) return false;
        stage=next;
        return written(io.checkpoint(*this));
    }
    // In the first start nothing is done before the word of it is on the disk: if the machine ends there, that is all there is. Once the GPU works for programs the journal only tells. Until 27.3-1.1.18 it still
    // decided: when its file was full, after two hours of ordinary use or fifty starts of the GMU, or if the disk refused, no later start of the GMU went on, and a GPU that had to be brought back was lost for good.
    bool written(bool kept) {
        durable=kept && durable;
        return durable || serving;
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
        const bool told=written(io.recordReply(*this,id));
        return ok && (told || id==33);
    }
    // Whether the GMU is being asked for something, and when that was over the last time; for offWoke().
    unsigned talking=0, talkedAt=0;
    bool exchange(unsigned id,const unsigned *packetWords,unsigned n) {
        __atomic_store_n(&talking,1u,__ATOMIC_RELEASE);
        const bool ok=exchanged(id,packetWords,n);
        __atomic_store_n(&talkedAt,io.ticks(),__ATOMIC_RELAXED);
        __atomic_store_n(&talking,0u,__ATOMIC_RELEASE);
        return ok;
    }
    bool exchanged(unsigned id,const unsigned *packetWords,unsigned n) {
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
    // 27.3-1.1.12, GpuOff.h. The GPU may switch itself off when it has had nothing to do for offWanted microseconds: feature 9 of the GMU's messages, before its core starts, as Linux has it
    // (a6xx_hfi_feature_ctrl_msg). Firmware that refuses it runs as ever.
    unsigned offWanted=0, offTold=0;    // TOLD: what the GMU has agreed to since it was started; only a new start takes it back
    OffState off{};
    bool offAsk() {
        off.us=offTold=0;
        if (!offWanted) return true;
        unsigned feature[4]={0,9,1,unsigned(uint64_t(offWanted)*192/10)};
        if (message(11,feature,4)) {off.us=offTold=offWanted;return true;}
        auto *base=mem.at(hfi);
        const bool answered=q.refused(base);
        offFail(answered ? OffState::Refused:OffState::NoAnswer);
        if (!answered) return false;
        io.clean(base+28,4);
        io.wr(0x1f991,1);
        return healthy();
    }
    // Not again in this start; the next start of the GMU comes back without.
    void offFail(unsigned why) {
        offWanted=0;offProved=false;
        if (off.state==OffState::Ended) return;
        off.state=OffState::Ended;off.why=why;
        (void)io.offNote('-',off.us);
    }
    // For the service's thread, which may wait, and for it alone: the GMU keeps GX on from its answer until offLet(). False: it gave none, and nothing of GX may be touched.
    unsigned offHeld=0;
    bool offHold() {
        const unsigned how=io.guard.read(io.guard.on);
        if (!how || offHeld++) return true;
        ++off.holds;
        if (how==OffGate::Guarded && !offWake()) {offHeld=0;return false;}
        io.guard.vote(true);
        return true;
    }
    bool offWake() {
        const unsigned begin=io.ticks();
        unsigned got=0;
        off.held+=(io.rd(0x1f7e8)&3)!=0;
        io.wr(0x1f991,1u<<31);
        io.wr(0x1f994,1u<<30);
        const bool on=pollStop(0x1f992,1u<<31,1u<<31,got) && pollStop(0x1f7e8,3,0,got);
        io.wr(0x1f991,1u<<31);
        if (!on) {io.wr(0x1f994,1u<<31);return false;}
        const unsigned us=io.ticks()-begin;
        if (off.longest<us) off.longest=us;
        return oob=true;
    }
    void offLet() {
        if (!offHeld || --offHeld) return;
        io.guard.vote(false);
        if (io.guard.read(io.guard.on)!=OffGate::Guarded) return;
        oob=false;
        io.wr(0x1f994,1u<<31);
    }
    // For the interrupt's handler, which may not wait: what is on stays on until offDone(). Upstream's A830Irq::keepAlive, and GX has to be on as well. 0: it is not, and nothing of it may be touched;
    // 1: it always is; 2: it is held, and has to be let go.
    unsigned offAlive() {
        const unsigned how=io.guard.read(io.guard.on);
        if (!how) return 1;
        io.wr(0x1f7e4,1);
        for (unsigned i=0;i<100;i++) {
            if (!io.rd(0x23b10) && !(io.rd(0x1f7e8)&3)) {io.guard.hand(true);return 2;}
            io.delay(1);
        }
        __atomic_add_fetch(&off.closed,1u,__ATOMIC_RELAXED);
        // In the rehearsal it is on all the same, and that the fence said otherwise is the finding.
        if (how==OffGate::Rehearsed) {io.guard.hand(true);return 2;}
        io.wr(0x1f7e4,0);
        return 0;
    }
    // On a program's thread, with the rings locked.
    void offWoke(unsigned us,unsigned rested,unsigned left,unsigned lit) {
        off.woke(us,left,lit,io.ticks());
        unsigned n=0;
        while (n<OffState::wakeSteps-1 && us>=OffState::wakeTo[n]) ++n;
        __atomic_add_fetch(&off.wakeIn[n],1u,__ATOMIC_RELAXED);
        if (us>=500) {
            if (__atomic_load_n(&talking,__ATOMIC_ACQUIRE) || io.ticks()-__atomic_load_n(&talkedAt,__ATOMIC_RELAXED)<us+rested) __atomic_add_fetch(&off.talked,1u,__ATOMIC_RELAXED);
            __atomic_add_fetch(&off.lateRested,uint64_t(rested),__ATOMIC_RELAXED);
        }
        const unsigned after=off.us;
        if (after>=OffState::least && rested>after) __atomic_add_fetch(&off.rested,uint64_t(rested-after),__ATOMIC_RELAXED);
    }
    // The gate may have been opened in between; the vote is given back all the same.
    void offDone() {io.guard.hand(false);io.wr(0x1f7e4,0);}
    bool stageMemory() {
        if (!mem.build()) return false;
        q.init(mem.at(hfi));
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
            !offAsk() || !mark(Core) || !message(14,simple,2) || !mark(Start) || !message(10,simple,1))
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
        const bool told=written(io.recordCp(*this,event));
        return told && cp.mode<=1 && !cp.region && !cp.control && !cp.fault &&
               !(cp.irq&~1u) && cp.busy!=~0u && cp.rp==wptr && cp.wp==wptr &&
               !(cp.sqe&~3u) && (event<=Configured ? cp.sqe!=1 : cp.sqe==1) &&
               io.rd(0xf400)==cp.mode && !io.rd(0x62) && healthy() && memoryOK();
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
    Broker *screen=nullptr;     // while its pictures are the GPU's (turnipShow)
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
    // 27.3-0.0.16, since 27.3-0.0.17 in every start: TurnipMetal's kernel core on four rings (drivers/gpu/turnip/SurfaceTurnip.h).
    // The GPU is powered, the GMU runs and both SMMU banks are bound. ROUTE 1 has all of CP_APRIV_CNTL written before the CP starts, as
    // Linux and upstream have it (never run on the Surface); 2 leaves it as it resets, as every start did up to 27.3-0.2.8; 3 has the ring's
    // own privilege alone (GpuRegisters.h, ringLevelRegs), with which rings can be switched (RingTrial.h).
    unsigned route=2;
    turnip::Privilege privilege() const {return route==1 ? turnip::AllPrivilege:route==3 ? turnip::RingPrivilege:turnip::NoPrivilege;}
    turnip::Report other{};
    unsigned otherFaults=0, otherRounds=0, otherEnd=0, otherSaid=0;
    // The registers of the groups that did not read as they had been written: before the CP started, when it had, and after a
    // second write; the first of them (its pipe above bit 16) with what it read as.
    unsigned unset[3]{}, unsetAt=0, unsetRead=0;
    // The registers of GpuRegisters.h, before the CP starts, where a8xx_hw_init and upstream write them. Nobody there reads one
    // back: 27.3-0.0.16 did, and ended the start for RB_CMP_NC_MODE_CNTL, which reads as 6 for 0x20006 in every start since rc9.
    // Now it is counted, and turnipNormal() looks again. EACH gets the pipe, the register and its value.
    template<class F> bool turnipGroups(unsigned privilege,F each) {
        const auto all=[&](const auto &table) {
            for (const auto &r:table) if (!onPipe(r.pipe,[&] {each(r.pipe,r.reg,r.value);return true;})) return false;
            return true;
        };
        return all(clientRegs) && (privilege!=turnip::AllPrivilege || all(privilegedRegs)) &&
            (privilege!=turnip::RingPrivilege || all(ringLevelRegs)) && all(layoutRegs) && all(linuxRegs);
    }
    bool turnipReads(unsigned when,unsigned pipe,unsigned reg,unsigned value) {
        const unsigned got=io.rd(reg);
        if (got==value) return true;
        if (!unset[0] && !unset[1] && !unset[2]) {unsetAt=pipe<<16|reg;unsetRead=got;}
        ++unset[when];
        return false;
    }
    bool turnipPrepare(unsigned privilege) {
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
        if (!turnipGroups(privilege,[&](unsigned pipe,unsigned reg,unsigned value) {
            io.wr(reg,value);
            // CP_APRIV_CNTL does not read back.
            if (reg!=0x84d) turnipReads(0,pipe,reg,value);
        })) return false;
        phase=StartCp;
        return healthy() && memoryOK();
    }
    // Out of the mode the CP comes up in (this platform has no ZAP image), then the GMEM's end, which belongs behind that.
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
        if (!turnipGroups(turnip::NoPrivilege,[&](unsigned pipe,unsigned reg,unsigned value) {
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
    // 27.3-0.0.21: the desktop's frames (Broker.h, presentNative). The GPU copies a frame to the one of two pictures that is
    // not on the screen, and the display engine changes over between two refreshes. Everything runs under the lease of the Broker.
    // 27.3-0.0.22: the frames that took long, for the journal (GpuDriver.h). The display's thread writes one and then counts it.
    static constexpr unsigned longKept=32;
    struct Long {unsigned at,us;char who[88];} longs[longKept]{};
    unsigned longCount=0, longSince=0;
    Pictures pictures{};            // 27.3-1.1.7 (GpuEase.h)
    // Whether GX comes back as it was: what this driver has set up there, in the CP's lists (X285Lists.h) or not. Not the rings' own registers, which change with the ring.
    static constexpr unsigned offMost=160;
    unsigned offKept[offMost]{}, offIs[offMost]{}, offAt[offMost]{}, offCount=0;     // as they were, as they are, and which: the pipe above bit 16
    // 27.3-1.1.21. PC_VIS_STREAM_CNTL has what the last CP_SET_BIN_DATA5 said, as Mesa's descriptions have it (a6xx.xml, adreno_pm4.xml), and its bits 0 to 15 are a mask of bins in which 0 means the same as 1.
    // This driver writes 0, every picture drawn in tiles 1. On 27.3-1.1.20 that was taken for a loss before GX had been off once, and it stayed on for the whole start (measured). Only this bit: a loss of the
    // register still shows in the others.
    static constexpr unsigned offLoose(unsigned reg) {return reg==0x9e0d ? 1u:0u;}
    unsigned offFree[offMost]{}, offOdd[offMost]{};  // bits that change by themselves (offLearn), and those that are another just now in a rehearsal
    unsigned offDoubt=0, offDoubtJobs=0;
    unsigned offDiffers(unsigned i) const {return (offIs[i]^offKept[i])&~(offLoose(offAt[i]&0xffff)|offFree[i]);}
    bool offCompare(bool first) {
        unsigned n=0;
        off.unlike=off.which[0]=off.which[1]=off.which[2]=0;
        const auto one=[&](unsigned pipe,unsigned reg) {
            const unsigned v=io.rd(reg);
            if (n<offMost) {
                offIs[n]=v;offAt[n]=pipe<<16|reg;
                if (first) offKept[n]=v;
                else if (offDiffers(n)) {
                    if (!off.unlike++) {off.unlikeAt=pipe<<16|reg;off.was=offKept[n];off.is=v;}
                    if (n<96) off.which[n/32]|=1u<<n%32;
                }
            }
            ++n;
        };
        static constexpr unsigned general[]={0x10,0x11,0x62,0x9b,0x10b,0x440,0x5ec,0xe01,0xe10,0xe11,0xe12,0xf01,0xf02,0xf08,0xf400};
        for (const unsigned reg:general) one(0,reg);
        const bool ok=turnipGroups(turnip::NoPrivilege,[&](unsigned pipe,unsigned reg,unsigned) {one(pipe,reg);}) && onPipe(1,[&] {one(1,0x8e09);one(1,0x8e50);return true;});
        if (first) offCount=n;
        return ok && n<=offMost && n==offCount && !off.unlike;
    }
    // The same while nothing is under way. Every change of rings takes the registers of the 3D pipes from them, and the CP puts them back a moment later (measured, 27.3-0.0.19); 27.3-1.1.14 looked at such
    // moments as well, and gave up because of ten that read 0.
    enum Looked : unsigned {Same,Unlike,Spoilt};    // SPOILT: a job was there, or came into it, and it says nothing
    unsigned offLooked(bool first) {
        if (turnip::pending()) return Spoilt;
        const unsigned jobs=turnip::load().jobs;
        const bool same=offCompare(first);
        if (turnip::pending() || turnip::load().jobs!=jobs) {
            // What it has found is no finding.
            ++off.spoilt;
            off.unlike=off.unlikeAt=off.was=off.is=off.which[0]=off.which[1]=off.which[2]=0;
            return Spoilt;
        }
        // All of them, with what they were and are, into the journal. With FIRST there is nothing to be unlike, but the pipes could not be chosen.
        // In a rehearsal once for each change, for one that stays is looked at twenty times.
        bool news=off.state!=OffState::Rehearsal;
        for (unsigned i=0;i<offCount && i<offMost && !news;i++) news=offDiffers(i)&~offOdd[i];
        if (!same && !first && news) io.offUnlike(*this);
        return same ? Same:Unlike;
    }
    // The first one is no comparison.
    void offCounted(unsigned looked) {
        offCheckAt=io.ticks();
        ++off.compares;
        if (looked==Same) {off.tries=0;return;}
        ++off.tries;++off.unequal;
    }
    // Behind a comparison in a rehearsal. What is another now and as before later, without GX having been off, goes by what is drawn. Who would not see any more that the register has lost everything does not
    // learn it.
    void offLearn() {
        unsigned open=0;
        for (unsigned i=0;i<offCount && i<offMost;i++) {
            const unsigned now=offDiffers(i),back=offOdd[i]&~now;
            offOdd[i]=now;open+=now!=0;
            if (!back) continue;
            const unsigned seen=offKept[i]&~(offLoose(offAt[i]&0xffff)|offFree[i]);
            if ((seen && !(seen&~back)) || (!offFree[i] && off.own==OffState::ownMost)) {off.lasting=true;continue;}
            off.own+=!offFree[i];
            offFree[i]|=back;
            io.offOwn(offAt[i],back,offKept[i]);
        }
        off.open=open;
        const unsigned jobs=turnip::load().jobs;
        if (!open) offDoubt=0;
        else if ((!offDoubt || jobs!=offDoubtJobs) && ++offDoubt>OffState::doubtMost) off.lasting=true;
        offDoubtJobs=jobs;
    }
    // Behind a start of the GMU that has been asked to: GX is still held, as since startMicro(), and stays so until the first pause. Then it is looked at, and let go.
    bool offDue=false;
    void offBegin() {
        if (!off.us) return;
        off.state=OffState::Trying;
        offDue=true;
    }
    void offStart() {
        const unsigned looked=offLooked(true);
        if (looked==Spoilt) return;
        offDue=false;
        if (looked!=Same) {offFail(OffState::NoAnswer);return;}
        off.looks=off.tries=off.compares=off.unequal=off.spoilt=0;off.compared=off.entries;off.wasDark=false;
        offTried=0;
        io.guard.vote(true);
        offHeld=1;
        io.guard.store(io.guard.on,OffGate::Guarded);
        // A handler that came before the gate closed has no vote of its own. It is through long before this.
        io.delay(100);
        offLet();
    }
    // From now on GX stays on, and everybody may touch it. False: it does not come on, and then the gate stays closed.
    bool offEnd() {
        if (!io.guard.read(io.guard.on)) return true;
        if (!offHeld && !offHold()) return false;
        offOpen();
        return true;
    }
    void offOpen() {
        io.guard.store(io.guard.on,OffGate::Open);
        if (offHeld) io.guard.vote(false);
        offHeld=0;off.us=0;offDue=false;
        if (offSteadied) off.steadyUs+=io.ticks()-offSteadyAt;
        offSteadied=false;
        Pictures::store(pictures.rests,0);
    }
    // Pictures at every step of the panel that take nearly all of it: each wake is 0.25 ms of theirs, and the first job behind it is slower as well. With Mission Control on 27.3-1.1.17 there were 1.6 wakes to
    // a picture, and 12 to 13 percent of them took a refresh or longer instead of 9 to 10 (measured, two runs of each). So GX is left on until there has been none for a tenth of a second. A film's pictures
    // do not come at every step, and it goes on resting between them. debug.surface_gpu_off_steady, 0: it never is.
    static constexpr unsigned steadyFor=100000;
    bool offSteadied=false;
    unsigned offSteadyAt=0;
    void offSteady() {
        if (io.guard.read(io.guard.on)!=OffGate::Guarded) return;
        const unsigned tight=Pictures::read(pictures.tight),now=io.ticks();
        // The display's thread may have written it after this one has looked at the clock.
        const bool want=io.offSteadies() && tight && int(now-tight)<int(steadyFor);
        if (want && !offSteadied) {
            if (!offHold()) {offFail(OffState::NoAnswer);return;}
            offSteadied=true;offSteadyAt=now;++off.steady;
        } else if (!want && offSteadied) {
            offSteadied=false;off.steadyUs+=now-offSteadyAt;
            offLet();
        }
        Pictures::store(pictures.rests,!offSteadied && io.offSteadies());
    }
    // What may tell the first start of the GMU from a later one, for only behind a later one it switches the GPU off as it should (measured, 27.3-1.1.19). It is none of these:
    // on 27.3-1.1.20 all ten were the same each time (measured), GxSwitch too, of which it was thought that a later start takes back a wish of the system's. What it is nobody knows, so the other start stays. WHEN:
    // 0 behind the first start, 1 before another, 2 behind that. All of them are of the part that is always on, and have been read before.
    static constexpr unsigned offFactCount=10;
    void offFacts(unsigned when) {
        static constexpr unsigned at[offFactCount]={GxSwitch,GxState,0x23b10,0x23b13,0x1f7e4,0x1f7e5,0x1f7e8,0x1f7e9,0x1f7ec,0x1f7ed};
        unsigned is[offFactCount];
        for (unsigned i=0;i<offFactCount;i++) is[i]=io.rd(at[i]);
        io.offFacts(when,is,off.us);
    }
    // Whether it does what it says (OffEffect). If not, the GMU is started once more, as often as that helps, three times at the most; it stays on in any case.
    static constexpr unsigned offRemedies=3;
    bool offAgain=false;
    void offCheckEffect() {
        const bool counts=io.guard.read(io.guard.on)==OffGate::Guarded && !offSteadied && !io.resting();
        const auto load=turnip::load();
        const auto wakes=turnip::wakes();
        const uint64_t rested=__atomic_load_n(&off.rested,__ATOMIC_RELAXED);
        const unsigned now=io.ticks();
        off.effect.live(now,load.jobs,wakes.count,rested);
        if (!off.effect.look(counts,now,load.busyUs,load.jobs,wakes.count,rested)) return;
        offAgain=off.again<offRemedies;
        off.again+=offAgain;
        io.offIdle(off,offAgain);
    }
    // At each round of the service, with what was asked for (debug.surface_gpu_off). The GMU learns of it only when it starts, and that is done as after a hang (turnipRevive), with nothing under way.
    // False: the GPU did not come back.
    unsigned offAsked=0, offQuiet=0;
    bool offLook() {
        const unsigned now=io.ticks();
        if (io.guard.read(io.guard.on)==OffGate::Guarded) offWatch(now);
        else if (offDue) offStart();
        if (off.state==OffState::Rehearsal) offRehearse(now);
        offReopen();
        const unsigned want=offSelf(off.state==OffState::Ended ? 0:io.offWish(off.us),now);
        off.waiting=offDue;                         // it is asked for, but GX is held until there was a pause
        if (want==off.us && !(offAgain && want>=OffState::least)) {offAsked=0;return true;}
        // The rehearsal changes nothing for the GPU, nor does the word that it may sleep in the dark. So these wait for nobody.
        if (off.state==OffState::Rehearsal) {(void)offEnd();off.state=OffState::Not;offAsked=0;return true;}
        if (want==OffState::rehearse && !off.us) {
            off.state=OffState::Rehearsal;off.us=want;off.compares=off.tries=off.unequal=off.spoilt=off.open=off.own=0;off.lasting=false;offAsked=0;
            io.guard.store(io.guard.on,OffGate::Rehearsed);
            return true;
        }
        if (off.us==OffState::slumber) {off.state=OffState::Not;off.us=0;(void)io.offNote('+',0);return true;}
        // 27.3-1.1.19. Back to a GPU that is always on, and on again: the GMU is not started anew for that. It goes by the votes, and with one that nobody takes back GX stays on, as it does behind every start of
        // it. Until now each change was a start, and pairs.sh made hundreds of them. Not if something was wrong: then the GMU has to forget it.
        if (!want && off.us>=OffState::least && off.state!=OffState::Ended) {
            if (!offEnd()) {offFail(OffState::NoAnswer);return true;}
            offWanted=0;off.state=OffState::Not;offAsked=0;
            (void)io.offNote('+',0);
            return true;
        }
        if (want>=OffState::least && !off.us && want==offTold) {
            offAsked=0;
            // Nothing of what is handed in from here on ends without the address of its record (hardware/0011), and it is only let go in a pause.
            turnip::rests(true);
            if (offFirst(want)) {offWanted=off.us=want;++off.changes;offBegin();}
            return true;
        }
        if (want==OffState::slumber && !off.us && !offTold) {
            if (offFirst(want)) {off.state=OffState::On;off.us=want;napNeed=napLeast;napQuiet=0;}
            return true;
        }
        off.waiting=true;
        if (!offAsked) {offAsked=offQuiet=now|1;return true;}
        // A picture that is late because of this is late once. So it waits for a tenth of a second without work, or for two seconds where something is always being drawn. But never into a job: that one
        // would have to begin anew, so while somebody calculates without a pause it waits for him, however long he takes.
        const bool busy=turnip::pending();
        if (busy) offQuiet=now|1;
        const unsigned waited=now-offAsked;
        if (off.state==OffState::Ended ? busy && waited<1000000:busy || (now-offQuiet<100000 && waited<2000000)) return true;
        offAsked=0;offAgain=false;
        if (want>=OffState::least && !off.us && !offFirst(want)) return true;
        return offTurn(want<OffState::least ? 0:want);      // first back to what it was
    }
    // 27.3-1.1.21. It has ended for this start, and then somebody writes 0 by hand: the next value is a new beginning, with a rehearsal before it although it was asked for by hand. Until then that took a restart
    // of the machine. What has crashed the kernel stays barred all the same (offNote).
    bool offRedo=false;
    void offReopen() {
        if (off.state!=OffState::Ended) {(void)io.offAnew();return;}
        // First everything as it was: the GMU may still have to forget it.
        if (off.us || offAsked || io.guard.read(io.guard.on) || !io.offAnew()) return;
        io.offReopened(off);
        off.state=OffState::Not;off.why=OffState::None;off.self=OffState::Waits;
        off.again=0;off.effect={};
        offAgain=false;offRedo=true;
        io.guard.store(io.guard.refused,0u);io.guard.store(io.guard.refusedAt,0u);
    }
    // What of WISH is done just now while nobody has asked for anything by hand (OffState::Self).
    unsigned offLitAt=0;
    unsigned offSelf(unsigned wish,unsigned now) {
        if ((!io.offBySelf() && !offRedo) || wish<OffState::least || off.self==OffState::Clean) return wish;
        if (off.self!=OffState::Rehearses) {
            // The desktop is there and its pictures come from the GPU.
            if (showing!=Showing || Pictures::read(pictures.count)<OffState::selfPictures) {off.self=OffState::Waits;return 0;}
            if (!offLitAt) offLitAt=now ? now:1;        // never later than now
            if (now-offLitAt<OffState::selfSettled) return 0;
            off.self=OffState::Rehearses;
        }
        if (off.state!=OffState::Rehearsal) return OffState::rehearse;
        const bool refused=io.guard.read(io.guard.refused);
        if (refused || off.lasting) {
            (void)offEnd();
            off.self=OffState::Unclean;
            offFail(refused ? OffState::NoVote:OffState::Differs);
            io.offJudged(off);
            return 0;
        }
        if (off.compares<=OffState::selfCompares || off.open) return OffState::rehearse;
        static constexpr OffGate::Kind gates[]={OffGate::Thread,OffGate::Handler,OffGate::Fence};
        for (const OffGate::Kind kind:gates) if (!io.guard.read(io.guard.passed[kind])) return OffState::rehearse;
        off.self=OffState::Clean;
        io.offJudged(off);
        return wish;
    }
    // The word is on the disk before GX goes off for the first time. If it is still there at a later start, the machine ended meanwhile.
    bool offFirst(unsigned want) {
        // Not after a rehearsal that has found somebody without a vote.
        if (io.guard.read(io.guard.refused)) {offFail(OffState::NoVote);return false;}
        const unsigned why=io.offNote('?',want);
        if (why) {off.state=OffState::Ended;off.why=why;}
        return !why;
    }
    bool offTurn(unsigned want) {
        const bool open=off.us;                     // its note says so
        offWanted=want;
        if (!turnipRevive(Revival::Switch)) {
            offFail(OffState::NoAnswer);
            return false;
        }
        io.turnipFar(domain.cb+Gfx*page,true);
        if (!want && off.state!=OffState::Ended) {
            off.state=OffState::Not;
            if (open) (void)io.offNote('+',0);
        }
        return true;
    }
    // The whole GPU goes down while the display is dark and nobody has had a job for it for a while (GpuOff.h, slumber). The way down is the one of every shutdown, as far as the GMU's sleep, and then that of
    // a recovery; the way up is a recovery's. Meanwhile this thread waits here, the gate is closed, and who has a job waits in the core (turnip::doze). The part around it, with the SMMU, stays on, as
    // in a recovery. A job in the dark wakes it at once; if that comes soon, the next time has to be quiet for twice as long.
    static constexpr unsigned napLeast=2000000, napMost=64000000;
    unsigned napNeed=napLeast, napQuiet=0, napBusy=0;
    bool offNights=true;
    DrainState napDrain{};
    unsigned napKeep=0;                             // who held GX when it did not go: 1 an interrupt's handler, 2 a change of rings, 4 a thread's vote
    bool napLook() {
        // 27.3-1.1.20: also where it goes off between two pictures. There GX rests in the dark already, as long as nobody has a job; this takes the GMU down as well, and with it what it asks for.
        const bool between=off.us>=OffState::least && offProved && offNights && !offDue && io.offDarks();
        if ((off.us!=OffState::slumber && !between) || !io.resting()) {napQuiet=0;return true;}
        const unsigned now=io.ticks(),busy=turnip::load().busyUs;
        if (!napQuiet || turnip::pending() || busy!=napBusy) {napQuiet=now|1;napBusy=busy;return true;}
        if (now-napQuiet<napNeed) return true;
        napQuiet=0;
        return !turnip::doze() || nap();
    }
    bool nap() {
        const unsigned begin=io.ticks();
        // What is in force between two pictures: GX is held for the way down, and the GMU hears of it again on the way up.
        const unsigned between=off.us>=OffState::least ? off.us:0,wish=between ? between:unsigned(OffState::slumber);
        if (between && !offEnd()) {
            offFail(OffState::NoAnswer);
            turnip::halt(false);
            return turnipRevive(Revival::Power);
        }
        off.us=wish;                                    // what is shown meanwhile
        // Nothing of this goes to the disk, which rests as well: a start writes some twenty times.
        io.silent(true);
        revival={};
        revival.why=Revival::Switch;
        turnip::halt(true);
        const bool soft=napSleep();
        // Where it went wrong is gone once the GMU starts anew: the reason and the last step of a shutdown, and all the rest of it for the journal, which hears of it when it may be written again.
        napDrain=drain;
        napKeep=0;
        if (!soft) {
            off.napWhy=drain.why|(oob ? 0:1u<<8);
            napKeep=(io.rd(0x1f7e4)&1)|(io.rd(0x1f7e5)&1)<<1|(io.rd(0x1f992)>>31)<<2;
            // It has not let go of GX. Held again, the GPU's own side of the bus is halted as well before its power goes.
            if (drain.why==GmuIdle) (void)offWake();
        }
        // If the GMU did not do it, it is done as in a recovery, and not tried again. Once GX has been let go (oob) it may be off at any moment, and nothing of it is touched any more.
        bool good=turnipDark(oob && !(io.rd(0x1f7e8)&3),true);
        if (good) {
            io.guard.store(io.guard.on,OffGate::Guarded);
            const unsigned down=io.ticks();
            if (off.napDown<down-begin) off.napDown=down-begin;
            ++off.naps;
            io.offSay(off);
            while (soft && !io.leaving() && io.resting() && io.offWish(wish)==wish && turnip::quiet(20)) {}
            const unsigned up=io.ticks();
            offWanted=between;
            good=turnipStir() && turnipAgain();
            const unsigned end=io.ticks();
            if (good && off.napUp<end-up) off.napUp=end-up;
            if (!good) off.napWhy|=revival.step<<12|sub<<16;
            off.napMs+=(up-down)/1000;
            napNeed=up-down>=napMost ? napLeast:up-down>=10000000 ? napNeed:napNeed*2<napMost ? napNeed*2:napMost;
        } else off.napWhy|=revival.step<<12;
        io.silent(false);
        const bool refused=io.guard.read(io.guard.refused);
        if (!good || !soft) io.offNight(off,good,napKeep,revival.late);
        if (!soft) {
            const DrainState now=drain;
            drain=napDrain;
            (void)io.recordDrain(*this,8);          // a full journal is no fault of the GPU's
            drain=now;
        }
        // The GMU would not go to sleep, and is there again: then not once more in this start. What it does between two pictures has nothing to do with that.
        if (between && good && !refused) offNights=offNights && soft;
        else if (!good || !soft || refused) offFail(refused ? OffState::NoVote:OffState::NoAnswer);
        if (!good && !turnipRevive(Revival::Power)) return false;
        if (off.state==OffState::Ended) off.us=0;
        else if (between) offBegin();                   // OFF.US is what the GMU has agreed to
        else off.us=OffState::slumber;
        io.turnipFar(domain.cb+Gfx*page,true);
        return true;
    }
    // As far as the GMU's sleep, in which it has taken the power of GX and its votes back. 27.3-1.1.23: in the order of Linux (a6xx_gmu_shutdown, read as a specification), which neither halts the CP nor touches GX.
    // Until then it was the way of shutdown(), whose first step waits until the CP's switch (0x815) reads 3: on the Surface it reads 1 for ever (each of 66 recoveries, and the first rest in the dark ended there).
    // Early versions of this driver ended in this way: nine times the GMU slept (r6 to r18), and three times the bus's answer of an earlier halt was still there and was waited for in vain (r19 to r21), which Linux
    // does not do (measured). None of them had told the GMU to rest between pictures, so that part is Linux's word alone.
    // No ring has a job, nobody can hand one in (turnip::doze), and GX is the GMU's from the first line on.
    bool napSleep() {
        drain={};
        drain.start=io.ticks();
        drain.path=3;
        if (!faultFree()) return false;
        oob=false;
        io.wr(0x1f994,1u<<31);
        drain.afterDrop=io.rd(0x3c46);
        return waitIdle(offTold>=OffState::least) && faultFree() && idleBus() && haltCx() && faultFree() && sleepGmu() && collapsed() && stoppedBus() && faultFree();
    }
    // No client of the GPU's side asks the memory for anything, and nothing is under way.
    bool haltCx() {
        drain.request=io.rd(0x3c45);
        drain.initialAck=io.rd(0x3c46);
        io.wr(0x3c45,1);
        if (!pollStop(0x3c46,1,1,drain.client)) drain.error(ClientAck);
        else {
            io.wr(0x3c45,2);
            if (!pollStop(0x3c46,2,2,drain.arbiter)) drain.error(ArbiterAck);
            else drain.cxLatch=3;
        }
        io.wr(0x3c45,0);
        drain.clear=io.rd(0x3c46);
        return !drain.why;
    }
    // What offWatch() does when GX has been off, while it is on for certain. A register that differs here changes by itself, and would be taken for one that was lost.
    static constexpr unsigned offChecks=17;
    unsigned offTriedJobs=0;
    bool offProved=false;                           // in this start GX has been off and everything was there again, and nothing was wrong since
    unsigned offCheckAt=0, offTried=0;              // the last comparison; for how long GX has been going off
    bool offDim=false, offFresh=false;              // the display is dark; it was, and nothing has been compared since
    void offRehearse(unsigned now) {
        if (off.lasting || (off.compares>=offChecks && !off.open) || turnip::pending() || (off.compares && now-offCheckAt<1000000) || !offHold()) return;
        offCheckAt=now;
        const unsigned looked=offLooked(!off.compares);
        offLet();
        if (looked==Spoilt) return;
        if (off.compares) {
            offCounted(looked);
            if (looked!=Same && !off.unlike) off.lasting=true;      // the pipes could not be chosen
            else offLearn();
            return;
        }
        offCheckAt=now;++off.compares;
        for (unsigned i=0;i<offMost;i++) offFree[i]=offOdd[i]=0;
        off.open=off.own=offDoubt=0;off.lasting=false;
    }
    void offWatch(unsigned now) {
        const unsigned passed=off.look((io.rd(0x1f7e8)&3)!=0,now);
        if (io.guard.read(io.guard.refused)) {offFail(OffState::NoVote);return;}
        // It was off, and a job has woken it: is everything there again? The CP may still be at it, so once is not enough. If the vote found it off once more, no job has woken it, and nothing is looked at.
        // That goes on as long as it is in use, every second at first and later twice a minute, and at once when the display comes back, for the machine may have slept: 27.3-1.1.14 looked once, and nobody knows of the 2000 times after that.
        const bool trying=off.state==OffState::Trying;
        // Only the time in which there is work: when nobody wants anything there is nothing to compare, and nothing wrong with that. And once in a start is enough.
        const unsigned jobs=turnip::load().jobs;
        const bool works=jobs!=offTriedJobs || turnip::pending();
        offTriedJobs=jobs;
        if (off.entries && works) offTried+=passed<60000000-offTried ? passed:60000000-offTried;
        if (trying && !offProved && !off.compares && offTried>=60000000) {offFail(OffState::Unproven);return;}
        const bool dim=io.resting();
        offFresh|=offDim && !dim;
        offDim=dim;
        if (off.entries==off.compared || off.wasDark || turnip::pending()) return;
        if (!trying && !off.tries && !offFresh && now-offCheckAt<(off.compares<60 ? 1000000u:30000000u)) return;
        const unsigned found=off.held;
        if (!offHold()) {offFail(OffState::NoAnswer);return;}
        const unsigned looked=off.held==found ? offLooked(false):Spoilt;
        offLet();
        if (looked==Spoilt) return;
        off.compared=off.entries;
        offCounted(looked);
        off.relit+=offFresh;offFresh=false;
        if (looked==Same) {off.state=OffState::On;offProved=true;}
        else if (off.tries>=4) offFail(OffState::Differs);
    }
    // A row of the frequency table. Of the service's thread.
    unsigned otherVote(unsigned level) {
        if (!level || level>votes.levels) return 1;
        unsigned vote[]={0,1,level,votes.bwOf[level]};
        const unsigned kept=acks;
        // Where GX goes off by itself it is on for this. It was thought that a row told while GX is off is what makes one wake in a hundred take 1.8 ms instead of 0.24: that was wrong, 27.3-1.1.17 has as many
        // of them with this (measured). It stays until it is known what does (OffState::parts). With a job on it, it is on, and the clock is not kept waiting for a vote that it does not need. If GX does not
        // come on, offWatch() will find out.
        const bool held=io.guard.read(io.guard.on)==OffGate::Guarded && (io.rd(0x1f7e8)&3) && offHold(),ok=exchange(30,vote,4);
        if (held) offLet();
        acks=kept;
        return ok ? 0:2;
    }
    enum : unsigned { NotShown, Tried, Showing };
    unsigned showing=NotShown, showCode=0, showLost=0;
    unsigned otherPoll() {
        auto &view=screen->trace.data->view;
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
        // What the GPU has worked until now, counted by the look that shown() has just had.
        const unsigned busy=turnip::load().busyUs;
        const unsigned now=io.ticks();
        const auto *const pace=screen->trace.data->pointer.pace;
        const unsigned left=pace ? pace->clock.left(now):0;
        if (there ? pictures.ended(busy,now,left):pictures.overdue(busy)) turnip::hurry();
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
        auto &view=screen->trace.data->view;
        for (unsigned i=0;view.scan && !Broker::read(view.scanned);i++) {
            if (const unsigned code=otherPoll()) return code;
            if (Broker::read(view.scanned)) break;
            // Until 27.3-0.1.1 the GPU was given up after a second here, though a program was only busy with it. round() finds out whether it
            // hangs, and otherPoll() then sees it. Whoever ends the service has nobody to run round(), and waits for a second.
            if (i>=1000 && Broker::read(screen->closing)) return otherLost();
            io.pause(1);
        }
        return 0;
    }
    unsigned otherScan(const FrameSource &src,unsigned slot) {
        if (screen->p.error) return 3;
        // 27.3-1.0.21: where on the panel (drivers/display/PanelShift.h).
        auto &shift=screen->shift;
        shift.take(slot,io.seconds());
        const turnip::Placed part{src.width,src.height,src.row,src.left,src.top,src.shownWidth,src.shownHeight};
        const unsigned code=turnip::show(src.memory,src.offset,slot,shift.x[slot],shift.y[slot],src.width ? &part:nullptr);
        if (code==turnip::ShowLost) return otherLost();
        if (code) return code;
        auto &view=screen->trace.data->view;
        Broker::store(view.scanned,0);
        const unsigned now=io.ticks();
        Broker::store(view.since,now ? now:1);
        return 0;
    }
    static constexpr FrameGate otherGate{
        [](void *o) {return static_cast<Trial *>(o)->otherPoll();},[](void *o) {return static_cast<Trial *>(o)->otherDrain();},
        [](void *o,const FrameSource &src,unsigned slot) {return static_cast<Trial *>(o)->otherScan(src,slot);},
        [](void *o) {Broker::store(static_cast<Trial *>(o)->screen->trace.data->view.scanned,0);return 0u;}};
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
            b->trace.data->view={};
            __atomic_store_n(&b->trace.data->gate,&otherGate,__ATOMIC_RELEASE);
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
        __atomic_store_n(&screen->trace.data->gate,static_cast<const FrameGate *>(nullptr),__ATOMIC_RELEASE);
        showing=Tried;
        screen=nullptr;
    }
    // 27.3-0.8.2. The GPU does not go on: a program's work never ends, or its power processor has given up. Until now that was the end of it, and of
    // the desktop. The order is that of upstream's for its tablet (A830Recovery::recoverLocked and A830Gmu::forceOff of onepluspad-2pro-macos),
    // whose GMU and registers are of the same generation, and of Linux's (a8xx_recover, a6xx_gmu_force_off): nothing goes on the rings; the CP and
    // the bus are halted; the GMU is reset; the graphics part loses its power, and with it all that the GPU was at; then both start as the first
    // time, by the same code. The part of the chip around them, with the SMMU, stays on, so the programs' memory stays where they have it.
    // Linux takes the power of that part too, which would need the SMMU set up anew.
    struct Revival {
        enum : unsigned { Power=8, Switch=9 };      // WHY, beside those of turnip::Hang: the GMU, or the SMMU, has reported a fault; nothing is wrong, the GMU is to start anew (offLook)
        enum : unsigned { Halted=1, Reset, Dark, Awake, Micro, Command, Done };
        unsigned why=0, step=0, us=0, powered=0, tries=0;
        unsigned busy=0, read=0, written=0, fault=0, irq=0;                             // what the GPU was at
        unsigned late=0, votes=0, rail=0, asleep=0, awake=0, reset=0;                   // LATE: of the bus's four answers, those that did not come
        bool slept=false;                                                               // the power sequencer, and has to be woken
        turnip::Trouble trouble{};                                                      // behind a RingFailed
        turnip::Given given{};
        turnip::Report report{};
    } revival{};
    unsigned revivals=0, recent=0, recentAt=0;
    static constexpr unsigned mostRecent=8;     // in a minute. A program is shut out after three
    // The registers of the graphics rail's switch (gxclkctl at 0x3d64000 in glymur.dtsi, GDSC at 0x4024 of it as in Linux's gxclkctl-kaanapali.c),
    // and of the GPU's own power sequencer (RSCC at 0x3d50000).
    enum : unsigned { GxSwitch=0x68024/4, GxState=0x68028/4, Rscc=0x50000/4, RsccStatus=Rscc+4, RsccBusy=Rscc+0x101, RsccVote=Rscc+0x34a, RsccVotes=10, RsccStride=0xa8 };
    // 27.3-1.1.19. A start that fails is made again, from the beginning and with the GMU in reset and the graphics part without power in between, for longer each time. Only when the last one has failed the GPU is
    // given up, and with it the desktop. Whatever else the GMU was asked to do is left out of the later ones.
    static constexpr unsigned starts=4, darkMs[starts]={0,5,50,250};
    bool turnipRevive(unsigned why) {
        const unsigned now=io.ticks();
        if (!revivals || now-recentAt>=60000000) {recent=0;recentAt=now;}
        revivals+=why!=Revival::Switch;
        const bool may=why==Revival::Switch || ++recent<=mostRecent;
        const turnip::Trouble trouble=why==turnip::RingFailed ? turnip::trouble():turnip::Trouble{};
        bool blames=true;
        for (unsigned n=0;n<starts;n++) {
            if (turnipRestart(why,n,may,blames,trouble)) return true;
            if (!may) break;
            // The queues have been told who was at fault, and the next one of them is not.
            blames=blames && revival.step<Revival::Command;
            if (offWanted) offFail(OffState::NoAnswer);
        }
        return false;
    }
    bool turnipRestart(unsigned why,unsigned n,bool may,bool blames,const turnip::Trouble &trouble) {
        const unsigned begin=io.ticks();
        auto &r=revival;
        r={};
        r.why=why;r.tries=n+1;r.trouble=trouble;
        // Once the graphics part is off, a look at its registers ends the machine. Where it may go off by itself it has to be held first; if the GMU does not answer any more, nothing of it is touched
        // until it has been started anew.
        if (!n && why!=Revival::Switch) {
            if (io.guard.read(io.guard.on)==OffGate::Guarded) {off.hungUs=off.us;off.hungPower=io.rd(0x1f7e8);off.hungState=io.rd(0x1f7e9);}
            // Whoever is at fault, and also if it was not off then: for the rest of this start it stays on.
            offFail(OffState::Hung);
        }
        const bool on=offEnd() && oob && !(io.rd(0x1f7e8)&3);
        r.powered=on;
        if (why==Revival::Switch && !n) offFacts(1);
        if (on) {
            r.busy=io.rd(0x12);r.read=io.rd(0x806);r.written=io.rd(0x807);r.fault=io.rd(0x8b5);r.irq=io.rd(0x6a);
        }
        turnip::halt(on);
        bool ok=may && turnipDark(on,n);
        if (n) {
            io.restDark(darkMs[n]);
            ok=ok && turnipStir();
        }
        ok=ok && turnipAgain(blames);
        r.us=io.ticks()-begin;
        if (ok) {r.step=Revival::Done;offFacts(2);offBegin();}
        else off.failed(why,r.step,stage,sub,reg,raw,r.report.step,r.report.status);
        durable=io.recordRevival(*this) && durable;
        return ok;
    }
    // STAYS: it is not to start again yet; turnipStir() is for later then.
    bool turnipDark(bool on,bool stays=false) {
        auto &r=revival;
        r.step=Revival::Halted;
        const auto late=[&](unsigned word,unsigned bits,unsigned bit) {
            unsigned got=0;
            if (!pollStop(word,bits,bits,got)) r.late|=1u<<bit;
        };
        if (on) {
            io.wr(0x815,3);
            late(0x815,3,0);
            io.wr(0xa,1);
            late(0xb,1,1);
        }
        io.wr(0x3c45,1); late(0x3c46,1,2);
        io.wr(0x3c45,2); late(0x3c46,2,3);
        // The GMU: no interrupt, no hold on its power, and its votes for the rails have gone out. Then it is reset.
        io.wr(0x1f993,~0u); io.wr(0x23b06,~0u);
        io.wr(0x1f991,~0u); io.wr(0x23b04,~0u);
        io.wr(0x1f7ed,1); io.wr(0x1f7e4,0);
        for (unsigned i=0;i<RsccVotes;i++) {
            unsigned got=0;
            if (!pollStop(RsccVote+i*RsccStride,1,1,got)) r.votes|=1u<<i;
        }
        io.wr(0x23b14,7); io.wr(0x23b10,0);
        io.wr(0x1f800,1);
        if (!pollStop(0x1f800,1,1,r.reset)) return false;
        ready=oob=false;                    // it answers no message any more
        r.step=Revival::Reset;
        // The GMU switches the graphics rail; only now that it cannot, this does.
        if ((io.rd(0x1f7e8)&1)==0) {
            io.wr(GxSwitch,io.rd(GxSwitch)|1);
            (void)pollStop(GxState,1u<<15,1u<<15,r.rail);
        }
        io.wr(0x23b07,1);
        const bool slept=pollStop(RsccStatus,1u<<16,1u<<16,r.asleep);
        io.wr(0x23b07,0);
        io.wr(0x3c45,0);
        // As long as it is on, the GPU may still write where it wrote last.
        if (!(io.rd(0x1f7e8)&1)) return false;
        engine=false; cpStopped=true;
        r.step=Revival::Dark;
        r.slept=slept;
        return stays || turnipStir();
    }
    bool turnipStir() {
        auto &r=revival;
        if (r.slept) {
            unsigned still=0;
            io.wr(0x23b07,2);
            const bool woke=pollStop(0x23b08,2,2,r.awake) && pollStop(RsccBusy,~0u,0,still);
            io.wr(0x23b07,0);
            if (!woke) return false;
        }
        r.step=Revival::Awake;
        return true;
    }
    // From here on as in the first start: startMicro() finds the GMU as it was then, and turnip::revive() the GPU.
    bool microAgain() {
        // GX is off for certain, and startMicro() touches it only when it is on again.
        offOpen();
        restoreWords();
        io.wr(0x1f993,prevMasks[0]); io.wr(0x23b06,prevMasks[1]);
        // What it had reported until it was reset, and that the GPU is off (KGSL's gen8_gmu_register_config, as upstream has it).
        io.wr(0x1f991,~0u); io.wr(0x23b04,~0u);
        io.wr(0x1f7e9,15);
        for (unsigned bank=Gfx;bank<=Micro;bank++) {
            (void)domain.capture(bank,mem,faults[bank]);
            if (faults[bank].raw) domain.forget(bank,faults[bank]);
        }
        mmuFault=gmuFault=global=ao=0;
        drain={};
        configured=armed=false;
        slumber=halted=controlRestored=true;
        q={};
        q.init(mem.at(hfi));
        io.clean(mem.at(hfi),4*page);
        acks=0; acdAcks=0;
        if (acd==AcdOn) acd=AcdWanted;
        stage=Firmware;
        return startMicro();
    }
    bool turnipAgain(bool blames=true) {
        auto &r=revival;
        if (!microAgain()) return false;
        r.step=Revival::Micro;
        io.turnipAnew();
        if (!mark(Engine)) return false;
        // The job is at fault if it keeps the shader cores busy, or has the CP report an error: A830FaultBlamesClient of upstream. A CP that just
        // stands still can be the driver's fault, and the core blames a job that this happens to twice.
        const bool blame=blames && r.why!=turnip::RingFailed && r.why!=Revival::Power && r.why!=Revival::Switch && ((r.busy&1u<<22) || r.fault);
        r.step=Revival::Command;
        turnip::rests(off.us>=OffState::least);             // as the GMU has just been told (offAsk)
        return !turnip::revive(blame,r.report,r.given);
    }
    // The service thread stands in for the interrupts this driver does not take, and looks after the one it does (LineTrial.h). A page fault
    // of a program's is the core's to deal with; one of the GMU's, or the GMU's own alarm, ends the service.
    bool turnipServe() {
        unsigned said=io.ticks();
        surface6::QuietPace quiet{4,4,20,100,250};
        unsigned ended=0;
        serving=true;
        offFacts(0);
        for (;;otherRounds++) {
            if (io.leaving()) {otherEnd=1;break;}
            // A job that came after a rest runs at the low clock until this is done, so it comes before everything else.
            if (turnip::calling()) io.turnipTune(*this);
            if (!turnip::round()) {
                if (turnipRevive(turnip::hang())) {io.turnipFar(domain.cb+Gfx*page,true);continue;}
                turnip::stop();
                otherEnd=2;
                break;
            }
            io.turnipHeard();
            io.turnipFar(domain.cb+Gfx*page);
            if (domain.capture(Gfx,mem,faults[Gfx])) {
                if (++otherFaults<=8) durable=io.trap(stage,Gfx,faults[Gfx]) && durable;
                if (io.guard.read(io.guard.on)==OffGate::Guarded) {++off.faults;off.faultAt=faults[Gfx].lo;}
                if (faults[Gfx].valid) turnip::faulted(uint64_t(faults[Gfx].hi)<<32|faults[Gfx].lo);
                domain.forget(Gfx,faults[Gfx]);
            }
            global|=domain.read(0x48);
            if (domain.capture(Micro,mem,faults[Micro])) {
                mmuFault|=faults[Micro].error();
                durable=io.trap(stage,Micro,faults[Micro]) && durable;
            }
            if (mmuFault || global || !healthy()) {
                if (turnipRevive(Revival::Power)) {io.turnipFar(domain.cb+Gfx*page,true);continue;}
                turnip::stop();
                otherEnd=3;
                break;
            }
            turnipShow();
            io.turnipTune(*this);
            io.turnipNote();
            if (!offLook() || !napLook()) {turnip::stop();otherEnd=4;break;}
            offSteady();
            offCheckEffect();
            turnip::naps(io.offNap());
            io.offSay(off);
            // What the core says of itself: every ten seconds in the first minute, every minute after.
            const unsigned now=io.ticks();
            // 27.3-1.1.10: then together with the devices' journal, so that the disk is woken once for both (diagnostics/Beat.h).
            // 27.3-1.1.19: once its first file is full, after two hours, every ten minutes, so that the two files that follow it in turn hold a day.
            const unsigned every=otherSaid<6 ? 10000000u:io.later() ? 600000000u:60000000u;
            if (now-said>=every && (otherSaid<6 || io.together() || now-said>=every+12000000u)) {
                said=now;++otherSaid;
                io.recordTurnip(*this,turnip::Running,otherRounds);
            }
            // With the interrupt this look is only for one that gets lost, and for the clock. 27.3-0.9.18: a GPU that has done nothing for a quarter of a
            // second is looked at 50 times a second, if the interrupt tells of the next job's end. The first job after that does not wait for it, the first change of the clock up to 16 ms.
            const bool waits=turnip::pending();
            const auto line=turnip::heard();
            const bool worked=waits || line.ends!=ended;
            ended=line.ends;
            const unsigned rest=quiet.rest(now/1000,worked);
            turnip::rest(line.heed==turnip::Rely ? rest:waits ? 1:4);
        }
        turnipHide();
        // What ends here touches GX again. If it does not come on any more the gate refuses it, and shutdown() leaves it alone.
        if (!offEnd()) {offFail(OffState::NoAnswer);turnip::stop();otherEnd=4;}
        else if (off.state!=OffState::Ended) (void)io.offNote('.',0);
        if (otherEnd!=1) {off.state=OffState::Ended;off.why=OffState::Gone;off.us=0;off.waiting=false;}
        io.offSay(off);
        io.turnipCool(*this,otherEnd!=1);
        serving=false;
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
            [](void *c,uint32_t privilege) {return static_cast<T *>(c)->turnipPrepare(privilege);},
            [](void *c) {return static_cast<T *>(c)->turnipNormal();},
            [](void *c) {T *t=static_cast<T *>(c);return t->healthy() && t->memoryOK();},
            [](void *c,uint32_t step,uint64_t value) {
                T *t=static_cast<T *>(c);
                // From here on the microcode may run, and shutdown() has to halt it.
                if (step>=turnip::Engine) t->engine=true;
                t->durable=t->io.recordTurnip(*t,step,value) && t->durable;
            },
            [](void *c,const char *line) {static_cast<T *>(c)->io.turnipLine(line);},
            [](void *c,void (*handler)(void *),void *context) {return static_cast<T *>(c)->io.lineOn(handler,context);},
            [](void *c) {static_cast<T *>(c)->io.lineOff();},
            [](void *c) {return static_cast<T *>(c)->offHold();},
            [](void *c) {static_cast<T *>(c)->offLet();},
            [](void *c) -> uint32_t {return static_cast<T *>(c)->offAlive();},
            [](void *c) {static_cast<T *>(c)->offDone();},
            [](void *c,uint32_t us,uint32_t rested,uint32_t left,uint32_t lit) {static_cast<T *>(c)->offWoke(us,rested,left,lit);}};
        s.id0=domain.id0; s.id1=domain.id1; s.id2=domain.id2; s.contexts=domain.cb;
        s.bank=Gfx; s.asid=Gfx+1;
        // Domain::bind gave its first two free slots to streams 0 and 1, the GPU's and LPAC's, both on the GPU's bank.
        s.slot=domain.slots[0]/4; s.lpacSlot=domain.slots[1]/4;
        s.sqe=images.sq+1; s.aqe=images.aq+1; s.sqeBytes=images.sqSize-4; s.aqeBytes=images.aqSize-4;
        s.privilege=privilege();
        // What Turnip has been told of this GPU since rc8: Mesa's id of it (shader_abi.h of drivers/gpu/turnip has the same), the
        // GMEM as measured, the layout of GpuRegisters.h. The shader cores are Mesa's count for the X2-85.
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
        rated=io.rd(0x9e000/4+0x405);
        chip=M7GpuGeometry(0x44060000,mask,&gmem);
        if (chip!=0x44060030 || !mark(Mapping) || !domain.bind(mem)) return false;
        mapped=true;
        if (domain.id0!=0x7c017e19 || domain.id1!=0x40000019 || domain.id2!=0x5522) return false;
        if (!mark(Firmware) || !startMicro()) return false;
        return turnipRun();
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
    // The core has let go of its rings, or never had them: what the CP was at is not known here. It is halted, and the bus with it.
    // On the Surface 0x815 reads 1 behind the 3 (66 recoveries and the three endings in the kept journals that have tried it), so this fails there, and the end is the one of a recovery. That has always worked, and stays; napSleep() does
    // without it.
    bool finishRing() {
        if (!engine) return true;
        cpStopped=false;
        if (io.rd(0x1f7e8)&3) return drain.error(SqeHalt);
        (void)snapshot(StopCp);
        rptr=io.rd(0x806); gpuFault=io.rd(0x8b5); status=io.rd(0x6a);
        drain.first=drain.last=cp.sqe;
        drain.path=2;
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
        return !(drain.preReq || drain.preAck==~0u) || drain.error(BusInUse);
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
    bool waitIdle(bool rests=false) {
        // From OOB release onwards use CX/GMU registers only. Accept IFPC only with GX already off. RESTS: the GMU has been told to do that, and then only that is idle, as in Linux: a moment after the release it
        // is still on its way, and must not be asked to sleep in the middle of it.
        bool idle=false;
        for (unsigned i=0;i<10000;i++) {
            drain.idle=io.rd(0x1f7e9);
            drain.power=io.rd(0x1f7e8);
            if (drain.idle==~0u || drain.power==~0u) break;
            if ((!drain.idle && !rests) || (drain.idle==3 && (drain.power&(rests ? 3:1)))) {idle=true;break;}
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
        // Keep the summary of the last command before this one. Its reply has a line of its own in the journal.
        const unsigned prev=request, irq=intr, duration=elapsedAck;
        const unsigned saved[]={txRead,txWrite,rxRead,rxWrite};
        const Queue before=q;
        const bool ack=message(33,stop,3);
        request=prev; intr=irq; q=before; elapsedAck=duration;
        txRead=saved[0];txWrite=saved[1];rxRead=saved[2];rxWrite=saved[3];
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
    void restoreWords() {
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
    }
    void restoreControls() {
        restoreWords();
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
            else if (!mem.pool.release()) drain.error(Unwire);
            else {
                released=true;
                if (!power.down()) drain.error(ClocksBack);
                else restored=controlRestored;
            }
        }
        recordDrain(5);
    }
    // Until the system ends the core, or the GPU does not go on. True: it ended as asked, and everything is as it was before the
    // start. The GPU does not start again in this session either way: the programs have lost their device.
    bool run(unsigned facts) {
        const unsigned begin=io.ticks();
        ended=execute(facts);
        stopped=stage;
        shutdown();
        io.close();
        elapsed=io.ticks()-begin;
        stage=durable && ended && restored && !drain.why && slumber && !(ao&0x29) && !global && !mmuFault && !gmuFault ? Complete:Cleanup;
        return io.checkpoint(*this) && stage==Complete;
    }
};
} // namespace m7

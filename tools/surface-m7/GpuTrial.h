// SPDX-License-Identifier: BSD-2-Clause-Patent
// Gen8 cold-start experiment. Register and message formats are described in
// docs/en/surface-m7.md. The X1E bring-up order is adapted for the X2-85.
// This path never publishes a Metal service or touches the panel.
#pragma once
#define M7_KERNEL
#include "GpuBoot.h"
#undef M7_KERNEL
#include "GpuMemory.h"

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
    SleepReply, AoBusy, GxLive, ResetCm3, Controls, Detach, Unwire, ClocksBack, DeviceFault
};
struct DrainState {
    unsigned start=0, path=0, why=0, first=0, last=0, idle=0;
    unsigned client=0, arbiter=0, clear=0, counter=0, power=0, rpmh=0, busy=0;
    unsigned stable=0, reset=0, mismatch=0;
    bool error(DrainError code) {
        if (!why) why=code;
        return false;
    }
};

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
    CpState cp{};
    DrainState drain{};
    unsigned mmuFault=0, gmuFault=0, gpuFault=0, global=0, status=0, restored=0;
    unsigned sub=0, bootResult=0, hfiResult=0, ao=0, priorAo=0, logIndex=0;
    unsigned txRead=0, txWrite=0, rxRead=0, rxWrite=0, elapsedAck=0, acks=0;
    FaultRecord faults[2]{};
    unsigned prevMasks[2]{}, gbif[6]{}, fal[2]{};
    unsigned prevRange=0, prevDebug=0, prevFence=0, prevCounter=0;
    bool configured=false, armed=false, controlRestored=true;
    bool firmware=false, ready=false, oob=false, engine=false, mapped=false, commands=false;
    unsigned initWords=0, tail=0;
    bool durable=true, cpStopped=true, slumber=true, halted=true, released=false;
    Trial(IO &bus,Pool &pool,Images files) : io(bus), mem{pool},domain{bus},power{bus},images(files) {}
    bool memoryOK() {
        if (!mapped) return true;
        global|=domain.read(0x48);
        for (unsigned i=0;i<2;i++) {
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
    bool stageMemory() {
        if (!mem.build()) return false;
        auto *base=mem.at(hfi);
        q.init(base);
        memcpy(mem.at(sqeBase),images.sq+1,images.sqSize-4);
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
        if (!mark(Performance) || !message(15,votes.perf,17) ||
            !mark(Bandwidth) || !message(3,votes.bw,160) ||
            !mark(Core) || !message(14,simple,2) || !mark(Start) || !message(10,simple,1))
            return false;
        ready=true;
        unsigned lowest[]={0,1,1,1};
        if (!mark(Vote) || !message(30,lowest,4) || !mark(Graphics)) return false;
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
    bool submit(unsigned tail) {
        if (!healthy() || !memoryOK() || io.rd(0x8b5) || (io.rd(0x6a)&~1u)) return false;
        if (tail<=wptr || tail>(shadow-ring)/4 || io.rd(0x806)!=wptr || io.rd(0x807)!=wptr)
            return false;
        io.clean(mem.at(ring)+wptr,(tail-wptr)*4);
        if (!ringSetup() || io.rd(0xf802) || io.rd(0xf803) || io.rd(0x62) ||
            io.rd(0xf400)!=(tail==initWords ? secure:0u)) return false;
        wptr=tail;
        io.wr(0x807,tail);
        if (!wait(0x806,~0u,tail,10000)) return false;
        rptr=raw;
        return true;
    }
    bool idle() {
        // The CX master can be busy just from polling RBBM_STATUS.
        bool ok=wait(0x12,~1u,0,10000);
        busy=raw;
        return ok && healthy() && memoryOK() && !io.rd(0x8b5) && !(io.rd(0x6a)&~1u);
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
    bool execute(unsigned facts) {
        el=io.level();
        if (!mark(Evidence) || facts!=M7_REQUIRED || el!=2 ||
            !mark(Payload) || !images.valid() || !mark(Allocation) || !stageMemory() ||
            !mark(CommandDb) || !io.readVotes(votes) || !io.open() ||
            !mark(Power) || !power.up() || !mark(Clocks) || !power.clocks() ||
            !mark(Ownership)) return false;
        unsigned prior=io.rd(0x1f81c), active=io.rd(0x1f980);
        raw=prior; intr=active;
        if (prior || active || !io.initPlatform()) return false;
        mask=io.rd(0x9e000/4+0x87);
        chip=M7GpuGeometry(0x44060000,mask,&gmem);
        if (chip!=0x44060030 || !mark(Mapping) || !domain.bind(mem)) return false;
        mapped=true;
        if (domain.id0!=0x7c017e19 || domain.id1!=0x40000019 || domain.id2!=0x5522) return false;
        if (!mark(Firmware) || !startMicro()) return false;
        return runRing();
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
        if (commands && live && !cp.mode && !(cp.busy&~1u) && rptr==tail &&
            wptr==tail && seen==cookie && !gpuFault && !(status&~1u) &&
            !(io.rd(0x12)&~1u) && io.rd(0x807)==tail && ringSetup()) {
            drain.path=1;
            return true;
        }
        commands=false;
        drain.path=2;
        if (io.rd(0x1f7e8)&3) return drain.error(SqeHalt);
        io.wr(0x815,3);
        drain.first=io.rd(0x815);
        drain.last=drain.first;
        return (drain.first!=~0u && pollStop(0x815,3,3,drain.last)) || drain.error(SqeHalt);
    }
    bool drainBus() {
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
        if (io.rd(0x3c45) || !pollStop(0x3c46,3,0,drain.clear)) return drain.error(BusInUse);
        io.wr(0x3c45,1);
        if (!pollStop(0x3c46,1,1,drain.client)) drain.error(ClientAck);
        else {
            io.wr(0x3c45,2);
            if (!pollStop(0x3c46,2,2,drain.arbiter)) drain.error(ArbiterAck);
        }
        // Never leave our halt request asserted, even on timeout.
        io.wr(0x3c45,0);
        if (io.rd(0x3c45) || !pollStop(0x3c46,3,0,drain.clear)) drain.error(BusRelease);
        if (drain.why) return false;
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
        if (oob) io.wr(0x1f994,1u<<31);
        if (engine && drained) drained=drainBus() && faultFree();
        recordDrain(2);
        if (ready) {
            slumber=drained && oob && !q.reason && sleepGmu();
            if (engine && slumber) cpStopped=collapsed() && faultFree();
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
    bool run(unsigned facts) {
        unsigned begin=io.ticks();
        commands=execute(facts);
        stopped=stage;
        shutdown();
        io.close();
        elapsed=io.ticks()-begin;
        stage=durable && commands && restored && !drain.why && slumber && acks==6 &&
              !(ao&0x29) && !global && !mmuFault && !gmuFault &&
              !gpuFault && !(status&~1u) && rptr==wptr ? Complete:Cleanup;
        return io.checkpoint(*this) && stage==Complete;
    }
};
} // namespace m7

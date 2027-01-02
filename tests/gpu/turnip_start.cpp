// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// drivers/gpu/turnip/SurfaceTurnip.cpp, the Surface's start for TurnipMetal's kernel core, on a model of the registers it touches:
// an SMMU as the Surface's driver leaves it (both banks on its own tables, streams 0 and 1 routed to the GPU's), and a command
// processor that reads its ring. What is checked is the order of the steps, every SMMU register written and no other, the ring's
// registers, the first words on the ring, the list of registers for a switch, and that the core runs afterwards.
//
// The command processor of the model fills, copies and changes rings, so the checks of RingChecks.h run as on the GPU. As the microcode
// does (drivers/gpu/turnip/microcode.c), it takes the list's address from CP_ME_INIT only if the ring has privilege; as the Surface does
// (27.3-0.0.19, measured), it loses the registers of the 3D pipes at every switch, and draws 0 as long as one of them is wrong; and it puts
// back what is in the list, if it knows of one. More can be put into it: every fill is 0; it never puts the registers back; one of them is
// wrong behind a switch; a switch does harm that no register shows; a program's submission does.
//
// One case to a run, as the start is made once: privileged, ring (the ring's packets alone), plain (no privilege: every start up to
// 27.3-0.2.8), keeps (an SMMU that has no page to lose writes in), no-walk, no-route, stuck, refused, blind, and with a fault every, never,
// listed, hidden, framed. And of the interrupt at the end of a job (SurfaceTurnip.h, heed): heard, deaf (jobs end and it does not come), storm (it
// comes without a reason), held (its reason cannot be cleared), unwired (there is no line), masked (the GPU does not let it through).
// Of the recovery (halt and revive): hung. Of the sleep for a dark display (doze): naps.
// With "-off" behind it, of a GPU that may switch itself off (drivers/gpu/GpuOff.h): every register goes through the gate as in the Surface's driver, and nothing may come to it without a vote. Its power goes the
// moment nobody holds it, and comes back with the third write for a new job. slow-off: it takes 2, 5 and 20 ms, and does not come by itself at all.
// Built and run by drivers/gpu/turnip/build.py rings.
#include "GpuRig.h"                 // TurnipMetal's stand-ins for the kernel; its Rig is not used here
#include "A830Regs.h"
#include "NativeAdrenoGpuContext.h"
#include "SurfaceTurnip.h"
#include "X285Lists.h"
#include "../../drivers/gpu/GpuOff.h"
#include "../../drivers/gpu/GpuProtocol.h"   // the Surface's own driver: the words it has sent to start the CP
#include <unistd.h>
#include <atomic>
#include <chrono>
#include <functional>
#include <mutex>
#include <set>
#include <thread>

// Of SurfaceTurnip.cpp, for this test: what a program's thread may ask at any time.
namespace turnip {extern uint64_t lateBy;GpuDevice *lateDevice();int lateJob(uint32_t,uint32_t *);uint32_t lateDone(uint32_t);bool lateOverdue(uint64_t);int lateRead(uint32_t,uint32_t *);int lateWrite(uint32_t,uint32_t);int lateTlb(uint32_t,uint64_t);void lateLog(const char *);}

// What IOKit and IOSurface would do for the core: one surface, number 9. And the memory that the loader keeps for the display.
static IOMemoryDescriptor *surfaceMemory,*displayMemory;
GpuServices hostServices={
    [](void *,uint32_t id,void **surface,IOMemoryDescriptor **memory,uint64_t *offset,uint64_t *bytes) {
        if(id!=9)return false;
        *surface=&surfaceMemory;*memory=surfaceMemory;*offset=0;*bytes=surfaceMemory->getLength();
        return true;},
    [](void *surface) {return surface;},[](void *) {},[](void *,void *) {},
    [](IOMemoryDescriptor *,void *,bool,uint64_t *) -> IOMemoryMap * {return nullptr;},[](IOMemoryMap *) {},[](void *) {}};
IOMemoryDescriptor *hostPhysical(uint64_t physical,uint64_t bytes)
{
    CHECK(physical==0x9c000000);
    auto pages=std::make_shared<Pages>(bytes);
    pages->contiguous=true;
    displayMemory=new IOMemoryDescriptor(std::move(pages),3);
    displayMemory->retain();
    return displayMemory;
}

namespace {
// The Surface's SMMU as its driver has read it (drivers/gpu/GpuTrial.h, execute) and set it up (GpuMemory.h, Domain::bind).
constexpr uint32_t id0=0x7c017e19,id1=0x40000019,id2=0x5522,contexts=0x20000,gpuSlot=2,lpacSlot=4,gmuSlot=7;
constexpr uint64_t oldRoot=0x8123450000,gmuRoot=0x8123460000;
constexpr uint32_t sqeBytes=119828-4,aqeBytes=31940-4;

struct Model : GpuModel {
    std::map<uint32_t,uint32_t> smmu,gpu;
    std::vector<uint32_t> smmuWrites,steps;
    std::vector<uint64_t> stepValues;
    std::vector<uint32_t> ringWords;                   // everything the CP has read on ring 0
    struct At {uint32_t at=0,wptr=0;} ring[4];         // where it is in each ring
    unsigned loaded=0,switches=0;
    std::map<uint32_t,uint32_t> blit;                  // the registers that commands wrote
    bool framed=false;                                 // in a program's submission
    enum Fault {None,Every,Never,ByList,Hidden,ByFrame} fault=None;
    uint64_t kept=0;                                   // the list's address, as the CP took it from CP_ME_INIT; 0 if it passed that over
    bool paused=false;                                 // the CP is busy with something else
    bool leaves=false;                                 // and when it is through it goes to the other ring that it was asked for meanwhile
    bool blind=false;                                  // before the CP runs, one register of the list cannot be read
    static uint32_t of(uint32_t pipe,uint32_t reg) {return pipe<<20|reg;}
    bool walks=true,routes=true,consumes=true,prepares=true,loses=true;
    bool prepared=false,normal=false,healthy=true;
    uint32_t privilege=turnip::NoPrivilege;
    uint32_t engineAtPrepare=~0u,baseAtPrepare=~0u,readAtNormal=0;
    uint64_t wide=0;
    std::set<uint32_t> piped;                          // registers read with a pipe chosen
    std::vector<std::string> lines;                    // what the core had to say
    // The interrupt: what the GPU has raised, whether the controller lets it through, and to whom. Never inside of a register access: the CPU has
    // its interrupts off while the rings are locked.
    uint32_t raised=0;
    void (*handler)(void *)=nullptr;
    void *whom=nullptr;
    bool powered=true;                                 // whether the GPU's registers can be touched: without power that ends the machine
    uint32_t busy=0;                                   // what works behind the CP
    bool wired=true,through=false,deaf=false,stuck=false,held=false,masked=false;
    unsigned listens=0,silences=0,calls=0;
    void deliver()
    {
        for(unsigned i=0;through && (stuck || (!asleep && raised&gpu[A8XX_RBBM_INT_0_MASK]));++i) {
            CHECK(i<1000);
            if(i>=1000)return;
            ++calls;handler(whom);
        }
    }
    static Model *self(void *c) {return static_cast<Model *>(c);}
    // The gate, and the GMU behind it. NAPS: whether the power really goes.
    m7::OffGate gate;
    bool guards=false,naps=true,asleep=false;
    unsigned holds=0,alives=0,refusals=0,sleeps=0,knocks=0,dropped=0,woken=0;
    std::atomic<bool> slow{false};                     // a program's thread is held up on its way to the GPU
    // How long it takes to come on once a write was dropped, in milliseconds of this Mac's clock; below 0: with the third write. It goes off again soon if nobody writes, unless the GMU was asked to leave it on.
    int wakeMs=-1, wakeUs=-1;                          // or in microseconds, which goes before the other
    // ASKED: writes that came while it was off; EARLY: those before NAPS microseconds were over, behind the first.
    unsigned asked=0,early=0,nap_=0;
    std::chrono::steady_clock::time_point knocked{};
    bool stubborn=false,mute=false;                    // it does not come by a write at all; nor by a vote
    unsigned gone=0;
    int falls=-1;                                      // after so many words of a change of rings it goes off once more, whatever it was asked
    std::chrono::steady_clock::time_point wakeAt{};
    bool waking=false;
    // The CP has two halves with a program each. At the end of a list of IBs (CP_SET_MARKER 0xe) each writes time stamps into the record of the ring, if STAMPS is set: the start of the CP sets it, and
    // CP_ME_INIT and a change of rings clear it. When the GPU comes back by itself there is no CP_ME_INIT. What BV writes is at 0x10140 of the record that it has heard of (gen80100_sqe.fw in Mesa's
    // emulator). TELLS: the driver says that the GPU may rest (rests); without that the words of a submission are what they always were, and every one of these writes is astray.
    bool stamps=false,tells=true;
    uint32_t halves=1;                                 // which of them take what comes: 1 BR, 2 BV
    uint64_t record=0;                                 // that BV has heard of
    unsigned stamped=0,astray=0,told=0;                // TOLD: packets with nothing but that address
    bool left_on() {const auto keeps=gpu.find(m7::OffGate::SwitchKeep);return keeps!=gpu.end() && keeps->second;}
    // What the registers for a change of rings held is gone with the power.
    void dark()
    {
        asleep=true;waking=false;stamps=true;record=0;
        for(const uint32_t reg:{A8XX_CP_CONTEXT_SWITCH_SMMU_INFO,A8XX_CP_CONTEXT_SWITCH_PRIV_NON_SECURE_RESTORE_ADDR})gpu[reg]=gpu[reg+1]=0;
    }
    // A write has come to the fence while it was off: whether it is on by now.
    bool came()
    {
        if(stubborn)return false;
        if(wakeMs<0 && wakeUs<0)return ++knocks%3==0;
        const auto now=std::chrono::steady_clock::now();
        ++asked;
        if(!waking)knocked=now;else early+=now-knocked<std::chrono::microseconds(nap_);
        if(waking && now>=wakeAt) {
            if(left_on() || now<wakeAt+std::chrono::microseconds(50))return true;
            ++gone;waking=false;                       // it was there, and nobody came
        }
        if(!waking) {waking=true;wakeAt=now+(wakeUs>=0?std::chrono::microseconds(wakeUs):std::chrono::microseconds(1000*wakeMs));}
        return false;
    }
    std::recursive_mutex one;                          // of a program's thread and the service's
    void open(bool on) {if(guards) {if(tells)turnip::rests(!on);gate.on=on?m7::OffGate::Open:m7::OffGate::Guarded;asleep=false;if(!on)nap();}}
    void nap()
    {
        const auto keeps=gpu.find(m7::OffGate::SwitchKeep);
        // An interrupt on its way comes long before the GMU's time is over (GpuOff.h, at least 100 microseconds).
        if(!naps || !gate.on || asleep || gate.votes || paused || busy || raised&gpu[A8XX_RBBM_INT_0_MASK] || (keeps!=gpu.end() && keeps->second) || ring[loaded].at!=ring[loaded].wptr)return;
        dark();++sleeps;
    }
    uint32_t look(uint32_t reg)
    {
        const std::lock_guard<std::recursive_mutex> alone(one);
        if(!gate.may(reg,false))return ~0u;
        CHECK(!asleep || !m7::OffGate::graphics(reg));
        if(guards && reg==A8XX_GMUAO_AHB_FENCE_STATUS)return dropped;       // of the last write only
        if(guards && (reg==A8XX_GMUCX_RPMH_POWER_STATE || reg==A8XX_GMUCX_GFX_PWR_CLK_STATUS))return asleep?3:0;
        return rd(reg);
    }
    void put(uint32_t reg,uint32_t value,bool)
    {
        if(slow && reg==A8XX_CP_RB_WPTR)std::this_thread::sleep_for(std::chrono::microseconds(50));
        const std::lock_guard<std::recursive_mutex> alone(one);
        if(!gate.may(reg,true))return;
        gate.wrote(reg,value);
        if(asleep && m7::OffGate::fenced(reg)) {
            dropped=reg==m7::OffGate::WritePointer?A830_AHB_FENCE_STATUS_WRITEDROPPED0:A830_AHB_FENCE_STATUS_WRITEDROPPED1;
            if(came())asleep=false;
            return;
        }
        if(m7::OffGate::fenced(reg))dropped=0;
        const bool fell=falls>=0 && reg>=A8XX_CP_CONTEXT_SWITCH_SMMU_INFO && reg!=A8XX_CP_RB_WPTR && reg!=A8XX_CP_CONTEXT_SWITCH_CNTL && !falls--;
        CHECK(!asleep || !m7::OffGate::graphics(reg));
        wr(reg,value);
        if(fell) {falls=-1;dark();}
    }
    Model()
    {
        smmu[0x20]=id0;smmu[0x24]=id1;smmu[0x28]=id2;
        const auto bank=[&](uint32_t n,uint64_t root,uint32_t tcr,uint32_t sctlr) {
            const uint32_t at=contexts+n*0x1000;
            smmu[at]=sctlr;smmu[at+0x10]=0x38002;smmu[at+0x30]=tcr;smmu[at+0x38]=0xff44;
            smmu[at+0x20]=uint32_t(root);smmu[at+0x24]=uint32_t(root>>32)|(n+1)<<16;smmu[at+0x2c]=(n+1)<<16;
            smmu[0x1000+4*n]=0x1f300;smmu[0x1800+4*n]=1;
        };
        bank(0,oldRoot,0x80802019,0x1127);bank(1,gmuRoot,0x80802020,0x1027);
        smmu[contexts+4]=3;                             // ACTLR, as a bank may have it
        smmu[0x800+4*gpuSlot]=0x80000000;smmu[0xc00+4*gpuSlot]=0;
        smmu[0x800+4*lpacSlot]=0x80000001;smmu[0xc00+4*lpacSlot]=0;
        smmu[0x800+4*gmuSlot]=0x80000005;smmu[0xc00+4*gmuSlot]=1;
        gpu[A8XX_CP_RB_WPTR]=gpu[A8XX_CP_APERTURE_CNTL_HOST]=gpu[A8XX_CP_CONTEXT_SWITCH_CNTL]=gpu[A8XX_RBBM_INT_0_MASK]=0;      // as they reset
        gpu[0x8f00]=gpu[of(1,0x8f00)]=0x20006;                         // as Bus::prepare wrote it
    }
    // A register of the list reads as something only it has, and with a pipe chosen as something else again.
    static uint32_t content(uint32_t reg,uint32_t pipe) {return 0x5a000000u^reg*2654435761u^pipe<<28;}
    size_t reads=0;
    uint32_t rd(uint32_t reg)
    {
        ++reads;
        CHECK(powered);
        if(reg==A8XX_CP_RB_RPTR)return ring[loaded].at;
        if(reg==A8XX_RBBM_STATUS)return busy;
        if(reg==A8XX_GMUAO_AHB_FENCE_STATUS)return 0;
        if(reg==A8XX_RBBM_INT_0_STATUS)return raised&gpu[A8XX_RBBM_INT_0_MASK];
        const uint32_t pipe=reg==A8XX_CP_APERTURE_CNTL_HOST?0:gpu[A8XX_CP_APERTURE_CNTL_HOST]>>12;
        if(pipe)piped.insert(reg);
        if(blind && !normal && reg==0x8b6)return 0xdeafbead;
        if(!normal)CHECK(reg!=0x8e09 && reg!=0x8e0a);                  // the GMEM's limits, not before the CP is out of its first mode
        // The one register that does not read as it was written.
        if(const auto found=gpu.find(of(pipe,reg));found!=gpu.end())return reg==0x8f00?found->second&~0x20000u:found->second;
        return content(reg,pipe);
    }
    // The power goes, and with it all that the GPU held. What is in memory stays.
    void powerless()
    {
        const std::lock_guard<std::recursive_mutex> alone(one);
        powered=false;
        gpu.clear();blit.clear();
        gpu[A8XX_CP_RB_WPTR]=gpu[A8XX_CP_APERTURE_CNTL_HOST]=gpu[A8XX_CP_CONTEXT_SWITCH_CNTL]=gpu[A8XX_RBBM_INT_0_MASK]=0;
        gpu[0x8f00]=gpu[of(1,0x8f00)]=0x20006;
        for(At &r:ring)r={};
        loaded=0;kept=0;raised=busy=0;
        framed=normal=prepared=paused=false;
    }
    void wr(uint32_t reg,uint32_t value)
    {
        CHECK(powered);
        const uint32_t pipe=reg==A8XX_CP_APERTURE_CNTL_HOST?0:gpu[A8XX_CP_APERTURE_CNTL_HOST]>>12;
        if(reg==A8XX_RBBM_INT_CLEAR_CMD) {if(!held)raised&=~value;return;}
        if(reg==A8XX_RBBM_INT_0_MASK && masked)value=0;
        gpu[of(pipe,reg)]=value;
        if(!consumes)return;
        if(reg==A8XX_CP_RB_WPTR) {
            // The CP reads to the write pointer: only now is what the ring holds its to act on.
            CHECK(gpu[A8XX_CP_SQE_CNTL]==1 && value<GpuRingBytes/4);
            ring[loaded].wptr=value;
            run();
        }
        // It does not leave a job that never ends.
        if(reg==A8XX_CP_CONTEXT_SWITCH_CNTL && value&1 && !leaves && ring[loaded].at==ring[loaded].wptr) {change();run();}
    }
    // a6xx_preempt_record's head, as far as it is used here.
    struct Record {uint32_t magic,info,error,data,cntl,rptr,wptr,pad;uint64_t rptr_addr,rbase;};
    static uint64_t recordOf(unsigned r) {return GpuRecordIova+r*uint64_t(GpuRecordStride);}
    // To the ring whose record the driver named. The CP was idle, so it leaves at once, and puts the registers of the list back.
    void change()
    {
        const uint64_t to=gpu[A8XX_CP_CONTEXT_SWITCH_PRIV_NON_SECURE_RESTORE_ADDR]|
            uint64_t(gpu[A8XX_CP_CONTEXT_SWITCH_PRIV_NON_SECURE_RESTORE_ADDR+1])<<32;
        auto *const left=reinterpret_cast<Record *>(cpu(recordOf(loaded),true));
        unsigned next=0;
        while(next<3 && recordOf(next)!=to)++next;
        const auto *const taken=reinterpret_cast<const Record *>(cpu(to));
        CHECK(gpu[A8XX_CP_CONTEXT_SWITCH_SMMU_INFO]==GpuSmmuInfoIova && !gpu[A8XX_CP_CONTEXT_SWITCH_SMMU_INFO+1]);      // both words of it
        CHECK(left && taken && recordOf(next)==to && next!=loaded && taken->magic==0xae399d6e && ring[loaded].at==ring[loaded].wptr);
        if(!left || !taken)return;
        left->rptr=left->wptr=ring[loaded].at;
        loaded=next;++switches;stamps=false;
        raised|=A8XX_RBBM_INT_0_CP_SW;
        CHECK(taken->rptr==ring[loaded].at && taken->rbase==GpuRingIova+loaded*uint64_t(GpuRingBytes));
        ring[loaded].wptr=taken->wptr;
        gpu[A8XX_CP_CONTEXT_SWITCH_CNTL]=0x340;
        // What the microcode saves of its own registers.
        auto *const words=reinterpret_cast<uint32_t *>(left);
        words[0x10c/4]=privilege!=turnip::NoPrivilege;
        words[0x2a4/4]=uint32_t(kept);words[0x2a8/4]=uint32_t(kept>>32);words[0x2ac/4]=kept?0xc0000000:0;
        // A switch takes these from the 3D pipes (measured on the Surface), and what the CP knows of a list, it puts back.
        lost([&](uint32_t pipe,uint32_t reg) {gpu[of(pipe,reg)]=0;});
        if(!kept)return;
        uint32_t *const list=reinterpret_cast<uint32_t *>(cpu(kept,true));
        CHECK(list && !list[0] && !list[1]);
        if(!list)return;
        list[2]=1;                                                     // the CP's turn at the lock
        if(fault==Never)return;
        const uint32_t first=list[3]&0xff,second=list[3]>>8&0xff,third=list[3]>>16&0xff;
        for(uint32_t i=first;i<first+second;++i)gpu[list[4+2*i]]=list[5+2*i];
        const uint32_t *const t=list+4+2*(first+second);
        for(uint32_t i=0;i<third;++i)gpu[of(t[3*i]>>12,t[3*i+1])]=t[3*i+2];
        if(third && fault==ByList)gpu[of(1,0x8e07)]^=0x40;
    }
    template<class F> static void lost(F each)
    {
        for(const uint32_t reg:{0xae6bu,0xae6du,0xae10u,0xae11u,0x8f00u})each(0,reg);
        for(uint32_t pipe=1;pipe<=2;++pipe)
            for(const turnip::PipeReg &r:turnip::x285Dynamic)if(r.reg>=0x8000 && r.pipes>>pipe&1)each(pipe,r.reg);
    }
    static uint32_t right(uint32_t pipe,uint32_t reg) {return reg==0x8f00?0x20006:reg==0x8e50?1:content(reg,pipe);}
    static uint32_t losses() {uint32_t n=0;lost([&](uint32_t,uint32_t) {++n;});return n;}
    // Whether the 2D engine writes what it should now.
    bool draws()
    {
        bool all=true;
        lost([&](uint32_t pipe,uint32_t reg) {
            if(const auto now=gpu.find(of(pipe,reg));now!=gpu.end() && reg!=0x8e50)all=all && now->second==right(pipe,reg);
        });
        return all && !(fault==Every || (fault==ByFrame && framed) || (fault==Hidden && switches));
    }
    void blitNow()
    {
        const auto wide=[&](uint32_t reg) {return blit[reg]|uint64_t(blit[reg+1])<<32;};
        const bool solid=blit[0x8c00]&128,right=draws();
        CHECK(blit[0x8c00]==blit[0x8500] && blit[0x88e5]==0xcc900db0);
        const uint32_t x0=blit[0x8505]&0xffff,y0=blit[0x8505]>>16,x1=blit[0x8506]&0xffff,y1=blit[0x8506]>>16;
        for(uint32_t y=y0;y<=y1;++y)for(uint32_t x=x0;x<=x1;++x) {
            uint32_t pixel=blit[0x8c2c]|blit[0x8c2d]<<8|blit[0x8c2e]<<16|blit[0x8c2f]<<24;
            if(!solid)pixel=load(wide(0xb2c2)+(y-y0+(blit[0x8503]>>8))*uint64_t(blit[0xb2c4]>>3)+(x-x0+(blit[0x8501]>>8))*4);
            store(wide(0x8c18)+y*uint64_t(blit[0x8c1a]*64)+x*4,right?pixel:0);
        }
    }
    void packet(const std::function<uint32_t()> &next)
    {
        const uint32_t header=next(),opcode=header>>16&0x7f,count=header>>28==4?header&0x7f:header&0x3fff;
        CHECK(header>>28==4 || header>>28==7);
        if(header>>28==4) {for(uint32_t i=0;i<count;++i) {const uint32_t v=next();blit[(header>>8&0x3ffff)+i]=v;}return;}
        uint32_t p[16]={};
        for(uint32_t i=0;i<count;++i) {const uint32_t v=next();if(i<16)p[i]=v;}
        const uint64_t to=p[1]|uint64_t(p[2])<<32;
        if(opcode==0x48) {                                             // CP_ME_INIT
            CHECK(p[4]==GpuPwrupIova && !p[5]);
            // The microcode passes the packet over where the ring has no privilege (microcode.c).
            if(privilege!=turnip::NoPrivilege)kept=p[4]|uint64_t(p[5])<<32;
            stamps=false;record=0;
        }
        if(opcode==0x17)halves=p[0]&1u<<27?1:p[0]&3;                   // CP_THREAD_CONTROL
        told+=opcode==0x56 && count==3;
        if(opcode==0x56 && halves&2)for(uint32_t i=0;i+2<count;i+=3)if(p[i]==1)record=p[i+1]|uint64_t(p[i+2])<<32;
        if(opcode==0x65 && p[0]==0xe && stamps) {
            if(!record)++astray;
            else {CHECK(record==recordOf(loaded));store(record+0x10140,1);++stamped;}
        }
        if(opcode==0x1f)framed=true;                                   // CP_RESET_CONTEXT_STATE: a program's submission
        if(opcode==0x2c) {CHECK(p[0]==3);blitNow();}
        if(opcode==0x46 && count==4 && p[0]&1u<<27) {                  // a timestamp, and with it the interrupt
            store(to,p[3]);framed=framed && !(p[0]>>31);
            if(p[0]>>31 && !deaf)raised|=A8XX_RBBM_INT_0_CP_CACHE_FLUSH_TS;
        }
        if(opcode==0x3e && (p[0]&0x3ffff)==A8XX_CP_ALWAYS_ON_COUNTER) {
            const uint64_t ticks=counter(GpuNow())|1;                  // CP_REG_TO_MEM of the counter: the clock
            if(uint8_t *slot=cpu(to,true))std::memcpy(slot,&ticks,8);else CHECK(!"the clock's slot");
        }
        if(opcode==0x3f) {                                             // CP_INDIRECT_BUFFER
            uint64_t at=p[0]|uint64_t(p[1])<<32;
            const uint64_t end=at+p[2]*UINT64_C(4);
            while(at<end)packet([&] {const uint32_t word=load(at);at+=4;return word;});
            CHECK(at==end);
        }
    }
    void run()
    {
        if(paused)return;
        At &r=ring[loaded];
        const uint64_t base=loaded?GpuRingIova+loaded*uint64_t(GpuRingBytes):gpu[A8XX_CP_RB_BASE]|uint64_t(gpu[A8XX_CP_RB_BASE+1])<<32;
        const auto next=[&] {
            uint32_t word=0;
            const uint8_t *at=cpu(base+r.at*4);
            CHECK(at);
            if(at)std::memcpy(&word,at,4);
            r.at=(r.at+1)%(GpuRingBytes/4);
            if(!loaded)ringWords.push_back(word);
            return word;
        };
        while(r.at!=r.wptr)packet(next);
        if(gpu[A8XX_CP_SQE_CNTL]==1)store(GpuMemptrsIova+loaded*UINT64_C(4096),r.at);
        // The end of the job is heard before the other ring's number is out.
        if(leaves && gpu[A8XX_CP_CONTEXT_SWITCH_CNTL]&1 && !(raised&A8XX_RBBM_INT_0_CP_CACHE_FLUSH_TS)) {change();run();}
    }
    void put(uint32_t at,uint32_t value)
    {
        smmuWrites.push_back(at);
        const uint32_t bank0=contexts;
        if(at==bank0+0x610 || at==bank0+0x618) {tlb_.clear();return;}
        if(at==bank0+0x7f0)return;
        if(at==bank0+4 && !loses)value&=~0x20u;
        smmu[at]=value;
        if(at==bank0+0x20 || at==bank0+0x24)
            root_=(smmu[bank0+0x20]|uint64_t(smmu[bank0+0x24])<<32)&((UINT64_C(1)<<48)-1)&~UINT64_C(4095);
    }
    void flushed(uint64_t value) {flushPage((value<<12)&((UINT64_C(1)<<49)-1));}
    uint64_t root() const {return root_;}
    // The last level's entry, as the tables have it.
    uint64_t entry(uint64_t iova) const
    {
        uint64_t table=root_,found=0;
        for(unsigned level=1;level<=3;++level) {
            const uint8_t *at=ram.at(table);
            if(!at)return 0;
            std::memcpy(&found,at+(iova>>(39-9*level)&511)*8,8);
            if((found&3)!=3)return 0;
            table=found&UINT64_C(0xfffffff000);
        }
        return found;
    }
};

turnip::Setup setupOf(Model &m,turnip::Privilege privilege,const std::vector<uint32_t> &sqe,const std::vector<uint32_t> &aqe)
{
    turnip::Setup s{};
    s.bus={&m,
        [](void *c,uint32_t reg) {return Model::self(c)->look(reg);},
        [](void *c,uint32_t reg,uint32_t value) {Model::self(c)->put(reg,value,true);},
        [](void *c,uint32_t at) {
            Model *m=Model::self(c);
            if(at==contexts+0x7f4)return 0u;
            return m->smmu.count(at)?m->smmu[at]:0u;},
        [](void *c,uint32_t at,uint32_t value) {Model::self(c)->put(at,value);},
        [](void *c,uint32_t at,uint64_t value) {
            Model *m=Model::self(c);
            CHECK(at==contexts+0x620);
            m->smmuWrites.push_back(at);m->wide=value;m->flushed(value);},
        [](void *c,uint32_t us) {
            // Only where it is about how long somebody waits.
            if(Model::self(c)->wakeMs<0 && Model::self(c)->wakeUs<0)return;
            for(const auto until=std::chrono::steady_clock::now()+std::chrono::microseconds(us);std::chrono::steady_clock::now()<until;) {}},
        [](void *c,uint32_t privilege) {
            Model *m=Model::self(c);
            m->prepared=true;m->privilege=privilege;
            m->engineAtPrepare=m->gpu.count(A8XX_CP_SQE_CNTL)?m->gpu[A8XX_CP_SQE_CNTL]:0;
            m->baseAtPrepare=m->gpu.count(A8XX_CP_RB_BASE)?m->gpu[A8XX_CP_RB_BASE]:0;
            return m->prepares;},
        [](void *c) {Model *m=Model::self(c);m->normal=true;m->readAtNormal=m->ring[0].at;return true;},
        [](void *c) {return Model::self(c)->healthy;},
        [](void *c,uint32_t step,uint64_t value) {Model::self(c)->steps.push_back(step);Model::self(c)->stepValues.push_back(value);},
        [](void *c,const char *line) {Model::self(c)->lines.push_back(line);},
        [](void *c,void (*handler)(void *),void *context) {
            Model *m=Model::self(c);
            ++m->listens;
            // What was raised before has been forgotten, and nothing is let out yet.
            CHECK(!m->gpu[A8XX_RBBM_INT_0_MASK] && !(m->raised&(A8XX_RBBM_INT_0_CP_CACHE_FLUSH_TS|A8XX_RBBM_INT_0_CP_SW)));
            if(!m->wired)return false;
            m->handler=handler;m->whom=context;m->through=true;
            return true;},
        [](void *c) {++Model::self(c)->silences;Model::self(c)->through=false;},nullptr,nullptr,nullptr,nullptr,nullptr};
    if(m.guards) {
        s.bus.hold=[](void *c) {Model *m=Model::self(c);++m->holds;if(m->gate.on) {if(m->mute)return false;m->asleep=m->waking=false;m->gate.vote(true);}return true;};
        s.bus.let=[](void *c) {Model *m=Model::self(c);if(m->gate.on) {m->gate.vote(false);m->nap();}};
        s.bus.alive=[](void *c) -> uint32_t {
            Model *m=Model::self(c);
            ++m->alives;
            if(!m->gate.on)return 1;
            if(m->asleep) {++m->refusals;return 0;}
            m->gate.vote(true);
            return 2;};
        s.bus.woke=[](void *c,uint32_t us,uint32_t rested,uint32_t left,uint32_t lit) {
            Model *m=Model::self(c);++m->woken;CHECK(us<1000000 && rested<1000000000 && left<=us+1 && lit<=us+1);      // it has come with the last write that was lost, or nobody saw it before the word was taken
        };
        s.bus.done=[](void *c) {Model *m=Model::self(c);m->gate.vote(false);m->nap();};
    }
    s.id0=m.walks?id0:id0&~(1u<<14);s.id1=id1;s.id2=id2;s.contexts=contexts;s.bank=0;s.asid=1;
    s.slot=m.routes?gpuSlot:gmuSlot;s.lpacSlot=lpacSlot;
    s.sqe=sqe.data();s.aqe=aqe.data();s.sqeBytes=sqeBytes;s.aqeBytes=aqeBytes;
    s.privilege=privilege;
    s.chip=0x44070031;s.gmemBytes=3*5376*1024;s.gmemBase=0x4000000;s.trapBase=0x1fffffffff000;
    s.highestBankBit=16;s.swizzle=0;s.ubwc=5;s.macrotile=1;s.cores=6;
    s.budget=UINT64_C(8)<<30;s.reserve=UINT64_C(1)<<30;s.compressor=0x20006;s.caches=0xcc900db0;
    return s;
}

std::vector<uint32_t> image(uint32_t bytes,uint32_t seed)
{
    std::vector<uint32_t> words(bytes/4);
    for(size_t i=0;i<words.size();++i)words[i]=seed+uint32_t(i)*0x9e3779b9u;
    return words;
}

// The display's copy of a frame, against a program that draws to the surface before and after it.
void frames(Model &m)
{
    using namespace turnip;
    constexpr uint32_t Side=64,Row=256,Bytes=Side*Row;
    GpuDevice &device=*lateDevice();
    const auto settle=[&](unsigned n=12) {while(n--) {round();while(HostRunCalls(false)) {}}};
    CHECK(show(nullptr,0,1)==ShowRefused && shown()==-1);
    CHECK(showOpen(0x9c000000,Side,Side,Row+4)==uint32_t(kIOReturnBadArgument) && showOpen(0x9c000800,Side,Side,Row)==uint32_t(kIOReturnBadArgument));
    CHECK(!showOpen(0x9c000000,Side,Side,Row) && showOpen(0x9c000000,Side,Side,Row)==uint32_t(kIOReturnBusy) && shown()==1);
    surfaceMemory=new IOMemoryDescriptor(std::make_shared<Pages>(Bytes),3);
    CHECK(show(surfaceMemory,0,1)==ShowRefused);            // nobody has imported it yet
    char text[88];
    const auto who=[&] {return busyWith(text,sizeof text)?std::string(text):std::string();};
    // The display's own connection is not WindowServer, and nobody works.
    CHECK(!load().served && who()=="nobody[0] for 0 ms, 0 on the rings, 0 in the line");
    static GpuPage page;
    GpuConnection *const program=device.open(&page,nullptr,7,"program",true);
    GpuQueueCreated queue{};
    GpuBoCreated surface{},commands{};
    CHECK(program && !device.createQueue(program,&queue) && !device.createBo(program,nullptr,{9,0,GpuBoSurface,0},&surface) &&
          !device.createBo(program,nullptr,{0,GpuPageSize,GpuBoNew,GpuBoCached|GpuBoNoCpu},&commands));
    settle();
    CHECK(load().served);
    // What the program draws: all of the surface in one colour.
    const auto draw=[&](uint64_t on,uint32_t place,uint32_t color) {
        uint32_t words[128];
        detail::Words w={words,128,0};
        w.open(0xcc900db0);w.target(surface.iova,true,Row);
        w.regs(0x8c2c,4);for(uint32_t i=0;i<4;++i)w.word(color>>(8*i)&255);
        w.regs(0x8505,2);w.word(0);w.word((Side-1)<<16|(Side-1));w.idle();w.packet(0x2c,1);w.word(3);
        w.close();
        uint8_t *const at=m.cpu(commands.iova+place*512,true);
        CHECK(at && w.n<=128);
        if(at)std::memcpy(at,words,w.n*4);
        const struct {GpuSubmit submit;GpuIb ib;GpuSurfaceUse use;} job={{on,1,1,0,0},{commands.iova+place*512,w.n,GpuIbBegins},{surface.handle,GpuSurfaceWrite,0}};
        uint64_t value=0;
        CHECK(!device.submit(program,&job,sizeof job,&value));
    };
    const auto all=[&](IOMemoryDescriptor *memory,uint32_t from,uint32_t color) {
        IOByteCount length=0;
        unsigned wrong=0;
        for(uint32_t at=0;at<Bytes;at+=4) {
            const uint64_t physical=memory->getPhysicalSegment((from+at)&~4095u,&length,kIOMemoryMapperNone);
            uint32_t v=0;
            std::memcpy(&v,static_cast<uint8_t *>(ram.at(physical))+((from+at)&4095),4);
            wrong+=v!=color;
        }
        return !wrong;
    };
    for(uint32_t k=0;k<5;++k) {
        const uint32_t before=0xff112200+k,after=0xff884400+k,picture=k%2+1;
        // The GPU is busy, with as much as its ring takes: the program has drawn a frame, the display has it copied, and the program goes
        // on to the next in the same surface, from a queue that has not had its turn yet and would come before the display's. All of that
        // waits, and nothing else may be asked for meanwhile.
        GpuQueueCreated fresh{};
        CHECK(!device.createQueue(program,&fresh));
        m.paused=true;
        for(uint32_t i=0;i<2;++i)draw(queue.handle,2+i,0xff000000);
        draw(queue.handle,0,before);
        CHECK(show(surfaceMemory,0,picture)==ShowTaken);
        draw(fresh.handle,1,after);
        settle();
        CHECK(!shown() && show(surfaceMemory,0,3-picture)==ShowBusy);
        const Load busy=load();
        const uint64_t began=GpuNow();
        CHECK(who().rfind("program[7] for ",0)==0 && who().find(", 0 on the rings")==std::string::npos);
        usleep(3000);round();
        const Load later=load();
        // By the stand-in's clock, whose units need not be nanoseconds.
        const uint64_t passed=GpuAbsToNs(GpuNow()-began)/1000,worked=later.busyUs-busy.busyUs;
        CHECK(worked+20>=passed && worked<=passed+GpuAbsToNs(GpuNow()-began)/1000+200 && worked && later.jobs==busy.jobs);
        m.paused=false;
        m.run();
        settle();
        CHECK(shown()==1 && all(displayMemory,(picture-1)*Bytes,before) && all(surfaceMemory,0,after));
        const Load idle=load();
        CHECK(idle.jobs-busy.jobs>=5 && who()[0]=='n');
        usleep(3000);round();
        CHECK(load().busyUs==idle.busyUs && load().jobs==idle.jobs);
        CHECK(!device.closeHandle(program,fresh.handle));
        if(k)CHECK(all(displayMemory,(2-picture)*Bytes,0xff112200+k-1));   // the other picture, on the screen, is as it was
    }
    // Where a copy goes. The display reads the memory itself, so the GPU's writes to a picture pass the caches by, unlike those to a surface.
    CHECK(show(surfaceMemory,0,1)==ShowTaken);
    settle();
    const uint64_t target=m.blit[0x8c18]|uint64_t(m.blit[0x8c19])<<32;
    CHECK(shown()==1 && target!=surface.iova && ((m.entry(target)^m.entry(surface.iova))>>2&7));
    CHECK(show(surfaceMemory,4096,1)==ShowRefused && show(surfaceMemory,0,3)==ShowRefused && running() && m.faults.empty());
    // 27.3-1.1.4: a frame that is smaller than the picture, in its middle; and what the blitter cannot take, or what would not lie in the picture, is not asked for.
    {
        const Placed good={48,32,Row,8,16,48,32},large={64,64,Row,8,16,48,40};
        CHECK(show(surfaceMemory,0,2,0,0,&good)==ShowTaken);
        settle();
        CHECK(shown()==1 && m.blit[0x8505]==(16u<<16|8) && m.blit[0x8506]==(47u<<16|55) && m.blit[0x8501]==0 && m.blit[0x8502]==47u<<8 && m.blit[0x8504]==31u<<8 && m.blit[0xb2c1]==(48|32<<15) && !(m.blit[0xb2c0]>>16&1));
        CHECK(show(surfaceMemory,0,2,0,0,&large)==ShowTaken);
        settle();
        CHECK(shown()==1 && m.blit[0x8505]==(16u<<16|8) && m.blit[0x8506]==(55u<<16|55) && m.blit[0x8502]==63u<<8 && m.blit[0x8504]==63u<<8 && (m.blit[0xb2c0]>>16&1));
        for(const Placed &bad:{Placed{0,32,Row,8,16,48,32},Placed{48,0,Row,8,16,48,32},Placed{48,32,Row,0,16,65,32},Placed{48,32,Row,8,0,48,65},Placed{48,32,Row,17,16,48,32},Placed{48,32,Row,8,33,48,32},
                               Placed{48,32,Row,8,16,0,32},Placed{48,32,Row,8,16,48,0},Placed{1u<<14,32,1u<<16,8,16,48,32},Placed{48,32,128,8,16,48,32},Placed{48,32,Row+4,8,16,48,32},
                               Placed{48,32,1u<<20,8,16,48,32},Placed{48,32,Row*4,8,16,48,32},Placed{~0u,~0u,~0u,~0u,~0u,~0u,~0u}})
            CHECK(show(surfaceMemory,0,1,0,0,&bad)==ShowRefused);
        CHECK(show(surfaceMemory,4,1,0,0,&good)==ShowRefused && running() && m.faults.empty());
    }
    device.close(program);
    settle();
    CHECK(!load().served);
}

// The interrupt at the end of a job. A program draws what WindowServer waits for, on another ring: by looking, WindowServer's job starts only once
// somebody looks; by the interrupt nobody has to.
void interrupts(Model &m,const std::string &which)
{
    using namespace turnip;
    GpuDevice &device=*lateDevice();
    constexpr uint32_t Bits=A8XX_RBBM_INT_0_CP_CACHE_FLUSH_TS|A8XX_RBBM_INT_0_CP_SW;
    const auto calls=[&] {while(HostRunCalls(false)) {}};
    const auto pump=[&] {for(unsigned i=0;i<12;++i) {m.deliver();calls();}};
    const auto settle=[&] {for(unsigned i=0;i<12;++i) {round();m.deliver();calls();}};
    static GpuPage pages[2];
    GpuConnection *const program=device.open(&pages[0],nullptr,7,"program",false),*const server=device.open(&pages[1],nullptr,8,"WindowServer",true);
    surfaceMemory=new IOMemoryDescriptor(std::make_shared<Pages>(GpuPageSize),3);
    struct Side {GpuConnection *who;GpuQueueCreated queue{};GpuBoCreated surface{},commands{};uint64_t value=0;} sides[2]={{program},{server}};
    for(Side &s:sides) {
        CHECK(s.who && !device.createQueue(s.who,&s.queue) && !device.createBo(s.who,nullptr,{9,0,GpuBoSurface,0},&s.surface) &&
              !device.createBo(s.who,nullptr,{0,GpuPageSize,GpuBoNew,GpuBoCached|GpuBoNoCpu},&s.commands));
        if(uint32_t *const at=reinterpret_cast<uint32_t *>(m.cpu(s.commands.iova,true))) {at[0]=m7::packet(0x10,1);at[1]=0;}
    }
    settle();
    const auto work=[&](Side &s,uint32_t use) {
        const struct {GpuSubmit submit;GpuIb ib;GpuSurfaceUse use;} job={{s.queue.handle,1,1,0,0},{s.commands.iova,2,GpuIbBegins},{s.surface.handle,use,0}};
        CHECK(!device.submit(s.who,&job,sizeof job,&s.value));
    };
    const auto done=[&](const Side &s) {return s.who->slots.load(s.queue.value_slot)>=s.value;};
    // The program's job is done on the GPU, WindowServer's waits for it, and nobody has looked since.
    const auto both=[&] {
        m.paused=true;
        work(sides[0],GpuSurfaceWrite);work(sides[1],GpuSurfaceRead);
        m.paused=false;
        m.run();
        CHECK(!done(sides[0]) && !done(sides[1]));
    };
    CHECK(!turnip::lifted() && !turnip::lifts());
    both();
    // The program's job, the first after a rest, lifts the clock once, and WindowServer's does not. Until it is asked for the service thread does not rest.
    const uint64_t rested=GpuNow();
    turnip::rest(3000);
    CHECK(GpuNow()-rested<GpuNsToAbs(1000000000) && turnip::lifts()==1 && turnip::lifted() && !turnip::lifted());
    turnip::rest(20);
    CHECK(GpuNow()-rested>=GpuNsToAbs(20000000) && !turnip::lifted());
    m.deliver();calls();
    CHECK(!m.calls && !done(sides[0]));                 // as always: nobody is called
    settle();
    CHECK(done(sides[0]) && done(sides[1]) && !heard().calls && heard().heed==HeedNot && !m.listens);

    // 27.3-0.9.19 (0011): who waits for a job that is not there yet, sleeps without looking, also without the interrupt. The service's look wakes it.
    for(unsigned again=0;again<20;++again) {
        const struct {GpuWait wait;GpuPoint point;} next={{UINT64_MAX,1,0},{sides[1].queue.handle,sides[1].value+1}};
        IOReturn ended=kIOReturnIOError;
        std::thread sleeper([&] {ended=device.wait(server,&next,sizeof next);});
        while(!__atomic_load_n(&server->slots.waiting,__ATOMIC_SEQ_CST))std::this_thread::yield();
        for(unsigned i=0;i<again;++i)std::this_thread::yield();         // about to sleep, or asleep: it looks once itself before
        m.paused=true;
        work(sides[0],GpuSurfaceWrite);work(sides[1],GpuSurfaceRead);
        m.paused=false;
        m.run();
        settle();
        sleeper.join();
        CHECK(!ended && done(sides[1]) && !server->slots.waiting);
    }

    m.wired=which!="unwired";m.masked=which=="masked";
    if(which=="unwired" || which=="masked") {
        CHECK(heed(Listen) && heard().heed==HeedNot && heard().fault==(which=="masked"?NotTaken:NoLine) && !m.gpu[A8XX_RBBM_INT_0_MASK] && !m.through);
        CHECK(heed(Rely)==uint32_t(kIOReturnNotPermitted) && m.listens==1);
        both();settle();
        CHECK(done(sides[1]) && !m.calls);
        return;
    }
    CHECK((m.raised&Bits)==Bits);                       // many ends and switches so far, which nobody wants to hear of now
    CHECK(!heed(Listen) && m.listens==1 && m.gpu[A8XX_RBBM_INT_0_MASK]==Bits && heard().heed==Listen);
    m.deliver();
    CHECK(!m.calls);
    if(which=="held") {
        // A job ends, and its bit stays whatever is written: the processor that has the line would never come out of it.
        for(const auto how:{Listen,Rely}) {
            CHECK(!heed(how));
            both();m.deliver();settle();
            CHECK(done(sides[1]) && !heard().fault);
        }
        const unsigned called=m.calls;
        m.held=true;
        both();
        m.deliver();
        CHECK(m.calls<=called+64+1 && !m.through && m.silences && !m.gpu[A8XX_RBBM_INT_0_MASK] && heard().fault==Storm && heard().heed==HeedNot);
        settle();
        CHECK(done(sides[1]) && heed(Rely)==uint32_t(kIOReturnNotPermitted));
        both();settle();
        CHECK(done(sides[1]));                              // by looking, as before
        return;
    }
    if(which=="storm") {
        // Now and then one without a reason is no storm.
        for(unsigned i=0;i<100;++i) {
            m.handler(m.whom);
            both();m.deliver();settle();
            CHECK(done(sides[1]) && !heard().fault);
        }
        const unsigned called=m.calls,empty=heard().empty;
        m.stuck=true;
        m.deliver();
        // If it was off, its mask is left alone: the controller lets nothing through any more.
        CHECK(m.calls==called+64 && !m.through && m.silences && (m.guards || !m.gpu[A8XX_RBBM_INT_0_MASK]) && heard().fault==Storm && heard().empty==empty+64 && empty==100 &&
              heard().heed==HeedNot);
        m.stuck=false;
        both();settle();
        CHECK(done(sides[1]) && heed(Listen)==uint32_t(kIOReturnNotPermitted) && (m.guards || !m.gpu[A8XX_RBBM_INT_0_MASK]));
        return;
    }
    if(which=="deaf") {
        // Lost ones are made good by looking, and after some of them nobody relies on it any more.
        CHECK(!heed(Rely));
        m.deaf=true;
        unsigned times=0;
        for(;times<20 && !heard().fault;++times) {both();settle();CHECK(done(sides[0]) && done(sides[1]));}
        CHECK(heard().fault==LostSome && heard().lost==8 && !heard().ends && times<=8 && heard().heed==HeedNot && !m.through && !m.gpu[A8XX_RBBM_INT_0_MASK]);
        m.deaf=false;
        both();settle();
        CHECK(done(sides[1]));
        return;
    }
    // Listened to: it is counted, and how late the look came. The work goes on as before.
    both();
    m.deliver();calls();
    CHECK(m.calls && heard().ends==1 && heard().moves && !heard().empty && !(m.raised&Bits) && !done(sides[0]) && !done(sides[1]));
    // By the stand-in's clock, whose units need not be nanoseconds.
    const uint64_t since=GpuNow();
    usleep(3000);
    CHECK(!heard().late[0].count);
    const uint64_t passed=GpuAbsToNs(GpuNow()-since)/1000;
    CHECK(passed);
    settle();
    CHECK(done(sides[0]) && done(sides[1]) && heard().late[0].count>=1 && heard().late[0].most>=passed && heard().late[0].sum>=passed && !heard().late[1].count);
    // One that was looked at before the interrupt came is not late, however long nothing happens afterwards.
    const uint32_t counted=heard().late[0].count;
    m.paused=true;work(sides[0],GpuSurfaceWrite);m.paused=false;m.run();
    round();
    m.deliver();
    usleep(3000);
    CHECK(done(sides[0]));
    m.paused=true;work(sides[0],GpuSurfaceWrite);m.paused=false;m.run();
    m.deliver();round();calls();
    CHECK(heard().late[0].count==counted+1 && heard().late[0].in[5]+heard().late[0].in[6]<=1);
    settle();

    // Relied on: both jobs end without anybody looking, a switch of rings there and back in between. An end that was heard before, while nobody acted on it,
    // is none of those.
    m.paused=true;work(sides[1],GpuSurfaceRead);m.paused=false;m.run();m.deliver();
    CHECK(!done(sides[1]));
    CHECK(!heed(Rely) && heard().heed==Rely && m.listens==1);
    for(const uint64_t from=GpuNow();GpuNow()-from<GpuNsToAbs(5000000);)usleep(20);
    settle();
    CHECK(done(sides[1]) && !heard().late[1].count);
    const Heard before=heard();
    for(unsigned i=0;i<50;++i) {
        both();
        pump();
        CHECK(done(sides[0]) && done(sides[1]) && !pending());
    }
    CHECK(heard().ends>=before.ends+100 && heard().late[1].count>=50 && heard().late[0].count==before.late[0].count && !heard().empty);
    // 27.3-1.1.6. While the CP goes from one ring to another none of the jobs that have ended is taken back. It was, for that moment, and whoever subtracted found four billion.
    {
        work(sides[1],GpuSurfaceRead);m.run();pump();       // so that the GPU is on its ring, and has nothing to do
        const uint32_t ended=load().jobs;
        m.leaves=true;work(sides[0],GpuSurfaceWrite);       // asked to go to the other, and not gone yet
        CHECK(m.gpu[A8XX_CP_CONTEXT_SWITCH_CNTL]&1 && pending() && load().jobs==ended);
        m.leaves=false;m.change();m.run();pump();
        CHECK(done(sides[0]) && !pending() && load().jobs==ended+1);
    }
    // (0031) A job of more than a second: the core sends a number without a job to another ring (GpuScheduler::tick). Its end was taken for that of a job
    // which nobody noticed until the next one ended, however long that was: 650 ms in a journal of 27.3-1.0.17.
    {
        work(sides[1],GpuSurfaceRead);m.run();pump();       // so that the GPU is on its ring
        const Late then=heard().late[1];
        m.paused=true;work(sides[1],GpuSurfaceRead);
        for(unsigned i=0;i<3;++i) {lateBy+=GpuNsToAbs(1000000000);CHECK(round());calls();}
        CHECK(pending()>=2);                                // the job, and at least one such number
        // It ends, and then the other ring's number, each with an interrupt of its own.
        m.paused=false;m.leaves=true;
        m.run();pump();
        CHECK(done(sides[1]) && pending());
        m.run();pump();
        m.leaves=false;
        CHECK(!pending());
        // By the stand-in's clock, which goes on by a tenth of a millisecond at the most when it is read.
        for(const uint64_t from=GpuNow();GpuNow()-from<GpuNsToAbs(5000000);)usleep(20);
        work(sides[1],GpuSurfaceRead);m.run();pump();
        const Late now=heard().late[1];
        CHECK(done(sides[1]) && now.count>then.count && now.in[5]+now.in[6]==then.in[5]+then.in[6]);
        lateBy=0;round();
    }
    // The looks go on beside it and find nothing missing, in any order.
    for(unsigned i=0;i<300;++i) {
        both();
        if(i%3==0) {round();pump();} else if(i%3==1) {pump();round();} else {m.deliver();round();pump();}
        settle();
        CHECK(done(sides[0]) && done(sides[1]));
    }
    CHECK(!heard().lost && !heard().fault && heard().heed==Rely);

    // By hand there and back, also with one on its way: the line is still there.
    CHECK(!heed(Listen));both();m.deliver();calls();CHECK(!done(sides[0]));settle();
    both();CHECK(!heed(HeedNot) && !m.gpu[A8XX_RBBM_INT_0_MASK] && m.through);m.handler(m.whom);settle();
    CHECK(done(sides[1]) && !heard().fault && m.through && !heed(Rely) && m.listens==1 && m.gpu[A8XX_RBBM_INT_0_MASK]==Bits);
    both();pump();
    CHECK(done(sides[1]) && !heard().fault);
    // The end: nobody is called any more, and one that was on its way does nothing.
    both();
    m.open(true);
    stop();
    CHECK(!m.through && m.silences==1 && !m.gpu[A8XX_RBBM_INT_0_MASK] && !running());
    const size_t seen=m.reads+m.gpu.size();
    const uint32_t raisedBefore=m.raised;
    m.handler(m.whom);calls();
    CHECK(m.reads+m.gpu.size()==seen && m.raised==raisedBefore && heed(Listen)==uint32_t(kIOReturnNotReady));
}

// What a program is promised for one buffer it gets, in the pieces that its side of the driver asks for, and no piece more would be had.
void largest()
{
    GpuDevice &device=*turnip::lateDevice();
    static GpuPage page;
    constexpr uint64_t Piece=16384;                     // kernelPage of TurnipMetal's backend/memory.cc
    GpuConnection *const program=device.open(&page,nullptr,7,"program",false);
    CHECK(program);
    GpuInfo info{};
    device.info(program,&info);
    const uint64_t asked=(info.max_bo_bytes+Piece-1)/Piece*Piece;
    const auto made=[&](uint64_t bytes) {
        GpuBoCreated got{};
        const IOReturn status=device.createBo(program,nullptr,{0,bytes,GpuBoNew,GpuBoCached|GpuBoNoCpu|GpuBoUnbacked},&got);
        if(!status)CHECK(got.bytes==bytes && got.iova>>32==(got.iova+bytes-1)>>32 && !device.closeHandle(program,got.handle));
        while(HostRunCalls(false)) {}
        return status;
    };
    CHECK(!made(asked) && !made(asked) && made(asked+Piece)==kIOReturnBadArgument);
    std::printf("the largest buffer: %#llx bytes\n",static_cast<unsigned long long>(asked));
}

// A program's job never ends. The GPU loses its power, comes back, and everybody else's jobs run again (SurfaceTurnip.h, halt and revive).
void recovery(Model &m)
{
    using namespace turnip;
    GpuDevice &device=*lateDevice();
    const uint64_t second=GpuNsToAbs(1000000000);
    const auto calls=[&] {while(HostRunCalls(false)) {}};
    const auto settle=[&] {for(unsigned i=0;i<12;++i) {CHECK(round());m.deliver();calls();}};
    struct Side {const char *name;bool server;GpuPage *page;GpuConnection *who=nullptr;GpuQueueCreated queue{};GpuBoCreated commands{};uint64_t value=0;};
    static GpuPage pages[3];
    Side bad{"bad",false,&pages[0]},good{"good",false,&pages[1]},server{"WindowServer",true,&pages[2]};
    int number=7;
    for(Side *s:{&bad,&good,&server}) {
        s->who=device.open(s->page,nullptr,number++,s->name,s->server);
        CHECK(s->who && !device.createQueue(s->who,&s->queue) && !device.createBo(s->who,nullptr,{0,GpuPageSize,GpuBoNew,GpuBoCached|GpuBoNoCpu},&s->commands));
        if(uint32_t *const at=reinterpret_cast<uint32_t *>(m.cpu(s->commands.iova,true))) {at[0]=m7::packet(0x10,1);at[1]=0;}
    }
    settle();
    const auto work=[&](Side &s) {
        const struct {GpuSubmit submit;GpuIb ib;} job={{s.queue.handle,1,0,0,0},{s.commands.iova,2,GpuIbBegins}};
        return device.submit(s.who,&job,sizeof job,&s.value);
    };
    const auto done=[&](const Side &s) {return s.who->slots.load(s.queue.value_slot)>=s.value;};
    const auto skipped=[&](const Side &s) {return s.who->slots.load(s.queue.fault_slot)==s.value;};
    CHECK(!heed(Listen) && !heed(Rely) && m.listens==1);
    // Everybody's jobs run, on their rings, before and after.
    const auto alive=[&](bool all) {
        for(Side *s:{&bad,&good,&server})if(all || s!=&bad)CHECK(!work(*s));
        settle();
        for(Side *s:{&bad,&good,&server})if(all || s!=&bad)CHECK(done(*s) && !skipped(*s));
        CHECK(!pending());
    };
    alive(true);
    const std::vector<uint32_t> order={Hardware,Attach,Ring,List,Engine,Init,Normal,List,Switching,Clock};
    const auto back=[&](bool blame,Given want,bool on=true) {
        const unsigned listened=m.listens;
        m.open(true);
        halt(on);
        CHECK(!m.through && m.calls && running());
        m.powerless();
        // Nobody touches the GPU now, whatever programs do: they submit, wait and look, an interrupt that was on its way comes late, memory comes
        // and goes, and the SMMU is told.
        const size_t reads=m.reads;
        m.handler(m.whom);
        CHECK(!work(good));
        device.completed();device.retired();calls();
        CHECK(!done(good));
        GpuBoCreated more{};
        CHECK(!device.createBo(good.who,nullptr,{0,GpuPageSize,GpuBoNew,GpuBoCached|GpuBoNoCpu},&more) && !device.closeHandle(good.who,more.handle));
        calls();
        CHECK(m.reads==reads);
        m.powered=true;                                 // the Surface's own part of the way up
        m.steps.clear();
        Report r{};
        Given given{};
        const uint32_t code=revive(blame,r,given);
        CHECK(!code && m.steps==order && r.step==Running && !r.blind && r.differs==2 && r.gpuClock && r.listBytes==16+(84+48)*8+107*12);
        CHECK(given.skipped==want.skipped && given.again==want.again && hang()==NoHang && running());
        if(given.skipped!=want.skipped || given.again!=want.again)std::printf("skipped %u again %u\n",given.skipped,given.again);
        CHECK(m.prepared && m.normal && m.kept==0x301000 && m.gpu[A8XX_CP_RB_BASE]==0x200000 && m.gpu[A8XX_CP_SQE_CNTL]==1 && !m.engineAtPrepare);
        m.open(false);
        // The interrupt is taken again as before.
        CHECK(m.listens==listened+1 && m.through && heard().heed==Rely && !heard().fault);
        settle();
        CHECK(done(bad) && skipped(bad)==blame && done(good) && !skipped(good) && done(server) && !skipped(server) && !pending());
    };
    // The program's job keeps the shader cores busy; WindowServer wants the GPU. For five seconds that is no hang.
    m.paused=true;m.busy=1u<<22|1;
    CHECK(!work(bad) && !work(good) && !work(server));
    for(unsigned i=0;i<12;++i) {CHECK(round());calls();}
    CHECK(!done(bad) && !done(good) && !done(server));
    lateBy=4*second;CHECK(round());
    lateBy+=2*second;CHECK(!round() && hang()==Overdue);
    back(true,{1,2});
    alive(true);
    // It is alone on the GPU, and computes for a minute: nobody is kept waiting, so nothing is done about it.
    m.paused=true;m.busy=1u<<22;
    CHECK(!work(bad));
    for(unsigned i=0;i<60;++i) {lateBy+=second;CHECK(round());}
    m.busy=0;m.paused=false;m.run();
    settle();
    CHECK(done(bad) && !skipped(bad));
    // The CP stands still, with nothing at work behind it: after five seconds that is a hang, and nobody is blamed for the first time. The power is
    // gone already here, so not even the interrupt's mask is written.
    m.paused=true;
    CHECK(!work(bad));
    unsigned n=0;
    for(;n<40 && round();++n)lateBy+=second/4;
    CHECK(n>=20 && n<=22 && hang()==StoodStill);
    m.powered=false;
    back(false,{0,1},false);
    alive(true);
    // Again and again: at the third time within a minute the program gets no more of the GPU, and the others do not notice.
    for(unsigned i=0;i<2;++i) {
        m.paused=true;m.busy=1u<<22;
        CHECK(!work(bad) && !work(server));
        for(n=0;n<40 && round();++n) {lateBy+=second/4;calls();}
        CHECK(hang()==Overdue);
        back(true,{1,1});
    }
    CHECK(work(bad)==kIOReturnNotPermitted);
    alive(false);
    // It does not come back: the device is lost, every wait ends, and nobody touches the GPU.
    m.paused=true;
    CHECK(!work(server) && !work(good));
    for(n=0;n<40 && round();++n)lateBy+=second/4;
    m.open(true);
    halt(true);
    m.powerless();
    m.powered=true;m.prepares=false;
    Report r{};
    Given given{};
    CHECK(revive(true,r,given)==uint32_t(kIOReturnIOError) && r.step==Hardware);
    m.powered=false;
    const size_t reads=m.reads;
    stop();
    CHECK(!running() && !round() && m.reads==reads && m.lines.back().find("LOST")!=std::string::npos && work(good)==kIOReturnNotResponding);
    m.handler(m.whom);calls();
    CHECK(m.reads==reads && revive(true,r,given)==uint32_t(kIOReturnNotReady));
    lateBy=0;
}

// A GPU that takes its time to wake: no job is lost, and nothing is started anew. Every job finds it off. Two come from each in turn: the first needs a change of rings, the second only the write pointer.
void sluggish(Model &m)
{
    using namespace turnip;
    GpuDevice &device=*lateDevice();
    const auto calls=[&] {while(HostRunCalls(false)) {}};
    struct Side {GpuPage *page;GpuConnection *who=nullptr;GpuQueueCreated queue{};GpuBoCreated commands{};uint64_t value=0;};
    static GpuPage pages[2];
    Side program{&pages[0]},server{&pages[1]};
    for(Side *s:{&program,&server}) {
        s->who=device.open(s->page,nullptr,s==&server?8:7,s==&server?"WindowServer":"program",s==&server);
        CHECK(s->who && !device.createQueue(s->who,&s->queue) && !device.createBo(s->who,nullptr,{0,GpuPageSize,GpuBoNew,GpuBoCached|GpuBoNoCpu},&s->commands));
        if(uint32_t *const at=reinterpret_cast<uint32_t *>(m.cpu(s->commands.iova,true))) {at[0]=m7::packet(0x10,1);at[1]=0;}
    }
    const auto work=[&](Side &s) {
        const struct {GpuSubmit submit;GpuIb ib;} job={{s.queue.handle,1,0,0,0},{s.commands.iova,2,GpuIbBegins}};
        return device.submit(s.who,&job,sizeof job,&s.value);
    };
    const auto done=[&](const Side &s) {return s.who->slots.load(s.queue.value_slot)>=s.value;};
    using Clock=std::chrono::steady_clock;
    const auto since=[](Clock::time_point from) {return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now()-from).count();};
    // As the service's thread does it: it rests until it is called, and looks. LOOKS: whether it is there from the beginning; otherwise only the core's own alarm goes on with the write until the GPU is on.
    const auto through=[&](const Side &s,bool looks) -> bool {
        const auto from=Clock::now();
        const auto off=[&] {const std::lock_guard<std::recursive_mutex> alone(m.one);return m.asleep;};
        if(!looks) {
            while(off() && since(from)<500)calls();
            CHECK(!off() && since(from)<m.wakeMs+90);
        }
        while(!done(s) && since(from)<5000) {
            rest(4);(void)lifted();
            if(!round()) {
                const Trouble t=trouble();
                std::printf("hang %u after %lld ms: by %u, register %x, value %x, ring %u, %u us\n",unsigned(hang()),static_cast<long long>(since(from)),t.by,t.reg,t.value,t.ring,t.us);
                CHECK(!"the GPU counts as hung");
                return false;
            }
            m.deliver();calls();
        }
        CHECK(done(s));
        return done(s);
    };
    for(unsigned i=0;i<12;++i) {CHECK(round());m.deliver();calls();}
    const auto sleeps=[&] {
        for(unsigned i=0;i<100 && pending();++i) {(void)lifted();CHECK(round());m.deliver();calls();}           // a change of rings may still be on its way
        const std::lock_guard<std::recursive_mutex> alone(m.one);
        CHECK(!pending());
        m.raised=0;
        if(!m.asleep)m.nap();
        CHECK(m.asleep);
    };
    for(const bool looks:{true,false})for(const int ms:{0,2,5,20}) {
        m.wakeMs=ms;
        const unsigned slept=m.sleeps,switched=m.switches;
        const auto from=Clock::now();
        for(unsigned i=0;i<12;++i) {
            Side &s=i&2?server:program;
            sleeps();
            const auto before=Clock::now();
            CHECK(!work(s));
            // Whoever hands a job in is not held up for the whole of it.
            if(ms==20) {
                CHECK(since(before)<15);
                const std::lock_guard<std::recursive_mutex> alone(m.one);
                CHECK(m.left_on());                     // the GMU has been asked to leave it on once it is there
            }
            if(!through(s,looks))return;
            CHECK(hang()==NoHang && running() && !trouble().by);
        }
        CHECK(m.sleeps>=slept+11 && m.switches>=switched+5 && m.switches<switched+10);
        std::printf("a wake of %d ms%s: 12 jobs in %lld ms\n",ms,looks?"":", nobody looks",static_cast<long long>(since(from)));
        CHECK(!m.gone);                                 // it was asked to stay on, and so it had not gone again when somebody came back
    }
    // A GPU that takes as long as the Surface's, and nobody who asks for it before it can be there: the write, one more right behind it, and then only the alarm. Whoever looks meanwhile goes away again.
    for(const unsigned nap:{0u,150u,200u})for(const bool looks:{true,false}) {
        m.wakeUs=220;m.nap_=nap;naps(nap);
        m.asked=m.early=0;
        const unsigned slept=m.sleeps,had=wakes().count;
        unsigned tooEarly=0;
        for(unsigned i=0;i<24;++i) {
            Side &s=i&2?server:program;
            sleeps();
            m.early=0;
            CHECK(!work(s));
            if(!through(s,looks))return;
            CHECK(hang()==NoHang && running() && !trouble().by);
            tooEarly+=m.early>1;
        }
        const unsigned woke=m.sleeps-slept;
        CHECK(woke>=23 && wakes().count>=had+23 && (!nap || !tooEarly));
        std::printf("a wake of 220 us, nobody asks for %u%s: asked %.1f times each\n",nap,looks?"":", nobody looks",double(m.asked)/woke);
        CHECK(!nap || m.asked<woke*16);
    }
    m.wakeUs=-1;
    // All of what follows with it: a GPU that goes off in between, one that takes long, one that never comes.
    naps(150);m.nap_=0;
    // It goes off in the middle of the words for a change of rings. All of them have to be there when the last one is taken (Model::change).
    for(const int ms:{-1,2})for(int words=0;words<4;++words)for(unsigned i=0;i<2;++i) {
        m.wakeMs=ms;
        Side &s=i&1?server:program;
        sleeps();
        m.falls=words;
        CHECK(!work(s));
        if(!through(s,true))return;
        CHECK(m.falls<0 && hang()==NoHang && !trouble().by);
    }
    m.wakeMs=2;
    // Two jobs of the same program with a rest before each: nothing changes rings before the second, so it ends with the time stamps of BV. If nobody has said that the GPU may rest, they go astray, as on
    // the Surface up to 27.3-1.1.17.
    for(const bool says:{false,true}) {
        rests(says);
        const unsigned stamped=m.stamped,told=m.told;
        for(unsigned i=0;i<3;++i) {
            sleeps();
            CHECK(!work(program));
            if(!through(program,true))return;
        }
        CHECK(says?!m.astray && m.stamped>=stamped+2 && m.told==told+3:m.astray>=2 && m.stamped==stamped && m.told==told);
        m.astray=0;
    }
    // It does not come by a write. The service's thread puts it on with a vote.
    m.stubborn=true;
    for(unsigned i=0;i<6;++i) {
        Side &s=i&1?server:program;
        sleeps();
        CHECK(!work(s));
        if(!through(s,true))return;
        CHECK(hang()==NoHang && !trouble().by);
    }
    // Nor by that: after a tenth of a second it is a failure, and it is known of what.
    m.mute=true;
    sleeps();
    const auto from=Clock::now();
    CHECK(!work(program));
    while(round() && since(from)<8000) {calls();rest(4);(void)lifted();}
    const Trouble t=trouble();
    CHECK(hang()==RingFailed && t.by==4 && t.us>=90000 && t.us<1000000 && (t.reg==A8XX_CP_CONTEXT_SWITCH_SMMU_INFO || t.reg==A8XX_CP_RB_WPTR));
    std::printf("it never comes: given up for register %x, value %x, ring %u after %u us\n",t.reg,t.value,t.ring,t.us);
    m.mute=m.stubborn=false;m.asleep=false;
}
// The GPU goes to sleep as a whole, and who has something for it waits until it is back (SurfaceTurnip.h, doze).
void slumbers(Model &m)
{
    using namespace turnip;
    GpuDevice &device=*lateDevice();
    const auto calls=[&] {while(HostRunCalls(false)) {}};
    const auto settle=[&] {for(unsigned i=0;i<12;++i) {CHECK(round());m.deliver();calls();}};
    struct Side {GpuPage *page;GpuConnection *who=nullptr;GpuQueueCreated queue{};GpuBoCreated commands{};uint64_t value=0;};
    static GpuPage pages[3];
    Side program{&pages[0]},server{&pages[1]},film{&pages[2]};
    for(Side *s:{&program,&server,&film}) {
        s->who=device.open(s->page,nullptr,s==&server?8:s==&film?9:7,s==&server?"WindowServer":s==&film?"film":"program",s==&server);
        CHECK(s->who && !device.createQueue(s->who,&s->queue) && !device.createBo(s->who,nullptr,{0,GpuPageSize,GpuBoNew,GpuBoCached|GpuBoNoCpu},&s->commands));
        if(uint32_t *const at=reinterpret_cast<uint32_t *>(m.cpu(s->commands.iova,true))) {at[0]=m7::packet(0x10,1);at[1]=0;}
    }
    settle();
    const auto work=[&](Side &s) {
        const struct {GpuSubmit submit;GpuIb ib;} job={{s.queue.handle,1,0,0,0},{s.commands.iova,2,GpuIbBegins}};
        return device.submit(s.who,&job,sizeof job,&s.value);
    };
    const auto done=[&](const Side &s) {return s.who->slots.load(s.queue.value_slot)>=s.value;};
    const auto called=[&] {
        // As GpuTrial.h waits: a call for something else ends nothing. No wait for the GPU ends by itself here (DozeIo), and alarm() ends a test that waits for ever.
        while(quiet(100)) {}
        CHECK(!quiet(0));
    };
    CHECK(!heed(Listen) && !heed(Rely));
    // The first job that a program has for a while calls for the clock, also beside a film, whose jobs come all the time and call for nothing (patches/0034). Here it is its first at all, for by the
    // stand-in's clock a rest would take seconds.
    CHECK(!work(film) && lifts()==1 && lifted());
    for(unsigned i=0;i<20;++i) {settle();CHECK(!work(film) && !work(server));}
    CHECK(lifts()==1 && !lifted());
    CHECK(!work(program) && lifts()==2 && lifted());
    CHECK(!work(program) && lifts()==2 && !lifted());
    settle();
    for(Side *s:{&program,&server})CHECK(!work(*s));
    CHECK(pending() && !doze());                        // somebody is at it
    settle();
    CHECK(done(program) && done(server));
    // Down and up as GpuTrial.h does it.
    const auto down=[&] {halt(true);m.powerless();};
    const auto up=[&] {
        m.powered=true;
        Report r{};
        Given given{};
        CHECK(!revive(false,r,given) && !given.skipped && !given.again && running());
    };
    // Nobody wants anything: nothing is called for, and it comes back.
    CHECK(doze() && quiet(1));
    down();
    const size_t before=m.reads;
    CHECK(quiet(1) && m.reads==before);
    up();
    for(Side *s:{&program,&server})CHECK(!work(*s));
    settle();
    CHECK(done(program) && done(server));
    // A job is taken without a wait, whoever carries it to the GPU sleeps, and the service's thread, which rests, is called. Then it runs.
    for(unsigned i=0;i<20;++i) {
        CHECK(doze());
        down();
        const size_t reads=m.reads;
        const uint64_t from=GpuNow();
        CHECK(!work(i&1?server:program) && GpuNow()-from<GpuNsToAbs(500000000));
        std::atomic<bool> over{false};
        std::thread carrier([&] {while(!over)if(!HostRunCalls(false))std::this_thread::yield();});
        called();
        CHECK(GpuNow()-from<GpuNsToAbs(1000000000) && m.reads==reads && !done(i&1?server:program));
        (void)lifted();
        up();
        over=true;
        carrier.join();
        settle();
        CHECK(done(program) && done(server) && !heard().fault);
    }
    // Memory without pages asks for the GPU on the program's own thread.
    {
        CHECK(doze());
        down();
        GpuBoCreated hollow{};
        std::atomic<uint32_t> ended{~0u};
        std::thread program_([&] {ended=uint32_t(device.createBo(program.who,nullptr,{0,GpuPageSize*16,GpuBoNew,GpuBoSparse},&hollow));});
        called();
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        CHECK(ended==~0u);
        up();
        program_.join();
        CHECK(!ended);
        settle();
    }
    // A program that hands in jobs all the time, and a GPU that would sleep all the time: every job runs, once.
    {
        std::atomic<bool> over{false};
        unsigned given=0,slept=0,refused=0;
        std::thread busy([&] {for(;given<3000;++given) {CHECK(!work(program));for(unsigned i=0;i<given%40;++i)std::this_thread::yield();}over=true;});
        m.slow=true;
        std::atomic<bool> through{false};
        std::thread carrier([&] {while(!through)if(!HostRunCalls(false))std::this_thread::yield();});
        for(const uint64_t from=GpuNow();(!over || pending()) && GpuNow()-from<GpuNsToAbs(UINT64_C(60000000000));) {
            if(doze()) {++slept;down();while(!over && quiet(1)) {}up();}
            else ++refused;
            (void)round();m.deliver();
        }
        busy.join();
        for(unsigned i=0;i<200 && !done(program);++i) {(void)round();m.deliver();std::this_thread::sleep_for(std::chrono::milliseconds(1));}
        through=true;carrier.join();
        m.slow=false;
        settle();
        CHECK(done(program) && given==3000 && slept>10 && running() && !heard().fault);
        std::printf("slumber: %u times between %u jobs, %u times somebody was at it\n",slept,given,refused);
    }
    // The end comes while somebody waits: that one is told, and nobody hangs.
    CHECK(doze());
    down();
    std::atomic<uint32_t> ended{~0u};
    GpuBoCreated hollow{};
    std::thread program_([&] {ended=uint32_t(device.createBo(program.who,nullptr,{0,GpuPageSize*16,GpuBoNew,GpuBoSparse},&hollow));});
    called();
    stop();
    program_.join();
    CHECK(ended==uint32_t(kIOReturnNotResponding) && !running());
}

void started(Model &m,const turnip::Report &r,turnip::Privilege privilege,const std::vector<uint32_t> &sqe,const std::vector<uint32_t> &aqe)
{
    using namespace turnip;
    const std::vector<uint32_t> order={Tables,Microcode,Hardware,Attach,Ring,List,Engine,Init,Normal,Checks,Checks,List,Switching,Checks,
        Checks,Checks,Checks,Discard,Clock,Core,Running};
    CHECK(m.steps==order && r.step==Running && !r.status);
    // The checks: the first two before the list, on a GPU that knows of no switch; two switches, there and back; all right.
    CHECK(r.checked==6 && m.switches==2 && !m.loaded && !r.lost && !r.alone && !r.blind && m.gpu[Model::of(1,0x8e50)]==1);
    // The CP knows the list, has read it, and says so. Only the GMEM's two limits read something else later: Bus::normal of the model writes none.
    CHECK(m.kept==0x301000 && r.differs==2 && r.lock[3]==(84u|48u<<8|107u<<16) && !r.lock[0] && !r.lock[1] && r.lock[2]==1);
    CHECK(r.level==1 && r.kept[0]==0x301000 && !r.kept[1] && r.kept[2]==0xc0000000 && switched()==2);
    for(uint32_t i=0;i<r.checked;++i)
        CHECK(r.checks[i].which==i && r.checks[i].good() && r.checks[i].fill==checkColor && r.checks[i].low==checkColor &&
              r.checks[i].copy==checkSource(5*64+5));

    // The SMMU: the GPU's bank on the core's tables with the Surface's own values, except the walk; nothing else was written.
    const uint32_t b=contexts;
    const uint64_t ttbr0=m.smmu[b+0x20]|uint64_t(m.smmu[b+0x24])<<32,ttbr1=m.smmu[b+0x28]|uint64_t(m.smmu[b+0x2c])<<32;
    CHECK(ttbr0==r.ttbr0 && ttbr0>>48==1 && (ttbr0&0xfff)==0 && (ttbr0&0xfffffffff000)!=oldRoot && m.root());
    CHECK(ttbr1>>48==1 && (ttbr1&0xfffffffff000) && (ttbr1&0xfffffffff000)!=(ttbr0&0xfffffffff000));
    CHECK(m.smmu[b]==0x1127 && m.smmu[b+0x30]==0x80803519 && m.smmu[b+0x10]==0x38002 && m.smmu[b+0x38]==0xff44 && !m.smmu[b+0x3c]);
    CHECK(m.smmu[0x1000]==0x1f300 && m.smmu[0x1800]==1 && r.streams==2 && r.outputBits==40 && !r.mismatch);
    for(const uint32_t at:m.smmuWrites)
        CHECK(at==0x1000 || at==0x1800 || at==0x6008 || at==0x600c || (at>=b && at<b+0x1000 && (at-b<=0x3c || at-b==0x610 || at-b==0x620 || at-b==0x7f0)));
    // Its page to lose writes in is one page of the core's, and every page without memory leads there: for writing, if that works.
    const uint64_t nowhere=m.smmu[0x6008]|uint64_t(m.smmu[0x600c])<<32;
    CHECK(nowhere && !(nowhere&0xfff) && ram.at(nowhere) && r.loses==m.loses && m.smmu[b+4]==(m.loses?0x23u:3u));
    // The bank is off while it is turned, on only at the end, and the caches are told in between.
    const auto first=[&](uint32_t at) {return std::find(m.smmuWrites.begin(),m.smmuWrites.end(),at)-m.smmuWrites.begin();};
    CHECK(m.smmuWrites[0]==b && first(b+0x20)<first(b+0x610) && first(b+0x610)<first(b+0x7f0));
    CHECK(std::count(m.smmuWrites.begin(),m.smmuWrites.begin()+first(b+0x7f0)+2,b)==2);
    // The GMU's bank and every stream are as they were.
    CHECK(m.smmu[b+0x1020]==uint32_t(gmuRoot) && m.smmu[b+0x1000]==0x1027 && m.smmu[b+0x1030]==0x80802020);
    CHECK(m.smmu[0x800+4*gpuSlot]==0x80000000 && !m.smmu[0xc00+4*gpuSlot] && m.smmu[0x800+4*lpacSlot]==0x80000001 &&
          !m.smmu[0xc00+4*lpacSlot] && m.smmu[0xc00+4*gmuSlot]==1);

    // The Surface's own part came between the tables and the CP's start, and its second part after CP_ME_INIT was read.
    CHECK(m.prepared && m.privilege==privilege && !m.engineAtPrepare && !m.baseAtPrepare && m.normal && m.readAtNormal==10);

    // The ring's registers: ring 0, its size as the Surface's one ring had it, the microcode at upstream's addresses.
    CHECK(m.gpu[A8XX_CP_RB_BASE]==0x200000 && !m.gpu[A8XX_CP_RB_BASE+1] && m.gpu[A8XX_CP_RB_CNTL]==0x20c);
    CHECK(m.gpu[A8XX_CP_RB_RPTR_ADDR]==0x310000 && m.gpu[A8XX_CP_RB_RPTR_ADDR_BV]==0x310008);
    CHECK(m.gpu[A8XX_CP_SQE_INSTR_BASE]==0x100000 && m.gpu[A8XX_CP_AQE_INSTR_BASE_0]==0x180000 && m.gpu[A8XX_CP_SQE_CNTL]==1);
    CHECK(!m.gpu[A8XX_CP_APERTURE_CNTL_HOST]);
    // The microcode is what was given, and behind it zeros to the end of its pages.
    for(uint32_t i=0;i<sqeBytes/4;i+=97)CHECK(m.load(0x100000+i*4)==sqe[i]);
    for(uint32_t i=0;i<aqeBytes/4;i+=97)CHECK(m.load(0x180000+i*4)==aqe[i]);
    CHECK(m.load(0x100000+sqeBytes-4)==sqe.back() && m.load(0x180000+aqeBytes-4)==aqe.back() && m.faults.empty());

    // The first words on the ring are those the Surface's driver has always sent (drivers/gpu/GpuProtocol.h, initPackets), with the
    // list's address.
    unsigned init[10];
    CHECK(m7::initPackets(init)==10 && init[7]==m7::list);
    init[7]=0x301000;
    CHECK(m.ringWords.size()>=10 && !std::memcmp(m.ringWords.data(),init,sizeof init));
    if(failures)for(size_t i=0;i<m.ringWords.size() && i<40;++i)std::printf("ring %2zu: %08x\n",i,m.ringWords[i]);
    // Then the two checks, and behind them protection off, the records' addresses and a yield: a8xx_preempt_start.
    uint32_t drawn[CheckWords];
    const uint32_t words=checkWords(drawn,CheckWords,GpuPoolStart,0x302000,0xcc900db0);
    const size_t begun=10+2*words;
    CHECK(words<=CheckWords && m.ringWords.size()>begun+2 && !std::memcmp(&m.ringWords[10],drawn,words*4) &&
          !std::memcmp(&m.ringWords[10+words],drawn,words*4));
    CHECK(m.ringWords[begun]==m7::packet(0x5f,1) && !m.ringWords[begun+1]);
    bool record=false,yielded=false;
    for(size_t i=begun+2;i+2<m.ringWords.size();++i) {
        record|=m.ringWords[i]==0x10000000 && !m.ringWords[i+1];
        yielded|=m.ringWords[i]==m7::packet(0x6b,4);
    }
    CHECK(record && yielded);

    // The list for a switch: Linux's three for this GPU, each register with what it read as, the third pipe by pipe.
    const uint8_t *list=m.cpu(0x301000);
    CHECK(list && r.listBytes==16+(84+48)*8+107*12 && r.pairs==132 && r.triplets==107);
    if(list) {
        uint32_t w[4+2*132+3*107];
        std::memcpy(w,list,sizeof w);
        CHECK(!w[0] && !w[1] && w[2]==1 && w[3]==(84u|48u<<8|107u<<16));
        CHECK(w[4]==x285Ifpc[0] && w[5]==Model::content(x285Ifpc[0],0) && w[4+2*84]==x285Pwrup[0] &&
              w[5+2*131]==Model::content(x285Pwrup[47],0));
        const uint32_t *t=w+4+2*132;
        CHECK(t[0]==1u<<12 && t[1]==x285Dynamic[0].reg && t[2]==Model::content(x285Dynamic[0].reg,1));
        CHECK(t[3*106]==7u<<12 && t[3*106+1]==0x8b8 && t[3*106+2]==Model::content(0x8b8,7));
        for(uint32_t i=0;i<107;++i)if(t[3*i+1]==0x8e50)CHECK(t[3*i]==1u<<12 && t[3*i+2]==1);
        for(uint32_t i=0;i<107;++i)CHECK(t[3*i]>>12>=1 && t[3*i]>>12<=7 && !(t[3*i]&0xfff));
        // The one that does not read as written is listed as written, in both lists.
        unsigned found=0;
        for(uint32_t i=0;i<48;++i)if(w[4+2*(84+i)]==0x8f00) {++found;CHECK(w[5+2*(84+i)]==0x20006);}
        for(uint32_t i=0;i<107;++i)if(t[3*i+1]==0x8f00) {++found;CHECK(t[3*i+2]==0x20006);}
        CHECK(found==2);
    }
    CHECK(m.piped.size()==45);

    // With all of CP_APRIV_CNTL the CP's buffers are its own; otherwise they are mapped as every program's pages are.
    const bool privileged=privilege==AllPrivilege;
    const auto shared=[&](uint64_t iova) {return bool(m.entry(iova)&0x40);};
    CHECK(shared(0x200000)!=privileged && shared(0x310000)!=privileged && shared(0x10000000)!=privileged && shared(0x301000)!=privileged);
    CHECK(shared(0x100000) && m.entry(0x200000) && m.reach(0x10000000,true) && !m.reach(0x200000,true));

    // The core runs: programs' addresses begin behind the records, and a round finds nothing to do.
    CHECK(running() && round() && !pending() && r.gpuClock && r.cpuClock);
    char text[4096];
    CHECK(describe(text,sizeof text)>0 && std::strstr(text,m.loses?"writes to unbound pages: lost":"writes to unbound pages: a fault each"));
    faulted(0x12345000);
    CHECK(round());
    // A surface the GPU knows nothing of holds nobody up.
    CHECK(turnip::drawn(&m,1000000));
    frames(m);
    Report again{};
    CHECK(start(setupOf(m,privilege,sqe,aqe),again)==uint32_t(kIOReturnBusy));
    // Stopped: the Surface's driver takes the GPU's power next, so nothing asked later may reach the GPU or its SMMU.
    uint32_t value=0;
    CHECK(!lateRead(A8XX_CP_RB_RPTR,&value) && !lateWrite(A8XX_CP_SQE_INSTR_BASE+7,5) && m.gpu[A8XX_CP_SQE_INSTR_BASE+7]==5);
    const size_t said=m.lines.size();
    lateLog("before the stop");
    CHECK(m.lines.size()==said+1);
    stop();
    // The core said that the device is lost, while it could still say so.
    CHECK(!running() && !round() && turnip::drawn(&m,1000000) && m.lines.size()==said+2 && m.lines.back().find("LOST")!=std::string::npos);
    lateLog("after the stop");
    CHECK(m.lines.size()==said+2);
    const size_t gpuSeen=m.reads+m.gpu.size(),smmuSeen=m.smmuWrites.size();
    CHECK(lateRead(A8XX_CP_RB_RPTR,&value) && value==~0u && lateWrite(A8XX_CP_SQE_INSTR_BASE+9,5) && lateTlb(contexts+0x620,1));
    faulted(0x12345000);
    CHECK(!round() && !pending() && describe(text,sizeof text)>0);
    CHECK(m.reads+m.gpu.size()==gpuSeen && m.smmuWrites.size()==smmuSeen && !m.gpu.count(A8XX_CP_SQE_INSTR_BASE+9));
}
}

int main(int argc,char **argv)
{
    using namespace turnip;
    std::string which=argc>1?argv[1]:"privileged";
    static Model m;
    if(const size_t at=which.find("-off");at!=std::string::npos) {which.resize(at);m.guards=true;}
    const std::vector<uint32_t> sqe=image(sqeBytes,0x51e00000),aqe=image(aqeBytes,0xa9e00000);
    Report r{};
    const std::map<std::string,Model::Fault> faults={{"every",Model::Every},{"never",Model::Never},{"listed",Model::ByList},
        {"hidden",Model::Hidden},{"framed",Model::ByFrame},{"blind",Model::None},{"plain",Model::None}};
    if(const auto put=faults.find(which);put!=faults.end()) {
        // Fills that write 0 stop nothing: the start says in which state they do, and leaves the GPU in one where they do not.
        m.fault=put->second;
        m.blind=which=="blind";
        // "plain" is every start on the Surface up to 27.3-0.2.8: no fault, but no privilege either.
        CHECK(!start(setupOf(m,which=="plain"?NoPrivilege:RingPrivilege,sqe,aqe),r) && r.step==Running && running() && !m.loaded);
        std::string right;
        for(uint32_t i=0;i<r.checked;++i) {
            const Check &c=r.checks[i];
            right+=char('0'+c.which);
            right+=c.good()?'+':'-';
            // Wrong is 0 in the two rows of each, and nothing else.
            if(c.which>9)right+='.';
            if(!c.good())CHECK(!c.status && !c.fill && !c.low && !c.copy && c.wrong==3*2*64);
        }
        const bool stays=which!="every" && which!="framed" && which!="blind",all=which=="never" || which=="plain";
        CHECK(right==(which=="every"?"0-1-2-3-4-5-":which=="framed"?"0+1+2+3+4-5+":which=="blind"?"0+1+2+3+4+5+":which=="hidden"?"0+1+2+3-4-5-9-:-.":
            "0+1+2+3-4-5-9+:+."));
        CHECK(r.alone==stays && !m.loaded && m.switches==2 && m.gpu[Model::of(1,0x8e50)]==1);
        // What the switches left wrong is named, and has its value again.
        CHECK(r.lost==(which=="listed"?1u:all?Model::losses():0u) && (r.blind==1)==(which=="blind"));
        // Whether the CP knew of the list, and read it: what tells the two apart that look the same.
        CHECK(r.level==(which!="plain") && r.kept[0]==(which=="plain"?0u:0x301000u) && r.lock[2]==(which!="plain"));
        if(which=="listed")CHECK(r.losses[0].at==(1u<<16|0x8e07) && r.losses[0].from==Model::content(0x8e07,1) &&
            r.losses[0].to==(Model::content(0x8e07,1)^0x40) && m.gpu[Model::of(1,0x8e07)]==Model::content(0x8e07,1));
        if(all) {
            CHECK(r.losses[0].at==0xae6b && r.losses[0].from==Model::content(0xae6b,0) && !r.losses[0].to && m.draws());
            CHECK(m.gpu[0x8f00]==0x20006 && m.gpu[Model::of(1,0x8e09)]==Model::content(0x8e09,1));
        }
        // An unreadable register: the first list is empty. The CP reads the list at every switch, and by then it has every value.
        if(which=="blind")CHECK(r.listBytes==16+(84+48)*8+107*12);
        // The jobs of all four rings run, in the order they come, and no switch is asked for where the CP stays.
        uint32_t number[6]={};
        for(unsigned i=0;i<6;++i) {
            const uint32_t ring=(i*3+1)%4;
            CHECK(!lateJob(ring,&number[i]));
            for(unsigned k=0;k<8 && lateDone(ring)!=number[i];++k)round();
            CHECK(lateDone(ring)==number[i] && (!stays || !i || number[i]==number[i-1]+1));
        }
        CHECK((m.switches==2)==stays && running());
        if(stays) {
            // One that does not end is hung after half a minute, not before.
            m.consumes=false;
            CHECK(round() && !lateJob(2,&number[0]) && round() && lateDone(2)!=number[0]);
            CHECK(!lateOverdue(UINT64_C(29000000000)) && lateOverdue(UINT64_C(31000000000)));
        } else {
            // Where rings are switched it is after five seconds, as for upstream: a program's work that cannot be interrupted holds a switch up for
            // as long as it takes.
            m.consumes=false;
            CHECK(round() && !lateJob(2,&number[0]) && round() && lateDone(2)!=number[0]);
            CHECK(!lateOverdue(UINT64_C(4000000000)) && lateOverdue(UINT64_C(6000000000)));
        }
    } else if(which=="privileged" || which=="ring" || which=="keeps") {
        m.loses=which!="keeps";
        const Privilege privilege=which=="privileged"?AllPrivilege:RingPrivilege;
        CHECK(!start(setupOf(m,privilege,sqe,aqe),r));
        if(!failures)started(m,r,privilege,sqe,aqe);
        else std::printf("step %u status %#x detail %#x value %#x tables %u\n",r.step,r.status,r.detail,r.value,r.tablesStep);
    } else if(which=="heard" || which=="deaf" || which=="storm" || which=="held" || which=="unwired" || which=="masked") {
        CHECK(!start(setupOf(m,RingPrivilege,sqe,aqe),r) && running() && !r.alone);
        m.open(false);
        if(!failures)interrupts(m,which);
    } else if(which=="largest") {
        CHECK(!start(setupOf(m,RingPrivilege,sqe,aqe),r) && running());
        if(!failures)largest();
    } else if(which=="hung") {
        CHECK(!start(setupOf(m,RingPrivilege,sqe,aqe),r) && running() && !r.alone);
        m.open(false);
        if(!failures)recovery(m);
    } else if(which=="slow") {
        CHECK(!start(setupOf(m,RingPrivilege,sqe,aqe),r) && running() && !r.alone);
        m.open(false);
        alarm(100);
        if(!failures)sluggish(m);
        alarm(0);
    } else if(which=="naps") {
        CHECK(!start(setupOf(m,RingPrivilege,sqe,aqe),r) && running() && !r.alone);
        alarm(100);
        if(!failures)slumbers(m);
        alarm(0);
    } else if(which=="no-walk") {
        // An SMMU that cannot read tables through the caches is left exactly as it was.
        m.walks=false;
        CHECK(start(setupOf(m,AllPrivilege,sqe,aqe),r)==uint32_t(kIOReturnUnsupported) && r.step==Tables && m.smmuWrites.empty() && !m.prepared);
    } else if(which=="no-route") {
        // So is one whose stream does not lead to the GPU's bank.
        m.routes=false;
        CHECK(start(setupOf(m,AllPrivilege,sqe,aqe),r)==uint32_t(kIOReturnNotReady) && r.step==Tables && m.smmuWrites.empty() && !m.prepared);
    } else if(which=="stuck") {
        // A CP that reads nothing: the start ends there, and nothing later was begun.
        m.consumes=false;
        CHECK(start(setupOf(m,AllPrivilege,sqe,aqe),r)==uint32_t(kIOReturnTimeout) && r.step==Init && r.detail==10 && !r.value && !m.normal);
        CHECK(m.steps.back()==Init && !running() && !round());
    } else if(which=="refused") {
        // The Surface's own part says no: the CP is never started.
        m.prepares=false;
        CHECK(start(setupOf(m,AllPrivilege,sqe,aqe),r)==uint32_t(kIOReturnIOError) && r.step==Hardware && !m.gpu.count(A8XX_CP_SQE_CNTL) &&
              !m.gpu.count(A8XX_CP_RB_BASE));
    } else {
        std::printf("unknown case %s\n",which.c_str());
        return 2;
    }
    // What the Surface's driver does behind a start that failed, wherever it ended (GpuTrial.h, turnipRun). 27.3-0.0.16 took a lock
    // here that a start which ends before the rings has not made.
    if(which=="no-walk" || which=="no-route" || which=="stuck" || which=="refused") {
        const size_t written=m.gpu.size(),translated=m.smmuWrites.size();
        stop();
        stop();
        CHECK(!running() && !round() && !pending() && m.gpu.size()==written && m.smmuWrites.size()==translated);
        uint32_t value=0;
        CHECK(lateRead(A8XX_CP_RB_RPTR,&value) && lateWrite(A8XX_CP_SQE_INSTR_BASE+7,5));
        lateLog("after the stop");
        CHECK(m.lines.empty());
    }
    CHECK(!m.gate.refused);
    CHECK(!m.astray && (m.guards || !m.told));          // and where it never rests, no word is another than before
    if(m.guards) {
        const Wakes w=wakes();
        std::printf("off: %u times, %u holds, %u interrupts of which %u found it off, %u wakes, at most %u us\n",m.sleeps,m.holds,m.alives,m.refusals,w.count,w.most);
        CHECK(m.woken==w.count);
        std::printf("time stamps of BV: %u in the record, %u astray\n",m.stamped,m.astray);
        CHECK(m.holds && (!m.naps || (m.sleeps && w.count)));
        // A look at every job would keep the GPU from its rest: only one that lasts is looked at.
        if(which=="heard")CHECK(m.holds<m.alives/4);
    }
    std::printf(failures?"turnip start %s%s: FAILED\n":"turnip start %s%s: ok\n",which.c_str(),m.guards?"-off":"");
    HostShutdown();
    return failures!=0;
}

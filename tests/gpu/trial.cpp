// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The GPU's start and end (drivers/gpu/GpuTrial.h) on a model of the hardware: clocks, the SMMU, the GMU and its queues, the CP's
// registers. SurfaceTurnip.cpp is checked on its own (turnip_start.cpp); here a stand-in takes its place. Until 27.3-0.0.23 this file
// also had the two older routes' jobs (deprecated/gpu).
#define SURFACE_M7 1
#define M6_TABLET 1
#include "../../drivers/display/SurfaceScanout.h"
#include "../../drivers/gpu/GpuTrial.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdio>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>
using namespace m7;
using Words=std::vector<unsigned>;

static Words file(const char *path,unsigned length) {
    std::ifstream f(path,std::ios::binary|std::ios::ate);
    assert(f && f.tellg()==length);
    Words out(length/4);
    assert(f.seekg(0).read(reinterpret_cast<char *>(out.data()),length));
    return out;
}
static Words micro(117596/4), mainSQ(119828/4), auxAQ(31940/4);
static Images images() {
    return {micro.data(),mainSQ.data(),auxAQ.data(),117596,119828,31940};
}
static void synthetic() {
    unsigned ix=0;
    for (unsigned i=0;i<12;i++,ix+=4) micro[ix+2]=i<9 ? 1:7;
    for (auto segment:{std::pair{0u,0x210u},{0x4000u,0x1c80cu},
                       {0x10007f98u,0x28u},{0x10007fdcu,0x18u}}) {
        micro[ix]=segment.first; micro[ix+1]=segment.second;
        micro[ix+2]=micro[ix+3]=0xefbeadde;
        ix+=4+segment.second/4;
    }
    micro[micro.size()-5]=0x50020026;
    mainSQ[1]=0x1700100; auxAQ[1]=0x1700030;
}

// The command database. Short: every rail has the corners 56, 64 and 128, as
// up to rc20. Otherwise (rc21) the rails differ, as on a device: GX has the
// corners of the table and beyond but not 192, MX ends at 224, GMxC and GBX
// have few, and a list ends in zeros.
static std::vector<uint8_t> database(bool full=false) {
    std::vector<uint8_t> data(0x20000);
    auto w=[&](unsigned j,unsigned v) {
        for (int k=0;k<4;k++) data.at(j+k)=v>>(k*8);
    };
    w(4,0x0c0330db); w(8,1); w(12,(9<<16)|512);
    const char *names[]={"gfx.lvl","cx.lvl","mx.lvl","gmxc.lvl","gbx.lvl","SH0","MC0","ACV","CN0"};
    static const std::vector<unsigned> rails[5]={
        {0,48,56,64,128,224,256,320,384,416,0,0}, // gfx.lvl
        {0,56,64,128,192,256,0,0},              // cx.lvl
        {0,56,64,128,192,224},                  // mx.lvl
        {0,64,128,256},                         // gmxc.lvl
        {0,128,256}};                           // gbx.lvl
    for (unsigned j=0;j<9;j++) {
        unsigned r=144+j*24, a=144+512+32*j;
        memcpy(data.data()+r,names[j],strlen(names[j]));
        w(r+16,0x40000+4*j);
        if (j<5 && full) {
            w(r+20,unsigned(2*rails[j].size())|(32*j<<16));
            for (unsigned k=0;k<rails[j].size();k++) {data.at(a+2*k)=rails[j][k];data.at(a+2*k+1)=rails[j][k]>>8;}
        } else {
            w(r+20,8|(32*j<<16));
            if (j<5) {w(a,56<<16);w(a+4,64|(128<<16));}
            else {w(a,1000000);w(a+4,4|(j<<16));}
        }
    }
    return data;
}
// rc21. The table of operating points and the bandwidth table, against values
// worked out by hand from Linux's rules (a6xx_gmu.c at a79543c).
static void votesCheck() {
    {   // Three corners: three rows, the first as rc20 sent it.
        Votes v; auto d=database();
        assert(v.make(d.data(),d.size()) && v.phase==5 && v.levels==3 && v.perfWords==25);
        auto dep=[](unsigned mx,unsigned bx) {return ((0x0fffc0ffu|(mx<<8))&~(63u<<20))|(bx<<20);};
        const unsigned want[25]={0,0,1,4,3, 0,~0u,0, 0x380101,dep(1,1),310000, 0x400202,dep(2,2),410000,
            0x800303,dep(3,3),572000, 3,2,0,0,0x400202,575000,0x800303,700000};
        for (unsigned i=1;i<25;i++) assert(v.perf[i]==want[i]);
        assert(v.perf[3]==4 && v.perf[4]==3 && v.perf[2]==1 && !v.perf[5] && v.perf[6]==~0u && !v.perf[7]);
        assert(v.bwOf[1]==1 && v.bwOf[2]==2 && v.bwOf[3]==3 && v.bw[1]==4 && v.cx==0x400202 && v.start()==3);
        // 1000000 per unit, width 4: SH0 over 16, MC0 over 4; ACV has no vote below 16500000 kB/s.
        constexpr unsigned commit=1u<<30, valid=1u<<29;
        const unsigned kb[]={0,2136719,6074219,12449219};
        for (unsigned r=1;r<4;r++) {
            const unsigned sh=unsigned(uint64_t(kb[r])*4/16*1000/1000000), mc=unsigned(uint64_t(kb[r])*4/4*1000/1000000);
            assert((v.bw[32+8*r]&0x3fff)==sh && (v.bw[32+8*r]>>14&0x3fff)==sh && (v.bw[32+8*r]&valid));
            assert((v.bw[33+8*r]&0x3fff)==mc && (v.bw[33+8*r]>>14&0x3fff)==mc && v.bw[34+8*r]==(commit|valid));
        }
        assert(!v.bw[32+8*4] && !v.bw[33+8*4] && !v.bw[34+8*4] && v.bw[34]==commit);
    }
    {   // Rails as on a device.
        Votes v; auto d=database(true);
        assert(v.make(d.data(),d.size()) && v.phase==5 && v.levels==9 && v.perfWords==47 && v.perf[3]==10);
        // GX: 56 is corner 2, 64 is 3, 128 is 4, 192 has none of its own and takes 224 (5), 224 is 5, 256 is 6.
        // GMxC follows the GX corner: 64 for 56 and 64 (1), 128 (2), 256 for 224 and 256 (3).
        const unsigned gx[]={0,0x380102,0x400103,0x800204,0xe00305,0xe00305,0x1000306,0x1400307,0x1800308,0x1a00309};
        // MX by the level asked for: 56 (1), 64 (2), 128 (3), 192 (4), 224 (5), and 256 is past its end (5).
        // GBX follows the GX corner: 128 for up to 128 (1), 256 above (2).
        const unsigned mx[]={0,1,2,3,4,5,5,5,5,5}, bx[]={0,1,1,1,2,2,2,2,2,2}, khz[]={0,310000,410000,572000,760000,820000,915000,1070000,1185000,1350000};
        for (unsigned i=1;i<=9;i++) {
            assert(v.gx[i]==gx[i] && v.perf[5+3*i]==gx[i] && v.perf[7+3*i]==khz[i]);
            assert(v.dep[i]==(((0x0fffc0ffu|(mx[i]<<8))&~(63u<<20))|(bx[i]<<20)) && v.perf[6+3*i]==v.dep[i]);
        }
        // CX at 64 is its corner 2, and MX follows at 64 (2).
        assert(v.cx==0x400202 && v.perf[35]==5 && v.perf[36]==2 && !v.perf[37] && !v.perf[38] && v.perf[39]==0x400202 && v.perf[40]==575000);
        // 27.3-0.0.23: and at the GMU's other three rates 128, 192 and 256, where MX ends at 224 (5).
        const unsigned more[]={0x800303,700000,0xc00404,725000,0x1000505,750000};
        for (unsigned i=0;i<6;i++) assert(v.perf[41+i]==more[i]);
        const unsigned row[]={0,1,2,3,3,4,4,4,4,5};
        for (unsigned i=1;i<=9;i++) assert(v.bwOf[i]==row[i]);
        // The vote at start is for the third row, 572 MHz, however many the table has; with fewer, the last.
        assert(v.start()==3 && Votes::points[v.start()-1].khz==572000 && v.bwOf[v.start()]==3);
        // 27.3-0.0.3: a setting of the adaptive clock for each row from 572 MHz up, counted with the off row.
        unsigned acd[Votes::adaptiveWords];
        assert(v.adaptive(acd)==7 && !acd[0] && acd[1]==1 && acd[2]==0x3f8 && acd[3]==1 && acd[4]==7 &&
               acd[5]==0xe02d5ffd && acd[6]==0xc0285ffd && acd[7]==0xa82e5ffd && acd[8]==0x882d5ffd &&
               acd[9]==0x882b5ffd && acd[10]==0x882a5ffd && acd[11]==0x882a5ffd && !acd[12] && !acd[36]);
        v.levels=2; assert(v.start()==2);
        constexpr unsigned commit=1u<<30, valid=1u<<29;
        assert(v.bw[1]==6 && v.bw[34+8*3]==(commit|valid) && v.bw[34+8*4]==(commit|valid|4) && v.bw[34+8*5]==(commit|valid|4) && !v.bw[34+8*6]);
        assert((v.bw[32+8*5]&0x3fff)==4649);
        assert((v.bw[33+8*4]&0x3fff)==0x3fff && (v.bw[32+8*4]&0x3fff)==4125);
    }
}

enum Fault {Good,
            // Before the GMU runs.
            FileExists,NoMemory,BadPage,WrongDb,WrongLevel,NoClock,CbOff,CxoOff,CxoMissing,RsOff,NoLock,WrongPll,LostClock,
            Busy,PendingHfi,NoPlatform,WrongGeometry,AlreadyMapped,ExtendedId,StaleBank,UnknownStream,SmmuSync,PreexistingFault,WrongMmu,
            LostLog,WrongTcm,WrongVersion,TableLost,PageChanged,ArmLost,
            // The GMU and its messages.
            NoInit,FirmwareFault,Permission,AddressHigh,AddressUnstable,BothFaults,BadFsr,HfiInitStall,
            HfiTimeout,BadAck,GmuError,WrongClass,WrongId,StaleSequence,ShortReply,TruncatedReply,OversizedReply,BadRxIndex,QueueError,
            Watchdog,ReplyLogLost,QueueFault,NoGx,GxStall,
            // The CP, before and after its start.
            Occupied,PendingInterrupt,MaskedIrq,UnknownMode,ProtectedRange,ProtectedControl,ReservedRing,BusStall,ApertureBusy,ApertureLost,
            CacheLost,ModeDenied,ModeFault,LostLimit,LimitAndFault,
            // The way back.
            CpStuck,StopFail,SlumberFailed,SlumberFault,RestoreLost,
            StaleHalt,ClientTimeout,ArbTimeout,ClearTimeout,CounterHeld,IdleStuck,BusyAfterSleep,GxOn,InvalidGx,TransientOff,MaskLost,ControlLost,
            RouteLost,SyncLost,ReleaseLost,ClockUndoLost,DrainLogLost,
            GxTimeout,GxReadFault,GxReqHeld,GxAckHeld,GxClearFault,GxBusy,CxNoLatch,CxTaken,Reacquired,LatePartial,PostFault,Last};
enum ClockMode {Echo,SurfaceR1,NoCOn,ExistingPll,SurfaceR2,SurfaceR4,AlreadyNormal,SlowStop,Ifpc,AckAfterDrop,RearmAck,Primed,IdleHigh,Modes};
namespace turnip {static void ended();static unsigned halts, dead, guilty;}         // DEAD: the core does not start the CP; GUILTY: how often a program was blamed
namespace turnip {static bool restsTold, ringsKnow;}       // RINGSKNOW: jobs say where their ring's record is (rests); the GMU has agreed, since it was started, to switch the GPU off by itself
namespace turnip {static bool calls_;}          // a job has called for the clock: that comes before everything else (round)
namespace turnip {static unsigned dozing;}      // 1: doze() has said yes; 2: the GMU has been told to sleep; until the GPU is back
struct Pool {
    static constexpr uint64_t base=0x910000000ull;
    Words data;
    Fault fault;
    bool released=false, allocated=false;
    bool allocate(unsigned n) {
        if (fault==NoMemory) return false;
        data.assign(n/4,0); allocated=true; released=false; return true;
    }
    bool release() {
        assert(!released);
        released=fault!=ReleaseLost;
        return released;
    }
    void *ptr(unsigned off) {return &data.at(off/4);}
    uint64_t phys(unsigned off) {return fault==BadPage && off==0x2000 ? 1 : base+off;}
    unsigned leaf(unsigned bank,unsigned va) {
        unsigned at=bank*page;
        for (auto shift:{30,21}) {
            uint64_t desc=0;
            memcpy(&desc,ptr(at+((va>>shift)&511)*8),8);
            assert((desc&3)==3);
            at=(desc&~0xfffull)-base;
        }
        return at+((va>>12)&511)*8;
    }
    uint64_t pte(unsigned bank,unsigned va) {
        unsigned at=bank*page;
        uint64_t desc=0;
        for (auto shift:{30,21}) {
            memcpy(&desc,ptr(at+((va>>shift)&511)*8),8);
            if (!desc) return 0; // an entire guard table may be absent
            assert((desc&3)==3);
            at=(desc&~0xfffull)-base;
        }
        memcpy(&desc,ptr(at+((va>>12)&511)*8),8);
        return desc;
    }
    unsigned *translate(unsigned bank,unsigned va) {
        uint64_t desc=pte(bank,va);
        assert((desc&3)==3);
        return static_cast<unsigned *>(ptr((desc&~0xfffull)-base+(va%page)));
    }
};

struct Bus {
    static Bus *here;               // the one that the route runs on
    Pool &pool;
    Fault fault;
    std::map<unsigned,unsigned> clocks,regs,mm;
    unsigned us=0, stages=0, requests=0, writes=0, last=0, gates=0, arms=0;
    unsigned traps=0, farReads=0, replies=0;
    unsigned transitions=0, samples=0;
    unsigned drops=0, drains=0, halts=0, gbifStep=0, gxWrites=0, gxDelay=0, cycles=0, offReads=0, pending=0;
    ClockMode mode;
    Bus(Pool &p,Fault f=Good,ClockMode m=Echo):pool(p),fault(f),mode(m) {here=this;
        mm[0x20]=0x7c017e19; mm[0x24]=0x40000019; mm[0x28]=0x5522;
        regs[0x9e000/4+0x87]=7;
        if (f==ApertureBusy) regs[0x81c]=0x2000;
        if (f==AlreadyMapped) mm[0x20000]=1;
        if (f==ExtendedId) mm[0]=8;
        if (f==StaleBank) { mm[0x800]=0x80000009; mm[0xc00]=1; }
        if (f==UnknownStream) mm[0x800]=0x80010004; // wildcard covering 5
        if (f==SmmuSync) mm[0x207f4]=1;
        if (f==Busy) regs[0x1f81c]=0x100;
        if (f==Occupied) regs[0x807]=0x88;
        if (f==PendingInterrupt) regs[0x6a]=1u<<23;
        if (f==MaskedIrq) regs[0x62]=1;
        regs[0xf400]=mode==AlreadyNormal ? 0:1;
        if (f==UnknownMode) regs[0xf400]=~0u;
        if (f==WrongGeometry) regs[0x9e000/4+0x87]=3;
        if (f==ReservedRing) regs[0x800]=0x1000;
        if (f==ProtectedRange) regs[0xf802]=1;
        if (f==ProtectedControl) regs[0xf803]=1;
        clocks[0x9080]=1;
        if (mode==SurfaceR1) {clocks[0x9080]=0xfa22f800;clocks[0x9008]=0x08000000;}
        if (mode==SurfaceR2 || mode==SurfaceR4) {
            mm[0]=0x2b0406;mm[0x20]=0x7c017e19;mm[0x24]=0x40000019;mm[0x28]=0x5522;
            mm[0x20058]=mm[0x21058]=0x400;
            clocks[0x9080]=0xfa22f800;clocks[0x9008]=0x08000000;
        }
        if (fault==PreexistingFault) mm[0x21058]=0x408;
        if (mode==NoCOn) clocks[0x9008]=0xa0000000;
        if (mode==ExistingPll || f==WrongPll) {
            clocks[0]=0x80000005;clocks[0x10]=f==WrongPll?61:59;
            clocks[0x14]=0xe555;clocks[0x18]=0x40f;
        }
        if (f==CxoMissing) clocks[0x9008]=~0u;
        if (f==PendingHfi) regs[0x1f984]=1;
        if (f==GxStall) regs[0x1f7e8]=3;
        if (f==CounterHeld || mode==SlowStop) regs[0x1fc10]=1;
        if (mode==SurfaceR4) regs[0x12]=1; // measured CX master activity on r5
        if (f==WrongMmu) mm[0x20]^=0x10000;
        for (unsigned i=0;i<4;i++) regs[0x3c03+i]=0x12300+i;
        regs[0x1a009]=0x8000;
    }
    // The recovery (GpuTrial.h, turnipRevive). REVIVE: 1 all goes well, 2 the bus does not answer, 3 the GMU does not stay in its reset, 4 the
    // graphics part keeps its power, 5 the power sequencer does not go to sleep, 6 it does not wake, 7 the GMU does not come up again, 8 the
    // graphics part had no power when the GMU failed.
    unsigned revive=0, revivals=0, anew=0;
    bool dark=false, down=false;
    std::vector<unsigned> order;                        // the writes of the way down, a word and its value
    // What only answers while the graphics part has its power: all but the bus, the power sequencer, its switch, the GMU and the chip's fuses.
    static bool graphics(unsigned dw) {return dw<0x14000 && !(dw>=0x3c00 && dw<=0x3c46);}
    template<class T> bool recordRevival(const T &t) {
        assert(t.revival.trouble.by==(t.revival.why==turnip::RingFailed ? 4u:0u));
        // Each try of a start says so. FAILFOR: so many of them fail in the way of REVIVE, or in the core with DEADCORE, then it is as it should be.
        const bool good=t.revival.step==Trial<Bus,Pool>::Revival::Done;
        assert(t.revival.tries>=1 && t.revival.tries<=t.starts);
        if (t.revival.tries==1) {
            if (t.revival.why==Trial<Bus,Pool>::Revival::Switch) ++turns;
            else ++revivals;
            first.why=t.revival.why;first.step=t.revival.step;first.powered=t.revival.powered;first.late=t.revival.late;
        }
        // What the cores were busy with they are busy with as long as nobody takes it away.
        if (good) ++cameBack;else {++failed;if (t.revival.why==turnip::Overdue && !dark) regs[0x12]=1u<<22|1;if (failFor && !--failFor) {revive=1;turnip::dead=0;}}
        down=false;
        assert(t.revivals==revivals && t.revival.why);
        return !logFull;
    }
    // The GPU that switches itself off (GpuOff.h), with the gate as the device has it (GpuDriver.h, rd and wr). OFFTEST: what the GMU says to its message: 1 yes, 2 no, 3 nothing. DEAF: it does not
    // answer a request for power. LOSES: a register that is not as it was when the power comes back.
    OffGate guard;
    unsigned comes=0;       // a job comes in the middle of a comparison, so often
    unsigned offTest=1, offTicks=0, offWished=0, offAnswer=0, turns=0, offs=0, loses=0, most=40, offAcks=0;
    bool deaf=false, offAsked=false;
    std::vector<std::pair<char,unsigned>> notes;
    unsigned offWish(unsigned) const {return offWished;}
    // BYSELF: nobody has asked for it by hand. JUDGED: how often a rehearsal had a result. FACTS: how often the GMU's surroundings were noted, behind the first start, before another and behind it.
    bool bySelf=false, offEver=false;
    unsigned judged=0, facts[3]={}, idles=0, retold=0;
    void offFacts(unsigned when,const unsigned (&)[10],unsigned) {assert(when<3);++facts[when];}
    unsigned badNights=0;
    void offNight(const OffState &s,bool,unsigned,unsigned) {assert(s.napWhy);++badNights;}
    void offIdle(const OffState &s,bool anew) {assert(s.effect.said==OffEffect::None && s.again<=3);++idles;retold+=anew;}
    bool offBySelf() const {return bySelf;}
    void offJudged(const OffState &s) {assert(s.self==OffState::Clean || s.self==OffState::Unclean);++judged;}
    static unsigned offNap() {return 0;}
    bool darks=true;
    bool offDarks() const {return darks;}
    bool steadies=true;
    bool offSteadies() const {return steadies;}
    // A '.' takes back what there is to take back (GpuDriver.h).
    unsigned offNote(char mark,unsigned us) {
        assert(mark!='?' || !dark);
        if (mark=='.' && (notes.empty() || notes.back().first!='?')) return 0;
        notes.push_back({mark=='.' ? '+':mark,us});
        return mark=='?' ? offAnswer:0;
    }
    OffState told{};
    std::vector<std::array<unsigned,3>> said;           // what the journal has of registers that differed
    template<class T> void offUnlike(const T &t) {for (unsigned i=0;i<t.offCount;i++) if (t.offDiffers(i)) said.push_back({t.offAt[i],t.offKept[i],t.offIs[i]});}
    // ZERO: somebody has written 0 by hand.
    bool zero=false;
    unsigned reopened=0;
    std::vector<std::array<unsigned,2>> own;
    bool offAnew() {const bool was=zero;zero=false;return was;}
    void offReopened(const OffState &s) {assert(s.state==OffState::Ended && !s.us && guard.on==OffGate::Open);++reopened;}
    void offOwn(unsigned at,unsigned bits,unsigned) {assert(guard.on==OffGate::Rehearsed && !dark);own.push_back({at,bits});}
    void offSay(const OffState &s) {told=s;if (mute) assert(s.naps && s.us==(offWished ? offWished:s.us) && s.us>=OffState::slumber);}
    // The GMU, after a while without work. It does not if somebody holds the power.
    // LAME: so many starts of the GMU, from the first one that it is told in, behind which it does it only once in a hundred times, as on 27.3-1.1.19.
    unsigned lame=0, tries_=0;
    bool collapse() {
        if (lame && offTicks && ++tries_%100) return false;
        if (!offTicks || dark || held || regs[0x1f7e4] || regs[0x1f7e5]) return false;
        assert(turnip::ringsKnow);              // or the next job's end goes to a record that nobody has named
        dark=true;regs[0x1f7e8]=regs[0x1f7e9]=3;regs[0x23b10]=1;++offs;
        return true;
    }
    bool held=false;
    // The machine sleeps before the FREEZE-th access to a register from here on: every processor stands still where it is, and only the GPU's firmware goes on. It takes the power if nobody holds it. The display
    // goes dark for it and comes back. By the kernel's clock no time has passed; JUMPS: as if it had.
    unsigned touches=0, freeze=0, slept=0, jumps=0;
    bool relights=false, sleptMute=false;
    void touch() {
        if (!offTicks) return;
        if (++touches!=freeze) return;
        slept=1+(dark || collapse());sleptMute=mute;
        if (!resting()) {dim=relights=true;}
        us+=jumps;
    }
    // The whole GPU goes down for a dark display (GpuTrial.h, nap): first as at the end, until the GMU has answered that it sleeps, and then as in a recovery.
    bool dim=false, mute=false, lazy=false, once=false;
    unsigned nights=0;
    // STALE: the bus's answer of an earlier halt is still there, and never goes. KEEPS: something else holds GX, and the GMU cannot take it. NIGHTFREEZE: the machine sleeps before that access on the way down.
    bool stale=false, keeps=false;
    unsigned droppedAt=0, nightFreeze=0;
    void rest() {if (gentle() && offTicks && drops && !dark && !keeps && us-droppedAt>=300) collapse();}
    // Once it has been let go nobody comes to GX again, nor to the power sequencer unless the GMU is to be started anew.
    bool gone(unsigned dw) const {return drops && dw<(turnip::dozing==2 ? 0x14000u:0x1b400u) && !(dw>=0x3c00 && dw<=0x3c46);}
    void comeIn();
    bool gentle() const {return turnip::dozing==1;}
    bool resting() const {return dim;}
    void silent(bool on) {assert(mute!=on);mute=on;if (on) {++nights;if (nightFreeze) freeze=touches+nightFreeze;}else {down=false;turnip::dozing=0;if (once) {once=false;revive=1;}}}
    void light() {
        if (dark && loses) regs[loses]=0x10;
        dark=false;regs[0x1f7e8]=regs[0x1f7e9]=regs[0x23b10]=0;
    }
    void turnipAnew() {++anew;assert(requests==5 && turnip::halts==1);}
    bool recovers(unsigned dw,unsigned v) {
        if (!turnip::halts || down || gentle()) return false;
        order.push_back(dw);order.push_back(v);
        if (dw==0x815) {assert(v==3);regs[dw]=1;}               // as on the Surface: it never reads 3
        else if (dw==0xa && revive!=2) regs[0xb]=v;
        else if (dw==0x3c45) {
            if (revive!=2) regs[0x3c46]=v;
            if (!v && revive==5) down=true;                 // not asleep, so it is not woken either
        }
        else if (dw==0x1f800) {
            assert(v==1);
            if (dark) powerless();                          // GX was off already: nothing takes its power, and the GMU begins anew all the same
            if (revive!=3) {regs[dw]=1;regs[0x1f992]|=1u<<31;regs[0x23b05]|=8;}     // it is cut short, and says so once more
        }
        else if (dw==0x1a009) {
            assert(regs[0x1f800]==1 && v==0x8001);          // the switch's other bits stay
            if (revive!=4) powerless();
        } else if (dw==0x23b07) {
            assert(v<3 && regs[0x1f800]==1);
            if (v==1) {regs[0x23b08]=0;regs[0x14004]=revive==5 ? 0:1u<<16;}
            if (v==2) {assert(dark && regs[0x14004]);if (revive!=6) regs[0x23b08]=2;}
            // From here on it is a start like the first.
            if (!v && regs[0x23b08]) down=true;
        } else if (dw==0x1f991) regs[0x1f992]&=~v;
        else if (dw==0x23b04) regs[0x23b05]&=~v;
        else regs[dw]=v;
        return true;
    }
    // What the graphics part held is gone; a new life of the GMU begins.
    void powerless() {
        dark=true;
        for (auto &r:regs) if (graphics(r.first)) r.second=0;
        regs[0xf400]=1;regs[0x1f7e8]=3;regs[0x1a00a]=1u<<15;regs[0x1f7e9]=0;
        arms=requests=replies=transitions=samples=acdSeen=0;
        if (turnip::dozing) drops=halts=gbifStep=gxWrites=gxDelay=cycles=offReads=pending=0;
        early.clear();gating.clear();
        preparing=true;
        offTicks=offAcks=0;turnip::restsTold=false;held=deaf=false;regs[0x23b10]=0;
    }
    unsigned polls=0;
    void delay(unsigned n) {us+=n;polls+=n;assert(polls<900000);}
    unsigned ticks() {return us;}
    uint64_t wall=0;
    uint64_t seconds() {return wall;}
    unsigned level() {return fault==WrongLevel ? 1:2;}
    void clean(void *,unsigned) {}
    void invalidate(void *,unsigned) {}
    // The part of turnipRun(). TEST: 1 the system ends it, 2 the rings fail, 3 a program's page fault and registers that read nothing,
    // 4 the start of the core fails.
    unsigned test=1, step=0, records=0, pauses=0;
    bool preparing=false;
    uint64_t wide=0;
    std::vector<unsigned> early;            // the registers written before the CP starts, in the order they came, the pipe above them
    std::vector<std::pair<unsigned,unsigned>> gating;
    void mmuWide(unsigned reg,uint64_t value) {assert(reg==0x20620);wide=value;}
    void *service() {return this;}
    static uint64_t memoryBytes() {return 32ull<<30;}
    bool leaving() {return pauses>=(test==2 ? ~0u:most);}
    // The display's part (turnipShow): its thread between two rounds.
    Broker bridge{};
    bool screen=false, isLit=false;
    unsigned shows=0;
    std::function<void()> display;
    bool inside=false;
    unsigned waits=0, busyFor=3;
    Broker *liveBroker() {return screen ? &bridge:nullptr;}
    bool lit(Broker &b) {assert(&b==&bridge);return isLit;}
    template<class T> void recordShow(const T &) {shows++;}
    void pauseLayer() {assert(false);}      // nobody holds the lease between two rounds here
    void pause(unsigned ms) {
        assert(ms==1 || ms==4 || (ms==20 && !turnip::pending()));     // 27.3-0.9.18: seldom only with nothing under way
        // The display's thread waits for a copy (otherDrain), which ends meanwhile.
        if (inside) {us+=ms*1000;if (++waits==busyFor) turnip::ended();return;}
        pauses++;
        if (display) {inside=true;display();inside=false;}
        us+=ms*1000;
        if (test==3 && pauses==5) inject(0,0x402,0x7123456000ull,0x11);
    }
    static bool together() {return true;}
    template<class T> bool recordTurnip(const T &t,unsigned which,uint64_t) {
        if (mute) return true;
        assert(t.route && (t.stage==Engine || t.revivals || turns) && !pool.released);
        if (which==turnip::Tables) preparing=true;
        records++;step=which;
        return !logFull;
    }
    struct {unsigned why=0,step=0,powered=0,late=0;} first;      // of the last revival's first try
    unsigned failFor=0, failed=0, cameBack=0, rested=0;
    // Between two tries nothing may be at work: GX without power and the GMU in reset, unless one of them does not do as it is told.
    void restDark(unsigned ms) {assert(ms && turnip::halts && ((dark && regs[0x1f800]==1) || revive==3 || revive==4));us+=ms*1000;rested+=ms;}
    bool isLater=false;
    bool later() const {return isLater;}
    // The journal takes nothing any more: its file is full, or the disk refuses (diagnostics/Journal.h, kept).
    bool logFull=false;
    // The governor's place (GpuDriver.h, turnipTune; its own test is clock.cpp). VOTE: a row it asks for once.
    unsigned tunes=0, voted=~0u, vote=0;
    int cooled=-1;
    void turnipNote() {}
    template<class T> void turnipTune(T &t) {
        assert(turnip::running() && cooled<0 && !pool.released);
        ++tunes;
        turnip::calls_=false;
        if (!vote) return;
        const unsigned kept=t.acks;
        voting=true;
        // A program's page fault at that very moment is no reason to give up the vote, or the GPU.
        if (vote==2) inject(0,0x402,0x7123457000ull,0x11);
        voted=t.otherVote(vote);
        assert(t.acks==kept && votesSeen==unsigned(vote==2));
        voting=false;vote=0;
    }
    template<class T> void turnipCool(T &,bool lost) {assert(cooled<0 && turnip::running()!=lost && !pool.released);cooled=lost;}
    void turnipLine(const char *) {}
    bool lineOn(void (*)(void *),void *) {assert(false);return false;}      // only the core asks for it
    void lineOff() {assert(false);}
    unsigned heard=0;
    void turnipHeard() {++heard;}
    void turnipFar(unsigned,bool=false) {}
    bool checkpoint(const Trial<Bus,Pool> &t) {
        if (mute) return true;
        stages++;last=t.stage;
        if (t.stage==Firmware && fault==PageChanged) pool.data.at(pool.leaf(1,code)/4)|=64;
        return fault!=FileExists && !(fault==LostLog && t.stage==Firmware) && !logFull;
    }
    bool trap(unsigned stage,unsigned bank,const FaultRecord &f) {
        assert(stage>=Mapping && stage<=Engine && bank<2 && f.error());
        assert(!pool.released && (mm[0x20000+bank*page]&1));
        assert(regs[0x1f800]==0);
        assert(turnip::running() || !(traps&(1<<bank)));
        traps|=1<<bank;
        return !logFull;
    }
    bool recordCp(const Trial<Bus,Pool> &t,unsigned event) {
        ++samples;
        assert(!pool.released && (t.ready || t.revivals || turns) && t.acks==5+t.acdAcks+offAcks && t.el==2 && event==(samples==1 ? Entry:StopCp));
        return !logFull;
    }
    std::vector<DrainState> nightDrains;
    bool recordDrain(const Trial<Bus,Pool> &t,unsigned event) {
        // Of a rest in the dark that did not go down in order, when the disk may be written again.
        if (event==8) {assert(!mute && t.drain.why && t.drain.path==3);nightDrains.push_back(t.drain);return !logFull;}
        assert(event==++drains);
        if (event<5) assert(!pool.released);
        if (event==1 && (mode==RearmAck || mode==IdleHigh || fault>=Reacquired)) regs[0x3c46]=3;
        if (event==1 && fault==GxBusy) regs[0xa]=1;
        if (event==1 && fault==CxTaken) regs[0x3c45]=1;
        if (t.engine && t.ready) {
            assert(drops==unsigned(event>=2 && !deaf));
            if (event>=2) {
                assert(regs[0x3c45]==unsigned(fault==CxTaken || (fault==Reacquired && event>=3)));
                assert(regs[0xa]==unsigned(fault==GxBusy || fault==GxReqHeld));
                if (t.drain.beforeDrop) assert(!regs[0xb] && gxWrites==2 && t.drain.cxLatch==3);
            }
            if (pool.released) assert(t.cpStopped && t.drain.stable==2 && t.halted && t.slumber);
        }
        return fault!=DrainLogLost || event!=3;
    }
    bool arm(const Trial<Bus,Pool> &t) {
        if (mute) ++arms;
        if (mute) return true;
        assert(t.stage==Firmware && t.version==0x50020026 && t.power.on==0xfff);
        assert(regs[0x1f800]==1 && regs[0x1f985]==hfi && regs[0x1f984]==1);
        for (unsigned i=0;i<4;i++) assert(regs[0x3c03+i]==0x71e20);
        ++arms;
        return fault!=ArmLost;
    }
    bool recordReply(const Trial<Bus,Pool> &t,unsigned id) {
        if (mute) {replies+=id!=11 && id!=7;return true;}
        constexpr unsigned order[]={15,3,14,10,30,33};
        if (id==11 && offAsked) {
            offAsked=false;
            assert(replies==2 && !pool.released && t.q.reason==(offTest==3 ? 9u:offTest==2 ? 7u:0u));
            return true;
        }
        if (id==11 || id==7) {
            assert(acdTest && replies==2 && !pool.released && (id==7)==(acdSeen>1));
            assert(t.q.reason==(acdTest==4 && id==7 ? 9u:(acdTest==2 && id==11) || (acdTest==3 && id==7) ? 7u:0u));
            return true;
        }
        assert(replies<6 && order[replies++]==id && !pool.released);
        const auto &q=t.q;
        assert(q.captured<=Queue::maxReply);
        if (q.captured) assert(q.reply[0]==q.ack);
        if (!q.reason) {
            assert(q.captured>=3 && q.reply[1]==t.request && !q.reply[2]);
            if (mode==SurfaceR2 && id==15) {
                // r3 recorded the request, outer header and queue indices.
                // The inner header and result in this fixture are synthetic.
                // rc21: the table has a row for each corner of the fixture's rails; since 27.3-0.0.23 two of CX, 25 words.
                assert(t.request==0x10190f && q.ack==0x1030f);
                assert(t.txRead==28 && t.txWrite==28 && !t.rxRead && t.rxWrite==4);
            }
            if (id==30 && mode==SurfaceR2)
                assert(q.captured==19 && q.reply[3]==0 && q.reply[18]==0xfedcba98);
        }
        return fault!=ReplyLogLost && !logFull;
    }
    bool readVotes(Votes &v) {
        auto data=database();
        if (fault==WrongDb) data[4]=1;
        return v.make(data.data(),data.size());
    }
    bool open() {return true;}
    void close() {}
    bool initPlatform() {return fault!=NoPlatform;}
    unsigned clk(unsigned reg) {
        if ((reg==0x9008 && fault==CxoOff) || (reg==0x9004 && fault==RsOff) ||
            (reg==0x93a4 && fault==CbOff) || (reg==0x90d4 && fault==LostClock))
            return clocks[reg]|0x80000000;
        return clocks[reg];
    }
    void clk(unsigned reg,unsigned value) {
        writes++;
        if (fault==ClockUndoLost && reg==0x90d4 && !value) return;
        if ((value&1) && (reg==0x93a4 || reg==0x9008 || reg==0x9004)) {
            const unsigned expected[]={0x93a4,0x9008,0x9004};
            assert(gates<3 && reg==expected[gates++]);
        }
        if (reg==0x9008 && (mode==SurfaceR1 || mode==SurfaceR2 || mode==SurfaceR4)) value=0x08000000;
        if (reg==0x9008 && mode==NoCOn) value=0xa0000000;
        if (mode==ExistingPll) assert(reg>=0x30);
        if (reg==0x9080 && !value && fault!=NoClock) value=0x80000000;
        if (reg==0x9318 || reg==0x93f0) value=0;
        if (reg==4 && value==1 && fault!=NoLock) clocks[0]|=0x80000000;
        clocks[reg]=value;
    }
    unsigned mmu(unsigned reg) {assert(reg<0x40000);return mm[reg];}
    uint64_t mmuFar(unsigned reg) {
        assert((reg==0x20060 || reg==0x21060) && (mm[reg-8]&0x1fe));
        ++farReads;
        uint64_t v=(uint64_t(mm[reg+4])<<32)|mm[reg];
        return fault==AddressUnstable ? v+farReads:v;
    }
    void inject(unsigned bank,unsigned fsr,uint64_t va,unsigned syn) {
        unsigned cb=0x20000+bank*page;
        // Only the first is recorded until it is cleared. Another sets one bit.
        if (mm[cb+0x58]&0x1fe) {mm[cb+0x58]|=1u<<31;return;}
        mm[cb+0x58]=fsr; mm[cb+0x60]=unsigned(va); mm[cb+0x64]=unsigned(va>>32);
        mm[cb+0x68]=syn; mm[0x1400+4*bank]=bank ? 5:1;
    }
    void mmu(unsigned reg,unsigned value) {
        assert(reg<0x40000);writes++;
        if (reg==0x20610 || reg==0x21610) assert(value==1+(reg-0x20610)/page);
        if (fault==RestoreLost && reg==0x20038 && !value) return;
        if (fault==RouteLost && reg==0x804 && !value) return;
        if (reg==0x20058 || reg==0x21058) {mm[reg]&=~(value&0xc00001fe);return;}
        if (fault==SyncLost && reg==0x21000 && !value && drops) mm[0x217f4]=1;
        mm[reg]=value;
    }
    unsigned rd(unsigned dw) {
        // The Surface's RB_CMP_NC_MODE_CNTL reads back without bit 17. In test 3 the shader core's registers read nothing at all
        // before the CP runs, which the Surface has not been asked.
        touch();
        if (!guard.may(dw,false)) return ~0u;
        if (dw==0x1f7e9) rest();
        if (dw==0xe11 && comes && guard.on==OffGate::Guarded) {--comes;comeIn();return regs[dw]^2;}
        assert(!dark || !graphics(dw));
        if (dw>=0x1434a && dw<0x14a00) return 1;            // the votes have gone out
        if (dw==0x8f00) return regs[dw]&~0x20000u;
        if (test==3 && preparing && dw>=0xae00 && dw<0xb700 && dw!=0xae10 && dw!=0xae11) return 0;
        assert(!gone(dw));
        if (dw==0x8b3 || dw==0x8b7 || dw==0x8bb || dw==0x8e09)
            if (regs[0x81c]!=0x1000) return 0xdeafbead;
        if (dw==0xb && (drains || gentle())) {
            if (fault==GxReadFault || (fault==GxClearFault && gxWrites==2)) return ~0u;
            if (gxDelay && !--gxDelay) regs[dw]=regs[0xa];
        }
        if (dw==0x3c46 && pending && !--pending) regs[dw]=regs[0x3c45];
        if (requests==6 && dw==0x1f7e8) {
            ++offReads;
            if (fault==TransientOff && offReads>1) return 0;
            if (mode==SlowStop && offReads<7) return 0;
        }
        if (dw==0x1f800 && requests==6 && mode==SlowStop && pending && --pending) return 0;
        return regs[dw];
    }
    void wr(unsigned dw,unsigned v) {
        assert(dw<0x90000/4);
        touch();
        if (!guard.may(dw,true)) return;
        guard.wrote(dw,v);
        if (dw==0x1f994 && v==1u<<30 && !guard.on) {held=true;if (gentle() && drops) {turnip::dozing=0;drops=0;}}
        if (guard.on==OffGate::Guarded) {
            // A write behind the fence wakes it and is lost.
            if (dark && OffGate::fenced(dw)) {light();return;}
            if (dw==0x1f994 && v==1u<<31) {assert(held);held=false;return;}
            if (dw==0x1f994 && v==1u<<30) {
                assert(!held && !(regs[0x1f992]>>31));
                held=true;
                if (!deaf) {light();regs[0x1f992]|=1u<<31;}
                return;
            }
        }
        assert(!dark || !graphics(dw));
        if (turnip::dozing==2 && !regs[0x1f800]) assert(!gone(dw));
        if (recovers(dw,v)) return;
        if (dw==0x81c) {
            assert(fault!=ApertureBusy && (v==0 || v==0x1000 || v==0x2000));
            if (fault==ApertureLost && v) return;
        }
        if (dw==0x8e09) {
            assert(!regs[0xf400] && !drops && regs[0x81c]==0x1000 && v==0xfc00000 && regs[0x806]==10);
            if (fault==LimitAndFault) {regs[0x1f992]|=1u<<23;return;}
            if (fault==LostLimit) return;
        }
        if (dw==0xf02 && fault==CacheLost) return;
        // Both pipes' own registers, before the CP has started.
        if (dw==0x8702 || dw==0x8600 || dw==0x8f01 || dw==0x8f02)
            assert((regs[0x81c]==0x1000 && !regs[0x807]) || (regs[0x81c]==0x2000 && dw<0x8f00 && !regs[0x815] && !regs[0x807]));
        assert(!gone(dw));
        if (dw==0x1f994 && v==(1u<<31)) {
            assert(!drops++);
            if (gentle()) {held=false;droppedAt=us;if (stale) regs[0x3c46]=3;}
            if (fault==IdleStuck) regs[0x1f7e9]=3;
            if (mode==AckAfterDrop) regs[0x3c46]=3;
            if (mode==RearmAck) regs[0x3c46]=0;
            if (mode==Primed || fault==StaleHalt) regs[0x3c46]=3;
            if (mode==Ifpc) {regs[0x1f7e9]=3;regs[0x1f7e8]=3;}
        }
        if (dw==0xa && (drains || gentle())) {
            assert(!gentle() && !drops && v==unsigned(!gxWrites) && gxWrites<2);
            ++gxWrites;
            if (!v && fault==GxReqHeld) return;
            if (v && mode==RearmAck) regs[0x3c46]=0;
            if (mode==SlowStop) gxDelay=4;
            else if (!((v && fault==GxTimeout) || (!v && fault==GxAckHeld))) regs[0xb]=v;
        }
        if (dw==0x3c45 && (drains || gentle())) {
            if (drops) assert(!regs[0xa] && !regs[0xb] && !gxWrites && !regs[0x1fc10]);
            else assert(regs[0xa] && regs[0xb] && gxWrites==1);
            if (gbifStep==3) {assert((mode==IdleHigh || fault>=Reacquired) && cycles==1);gbifStep=0;}
            assert((!v && (gbifStep==1 || gbifStep==2)) || v==gbifStep+1);
            gbifStep=v ? v:3;
            if (!v) ++cycles;
            if ((fault==CxNoLatch && v) || (gentle() && stale)) return;
            if (mode==SlowStop) pending=8;
            else if (fault!=StaleHalt && !((v==1 && fault==ClientTimeout) || (v==2 && fault==ArbTimeout) ||
                       (!v && fault==ClearTimeout))) regs[0x3c46]=v;
        }
        if (dw==0x815 && v==3) {assert(!drops && !gentle());++halts;}       // for a rest in the dark nobody touches the CP
        if (dw==0x1fc10 && !v && fault==CounterHeld) return;
        if (dw==0x1f800 && v && requests==6 && mode==SlowStop) pending=8;
        if (dw==0x1f993 && !v && fault==MaskLost) return;
        if (dw==0x1f985 && !v && fault==ControlLost) return;
        assert(dw!=0xf802 && dw!=0xf803 && dw!=0xf800 && dw!=0xf801);
        if (dw==0xf400) {
            assert(!v && regs[dw]==1 && regs[0x815]==1 && regs[0x806]==10 && regs[0x807]==10);
            assert(!regs[0xf802] && !regs[0xf803] && !(regs[0x12]&~1u) && !transitions);
            transitions++;
            if (fault==ModeDenied) return;
            if (fault==ModeFault) regs[0x8b5]=2;
        }
        writes++; regs[dw]=v;
        if (preparing) {
            if (dw==0x815 && v==1) preparing=false;
            else early.push_back(regs[0x81c]>>12<<20|dw);
        }
        // The clock gating (GpuTrial.h, turnipGate): once, with every block's settings in place before the transfer, and the override
        // off behind its end. In test 3 the transfer does not end.
        if (dw==0x9a || dw==0x9b || dw==0x9c || dw==0x10b || (dw>=0x23b09 && dw<=0x23b0b)) {
            assert(!regs[0x81c] && !regs[0xf400]);
            gating.push_back({dw,v});
            if (dw==0x9c && v==1 && test!=3) regs[0x9f]=1;
        }
        if (dw==0x1b401 && fault==WrongTcm) regs[dw]^=1;
        if (dw==0x1d3f8 && fault==WrongVersion) regs[dw]^=1;
        if (dw==0x1f985 && v==hfi && fault==TableLost) regs[dw]=0;
        if (dw==0x1f800 && v==0) {
            assert(arms==1 && fault!=ArmLost);
            const auto *queues=pool.translate(1,hfi);
            assert(!queues[16] && !queues[17] && !queues[28] && !queues[29]);       // it finds no message of an earlier life
            assert((pool.pte(1,hfi)&0xfff)==0xe43 && !pool.pte(0,hfi));
            assert((pool.pte(1,dummy)&0xfff)==0xe03 && (pool.pte(1,debug)&0xfff)==0xe03);
            // Replay the r2 syndrome with a synthetic IOVA. r2 did not log FAR.
            if (fault==Permission) pool.data.at(pool.leaf(1,code)/4)|=1u<<6;
            if ((pool.pte(1,code)&0xc0)==0x40 || fault==AddressUnstable || fault==BothFaults) {
                mm[0x20058]=0x400;
                inject(1,0x408,0x4320,0x50063);
                if (fault==BothFaults) inject(0,0x402,0x7123456000ull,0x10);
                return;
            }
            if (fault==BadFsr) {mm[0x21058]=~0u;return;}
            if (fault==AddressHigh) {inject(1,0x402,0x112345678ull,3);return;}
            if (fault!=NoInit && !(revive==7 && revivals+dark)) regs[0x1f81c]=256;
            if (fault==FirmwareFault) regs[0x1f992]=1<<23;
        }
        if (dw==0x1f800 && v==1 && requests && fault==StopFail) regs[dw]=0;
        if (dw==0x815 && v==3 && fault==CpStuck) regs[dw]=1;
        if (dw==0xa && v==0 && !drains && fault==BusStall) regs[dw]=1;
        if (dw==0x1f986 && fault!=HfiInitStall) regs[0x1f980]=v;
        if (dw==0x1f994 && v==1) reply();
        if (dw==0x1f994 && v==(1u<<30) && fault!=NoGx) {
            regs[0x1f992]=1u<<31;
            if (fault==Good) {regs[0x1f7e8]=regs[0x1f7e9]=0;dark=false;} // OOB powers GX back on
        }
        if (dw==0x1f991) regs[0x1f992]&=~v;
        if (dw==0x23b04) regs[0x23b05]&=~v;
        if (dw==0x807) regs[0x806]=v;         // the CP reads what its ring has
    }
    // A vote while the core runs, and the adaptive clock: 1 accepted, 2 refused, 3 its table refused, 4 the table not answered.
    unsigned votesSeen=0, acdTest=0, acdSeen=0;
    bool voting=false;
    void reply() {
        auto *base=pool.translate(1,regs[0x1f985]);
        assert(base[1]==168 && base[4]==3 && base[5]==3);
        auto *send=base+6,*recv=base+18;
        auto *req=pool.translate(1,send[1])+send[10];
        unsigned ids[]={15,3,14,10,30,33};
        if (voting) {
            assert(!dark);          // a new row is told only while GX is on
            // Linux's a6xx_hfi_set_freq().
            assert((*req&0xfffff)==0x41e && *req>>20 && *req>>20<0xfff);
            assert(pool.translate(1,send[1])[(send[10]+2)&1023]==vote);
            ++votesSeen;
            unsigned *page0=pool.translate(1,recv[1]);
            page0[recv[11]]=0x1031e;page0[(recv[11]+1)&1023]=*req;page0[(recv[11]+2)&1023]=0;
            send[10]=send[11];recv[11]=(recv[11]+4)&1023;
            return;
        }
        if ((*req&255)==11 && req[1]==9) {
            // Linux's a6xx_hfi_feature_ctrl_msg for IFPC: behind the tables, before the core starts. 19.2 ticks are a microsecond.
            assert(requests==2 && (*req>>8&255)==4 && req[2]==1 && req[3]==(offWished>=OffState::least ? offWished:300)*192/10);      // behind a rest in the dark also if it is to be held on now
            offAsked=true;
            if (offTest==3) return;
            unsigned *msg=pool.translate(1,recv[1])+recv[11];
            msg[0]=0x1030b;msg[1]=*req;msg[2]=offTest==2;
            send[10]=send[11];recv[11]+=4;
            if (offTest==1) {if (offEver && lame) --lame;offEver=true;offTicks=req[3];offAcks=1;turnip::restsTold=true;}
            return;
        }
        if (acdTest && requests==2 && ((*req&255)==11 || (*req&255)==7)) {
            // 27.3-0.0.3: Linux's a6xx_hfi_enable_acd(). The fixture has three corners; only the third has a setting.
            const bool table=(*req&255)==7;
            assert(acdSeen++==unsigned(table));
            if (table) {
                assert((*req>>8&255)==37 && req[1]==1 && req[2]==1u<<3 && req[3]==1 && req[4]==1 && req[5]==0xe02d5ffd);
                for (unsigned i=6;i<37;i++) assert(!req[i]);
            } else assert((*req>>8&255)==4 && req[1]==12 && req[2]==1 && !req[3]);
            if (acdTest==4 && table) return;
            unsigned *msg=pool.translate(1,recv[1])+recv[11];
            msg[0]=0x10300|(*req&255);msg[1]=*req;msg[2]=(acdTest==2 && !table) || (acdTest==3 && table);
            send[10]=send[11];recv[11]+=4;
            return;
        }
        assert(requests<6 && (*req&255)==ids[requests]);
        requests++;
        // rc21: the table has the fixture's three corners, and the vote is for the highest
        // of them with its row of the bandwidth table, answered before the next request.
        if (requests==1) assert((*req>>8&255)==25 && req[3]==4 && req[4]==3 && req[10]==310000 && req[16]==572000 && req[22]==575000);
        if (requests==2) assert(req[1]==4 && (req[32+8*3+1]&0x3fff)==12449);
        if (requests==5) assert(req[1]==1 && req[2]==3 && req[3]==3);
        if (requests==6) {
            assert(drops && !regs[0x3c45]);
            if (regs[0x815]) {
                assert(!regs[0x1fc10]);
                assert(gbifStep==3);
            }
            if (fault==Reacquired) regs[0x3c45]=1;
            if (fault==LatePartial) regs[0x3c46]=2;
            if (fault==PostFault) regs[0x3c46]=~0u;
            // Who is told to rest between pictures is not asked to sleep before it does.
            if (turnip::dozing) {assert(dark==(offTicks!=0));turnip::dozing=2;if (lazy) return;dark=true;}
            regs[0x1f7e9]=15;
            regs[0x1f7e8]=fault==InvalidGx ? ~0u:fault==GxOn ? 2:3;
            if (fault==BusyAfterSleep) regs[0x23b0c]=1u<<30;
        }
        if (fault==QueueFault && requests==2) {inject(1,0x408,hfi+64,0x13);return;}
        if (fault==SlumberFault && requests==6) inject(1,0x408,hfi,0x13);
        if (fault==HfiTimeout) return;
        unsigned *msg=pool.translate(1,recv[1])+recv[11];
        msg[0]=0x10300 | (mode==SurfaceR1 ? 0x7e : *req&255);
        msg[1]=*req^(fault==BadAck ? 1:0);
        unsigned advance=4;
        if (requests==5 && mode==SurfaceR2) {
            msg[0]=0xabf1131e; msg[18]=0xfedcba98; advance=20;
        }
        if (mode==SurfaceR4) {
            // Header and echoed command from all six Surface r4 replies.
            constexpr unsigned ack[]={0x1030f,0x110303,0x21030e,0x31030a,0x41031e,0x510321};
            // rc21: the first is the table of the fixture's three corners, 23 words (17 on r4).
            constexpr unsigned sent[]={0x10190f,0x20a003,0x30020e,0x40010a,0x50041e,0x600321};
            assert(*req==sent[requests-1]);
            msg[0]=ack[requests-1];
        }
        if (fault==WrongId) msg[0]^=1;
        if (fault==StaleSequence) msg[1]^=1<<20;
        if (fault==ShortReply) msg[0]=0x1020f;
        if (fault==TruncatedReply) msg[0]=0x1050f;
        if (fault==OversizedReply) {msg[0]=0x1140f;advance=20;}
        if (fault==BadRxIndex) advance=1024;
        if (fault==WrongClass) msg[0]^=1<<16;
        if (fault==QueueError) {msg[0]=0x464;msg[1]=0x81;}
        if (fault==Watchdog) regs[0x23b05]=1;
        msg[2]=fault==GmuError || (fault==SlumberFailed && requests==6);
        send[10]=send[11]; recv[11]+=advance;
    }
};
// In the place of SurfaceTurnip.cpp.
Bus *Bus::here;
namespace turnip {
static Setup given;
static bool on;
static unsigned rounds, stops, failAt, revives;
static bool poweredThen, blamed, restsSaid;
static Hang why;
static bool refuse;
static bool wish, shy;
bool doze() {if (shy) return false;dozing=1;wish=false;return true;}
bool quiet(uint32_t ms) {assert(ms==20);if (wish) return false;rest(ms);return !wish;}
bool lifted() {return false;}
bool calling() {return calls_;}
static uint64_t faultAt;
static unsigned match[2], bank[2];
void rest(uint32_t ms) {::Bus::here->pause(ms);}
uint32_t start(const Setup &s,Report &r) {
    given=s; r={}; on=false; rounds=stops=0; faultAt=0;
    const Bus &b=s.bus;
    for (unsigned i=0;i<2;i++) {
        const unsigned slot=i ? s.lpacSlot:s.slot;
        match[i]=b.mmu(b.cookie,0x800+4*slot); bank[i]=b.mmu(b.cookie,0xc00+4*slot);
    }
    b.step(b.cookie,Tables,0);
    b.step(b.cookie,Hardware,s.privilege);
    r.step=Hardware;
    if (refuse) return r.status=0xe00002bc;
    if (!b.prepare(b.cookie,s.privilege)) return r.status=0xe00002ca;
    b.step(b.cookie,Engine,0);
    b.wr(b.cookie,0x815,1);
    b.wr(b.cookie,0x807,10);
    b.step(b.cookie,Normal,0);
    r.step=Normal;
    if (!b.normal(b.cookie) || !b.healthy(b.cookie)) return r.status=0xe00002ca;
    r.step=Running;
    b.step(b.cookie,Running,0);
    on=true;
    return 0;
}
bool round() {assert(!calls_);return on && !halts && (!failAt || ++rounds<failAt);}
Hang hang() {return why;}
Trouble trouble() {return {4,2,0x807,0x311,100123};}
// A second time it changes nothing, as in SurfaceTurnip.cpp: the GMU is started once more when it did not come back (GpuTrial.h, offTurn).
void halt(bool powered) {assert(on);if (halts) return;halts=1;poweredThen=powered;given.bus.silence ? (void)0:assert(false);}
void naps(uint32_t us) {assert(!us);}
// RESTSTOLD: what the GMU has agreed to when it was started for this. The rings have to hear the same before they begin.
// While the GPU runs, only before it is let go off once more.
void rests(bool may) {ringsKnow=may;restsSaid|=halts;assert(halts ? may==restsTold:may && restsTold);}
// As SurfaceTurnip.cpp does it: the start's own steps, on a GPU that comes from no power.
uint32_t revive(bool blame,Report &r,Given &g) {
    assert(on && halts==1);
    const Bus &b=given.bus;
    assert(restsSaid);restsSaid=false;
    blamed=blame;++revives;guilty+=blame;
    r={};g={blame,2};
    if (dead) return r.status=0xe00002ca;
    assert(b.prepare(b.cookie,given.privilege));
    b.step(b.cookie,Engine,0);
    b.wr(b.cookie,0x815,1);b.wr(b.cookie,0x807,10);
    assert(b.normal(b.cookie) && b.healthy(b.cookie));
    halts=0;failAt=0;
    return 0;
}
void faulted(uint64_t address) {faultAt=address;}
Heard heard() {return {};}
uint32_t pending() {return rounds&1;}
size_t describe(char *out,size_t size) {return size_t(snprintf(out,size,"stand-in"));}
void stop() {if (!stops) ++stops;on=false;halts=0;}        // once: the second finds nothing left to do
bool running() {return on;}
static uint64_t shownAt;
static unsigned asked[4], askedCount, answer, openCode;
static int there;
// How long the GPU has worked, for the pictures (GpuEase.h), and whether the service's thread was called for one that takes too long.
static Load worked;
static unsigned hurried;
Load load() {return worked;}
static Wakes woken;
Wakes wakes() {return woken;}
}
void Bus::comeIn() {++turnip::worked.jobs;}
namespace turnip {
void hurry() {++hurried;}
uint32_t showOpen(uint64_t at,uint32_t w,uint32_t h,uint32_t row) {
    assert(on && w==panelWidth && h==panelHeight && row==packedRow);
    shownAt=at;
    return openCode;
}
static int besideX, besideY;
static Placed placedIs;
uint32_t show(void *memory,uint64_t offset,uint32_t picture,int right,int down,const Placed *placed) {
    placedIs=placed ? *placed:Placed{};
    assert(memory && offset==4096);
    besideX=right;besideY=down;
    if (answer) return answer;
    asked[askedCount++&3]=picture;
    there=0;
    return 0;
}
int shown() {return there;}
static void ended() {there=1;}
static unsigned whose;
size_t busyWith(char *out,size_t size) {++whose;return size_t(snprintf(out,size,"Safari[852] for 90 ms, 2 on the rings, 1 in the line"));}
}

// One start with a fault of the model. What it must come to: the stage it stops at, the first reason of the way back, whether the
// pages stay wired (KEPT, on any doubt that the GPU has let go of them), whether everything else is as it was before.
struct End {unsigned stopped,why;bool kept,restored;};
static End expected(Fault f) {
    switch (f) {
    case WrongLevel: case FileExists: return {Evidence,DrainOk,false,true};
    case NoMemory: case BadPage: return {Allocation,DrainOk,false,true};
    case WrongDb: return {CommandDb,DrainOk,false,true};
    case NoClock: case CbOff: case CxoOff: case CxoMissing: case RsOff: return {Power,DrainOk,false,true};
    case NoLock: case WrongPll: case LostClock: return {Clocks,DrainOk,false,true};
    case Busy: case NoPlatform: case WrongGeometry: return {Ownership,DrainOk,false,true};
    case AlreadyMapped: case ExtendedId: case StaleBank: case UnknownStream: case WrongMmu: case PreexistingFault: return {Mapping,DrainOk,false,true};
    case SmmuSync: return {Mapping,Detach,true,false};
    case PendingHfi: case LostLog: case WrongTcm: case WrongVersion: case TableLost: case PageChanged: case ArmLost: case NoInit: return {Firmware,DrainOk,false,true};
    // An address that faulted, or a processor that says so: nothing is taken back into use as if it had not been.
    case FirmwareFault: case Permission: case AddressHigh: case AddressUnstable: case BothFaults: case BadFsr: return {Firmware,DeviceFault,false,false};
    case HfiInitStall: return {HfiReady,DrainOk,false,true};
    case HfiTimeout: case BadAck: case GmuError: case WrongClass: case WrongId: case StaleSequence: case ShortReply: case TruncatedReply:
    case OversizedReply: case BadRxIndex: case QueueError: case ReplyLogLost: return {Performance,DrainOk,false,true};
    case Watchdog: return {Performance,DeviceFault,false,false};
    case QueueFault: return {Bandwidth,DeviceFault,false,false};
    case NoGx: case GxStall: return {Graphics,DrainOk,false,true};
    case CpStuck: return {Engine,SqeHalt,true,false};
    case LimitAndFault: return {Engine,DeviceFault,true,false};
    case StopFail: return {Engine,ResetCm3,true,false};
    case SlumberFailed: case SlumberFault: return {Engine,SleepReply,true,false};
    case RestoreLost: case RouteLost: case SyncLost: return {Engine,Detach,true,false};
    case StaleHalt: case ClientTimeout: case CxNoLatch: return {Engine,ClientAck,true,false};
    case ArbTimeout: return {Engine,ArbiterAck,true,false};
    case ClearTimeout: return {Engine,BusRelease,true,false};
    case CounterHeld: return {Engine,Counter,true,false};
    case IdleStuck: return {Engine,GmuIdle,true,false};
    case BusyAfterSleep: return {Engine,AoBusy,true,false};
    case GxOn: case TransientOff: return {Engine,GxLive,true,false};
    case InvalidGx: return {Engine,DeviceFault,true,false};
    case MaskLost: case ControlLost: return {Engine,Controls,false,false};
    case ReleaseLost: return {Engine,Unwire,true,false};
    case ClockUndoLost: return {Engine,ClocksBack,false,false};
    case GxTimeout: case GxReadFault: case GxBusy: return {Engine,GxHalt,true,false};
    case GxReqHeld: case GxAckHeld: case GxClearFault: return {Engine,GxRelease,true,false};
    case CxTaken: return {Engine,BusInUse,true,false};
    case Reacquired: case LatePartial: case PostFault: return {Engine,BusRelease,true,false};
    default: return {Engine,DrainOk,false,true};
    }
}
static void check(Fault f,unsigned evidence=M7_REQUIRED,ClockMode mode=Echo) {
    Pool pool{};pool.fault=f;
    Bus bus(pool,f,mode);
    Trial<Bus,Pool> t(bus,pool,images());
    turnip::failAt=0;
    const bool pass=t.run(evidence),wanted=f==Good && evidence==M7_REQUIRED;
    const End end=evidence==M7_REQUIRED ? expected(f):End{Evidence,DrainOk,false,true};
    if (pass!=wanted || t.stopped!=end.stopped || t.drain.why!=end.why || pool.released==end.kept || bool(t.restored)!=end.restored)
        fprintf(stderr,"fault %u mode %u evidence %x: pass %u stopped %u why %u released %u restored %u\n",f,mode,evidence,pass,t.stopped,t.drain.why,
                pool.released,t.restored);
    assert(pass==wanted && t.stopped==end.stopped && t.drain.why==end.why);
    assert(pool.released==!end.kept && t.released==pool.released && bool(t.restored)==end.restored && bus.drains==5);
    if (t.stopped<=CommandDb) assert(!bus.writes);
    if (f==AlreadyMapped) assert(bus.mm[0x20000]==1);
    if (f==UnknownStream) assert(bus.mm[0x800]==0x80010004);
    if (f==StaleBank) assert(bus.mm[0x800]==0x80000009 && bus.mm[0xc00]==1);
    if (f!=UnknownStream && f!=StaleBank && !end.kept) assert(!bus.mm[0x800] && !bus.mm[0x804] && !bus.mm[0x808]);
    if (!end.kept) for (unsigned i=0;i<4;i++) assert(bus.regs[0x3c03+i]==0x12300+i);
    if (t.stopped==Power) assert(!bus.arms && t.power.fail);
    if (t.stopped==Ownership || t.stopped==Mapping) assert(!t.armed && !bus.requests);
    if (t.stopped==Mapping && f!=WrongMmu) assert(!t.mapped);
    if (f==PreexistingFault) assert(!bus.farReads && t.domain.fail==6);
    if (f==WrongVersion || f==WrongTcm || f==TableLost || f==PendingHfi || f==PageChanged) assert(!bus.arms && !t.armed);
    if (f==ArmLost) assert(bus.arms==1 && !t.armed);
    if (f==HfiInitStall) assert(!bus.requests);
    if (f==HfiTimeout) assert(t.q.reason==9);
    if (f==QueueError) assert(t.q.reason==4 && t.q.error==0x81);
    if (f==WrongClass || f==WrongId) assert(t.q.reason==5 && t.q.captured==3);
    if (f==StaleSequence || f==BadAck) assert(t.q.reason==6 && t.q.echo!=t.request);
    if (f==ShortReply || f==TruncatedReply || f==OversizedReply) assert(t.q.reason==3 && t.q.captured==(f==ShortReply ? 2u:f==TruncatedReply ? 4u:19u));
    if (f==BadRxIndex) assert(t.q.reason==2 && !t.q.captured);
    if (f==GmuError) assert(t.q.reason==7 && t.q.reply[2]==1);
    if (f==ReplyLogLost || f==DrainLogLost) assert(!t.durable);
    if (f==ReplyLogLost) assert(!t.ready && bus.replies==1);
    if (f==FirmwareFault) assert(t.gmuFault);
    if (f==Watchdog) assert(t.ao==1);
    if (f==GxStall) assert(t.gx==3);
    if (f==Permission || f==BothFaults) {
        const auto &err=t.faults[1];
        assert(err.valid && err.raw==0x408 && err.syndrome==0x50063 && err.sid==5 && !err.hi && err.lo==0x4320 && !bus.requests);
        if (f==Permission) assert(err.attrs==0xe43 && t.mmuFault==8 && bus.traps==2);
        else assert(t.faults[0].hi==0x71 && t.faults[0].sid==1 && bus.traps==3);
    }
    if (f==AddressHigh) assert(t.faults[1].valid && t.faults[1].hi==1 && t.faults[1].lo==0x12345678 && !t.faults[1].attrs);
    if (f==AddressUnstable || f==BadFsr) assert(!t.faults[1].valid && !t.faults[1].lo);
    if (f==QueueFault) assert(t.faults[1].lo==hfi+64 && !t.ready);
    if (f==SlumberFault) assert(t.faults[1].lo==hfi && !t.slumber);
    // The CP: what is found before it runs ends the start without it.
    if (f>=Occupied && f<=ReservedRing) assert(t.phase==Inspect && !t.engine);
    if (f==BusStall) assert(t.phase==BusReady && !t.engine);
    if (f==ApertureBusy || f==ApertureLost || f==CacheLost) assert(t.phase==Program && !t.engine);
    if (f==ModeDenied || f==ModeFault) assert(t.phase==ModeReadback && t.engine && bus.transitions==1);
    if (f==LostLimit || f==LimitAndFault) assert(t.phase==Verified && t.engine);
    if (t.stopped==Engine && !(f>=CpStuck || f==Good)) assert(!t.otherRounds && !turnip::running());
    if (f==CpStuck) assert(t.drain.first==1 && t.drain.last==1 && !t.cpStopped);
    if (f==GxAckHeld || f==GxClearFault) assert(!t.drain.gxRequest && t.drain.gxAck==1 && t.drain.gxClear==(f==GxAckHeld ? 1u:~0u));
    if (f==CxTaken || f==GxBusy) assert(!bus.gxWrites && !bus.cycles);
    if (f==RouteLost) assert(t.domain.routesBack==5 && !t.domain.banksBack && bus.mm[0x20000]==0x1127);
    if (f==SyncLost) assert(t.domain.synced==1 && t.domain.banksBack==1);
    if (mode==SurfaceR2 || mode==SurfaceR4) assert(!bus.traps && !bus.farReads && !t.mmuFault && t.faults[1].raw==0x400);
    if (mode==SurfaceR1) assert(t.power.after[1]==0x08000000 && (t.power.indirect&4));
    if (!pass) return;
    // A start and its whole way back: the CP halted once, both halves of the bus asked and let go, the GMU asleep, then the rest.
    assert(t.stage==Complete && t.engine && bus.halts==1 && bus.drops==1 && t.drain.path==2 && t.drain.order==DrainState::RecoveryGx);
    assert(t.drain.beforeDrop && bus.gxWrites==2 && t.drain.gxAck==1 && !t.drain.gxRequest && !t.drain.gxClear && t.drain.cxLatch==3);
    assert(bus.cycles==1+t.drain.prime && t.drain.prime==unsigned(mode==IdleHigh) && !t.drain.postReq);
    assert(t.drain.stable==2 && t.drain.reset==1 && t.domain.routesBack==7 && t.domain.banksBack==3 && t.domain.synced==3);
    assert(bus.regs[0x1fc10]==unsigned(mode==SlowStop) && bus.requests==6 && bus.replies==6 && bus.samples==2 && t.acks==6);
    assert(bus.transitions==unsigned(mode!=AlreadyNormal) && t.phase==Verified && t.rptr==10);
}
static void core() {
    // 1: with CP_APRIV_CNTL, until the system ends it. 2: without, and the rings fail. 3: a program's page fault on the way. 4: as 1, with the
    // ring's own privilege alone.
    for (unsigned number:{1u,2u,3u,4u}) {
        const unsigned test=number==4 ? 1:number;
        const bool all=number==1 || number==3,ring=number==4;
        Pool pool{};
        Bus bus(pool);
        bus.test=test;
        Trial<Bus,Pool> t(bus,pool,images());
        t.route=test==2 ? 2:ring ? 3:1;
        turnip::failAt=test==2 ? 7:0;
        if (test==2) {t.revivals=bus.revivals=1;t.recent=t.mostRecent;turnip::why=turnip::RingFailed;}       // too many recoveries already: it ends as until 27.3-0.8.1
        // The governor may ask for any row the firmware's table has, and for none beside them.
        bus.vote=test==1 ? 2:test==3 ? 99:0;
        assert(t.run(M7_REQUIRED)==(test!=2));
        assert(bus.voted==(test==1 ? 0u:test==3 ? 1u:~0u) && bus.tunes && bus.cooled==(test==2));
        const auto &s=turnip::given;
        // What was handed over: the SMMU as surveyed, the GPU's bank, the slots of streams 0 and 1, the microcode without its
        // first word, the GPU as Turnip has been told of it.
        assert(s.id0==0x7c017e19 && s.id1==0x40000019 && s.id2==0x5522 && s.contexts==0x20000 && !s.bank && s.asid==1);
        assert(turnip::match[0]==0x80000000 && turnip::match[1]==0x80000001 && !turnip::bank[0] && !turnip::bank[1] && s.slot!=s.lpacSlot);
        assert(s.sqeBytes==119828-4 && s.aqeBytes==31940-4 && s.sqe==mainSQ.data()+1 && s.aqe==auxAQ.data()+1);
        assert(s.privilege==(all ? turnip::AllPrivilege:ring ? turnip::RingPrivilege:turnip::NoPrivilege) && s.chip==0x44070031 && s.gmemBytes==3*5376*1024 && s.gmemBase==0x4000000 && s.cores==6);
        assert(s.highestBankBit==16 && !s.swizzle && s.ubwc==5 && s.macrotile==1 && s.budget==(24ull<<30) && s.service==&bus);
        // Before the CP started: the bus released, the GMEM's place, the caches, then the groups of GpuRegisters.h in their order,
        // and the one register a switch of rings needs.
        const auto at=[&](unsigned word) {return std::find(bus.early.begin(),bus.early.end(),word)-bus.early.begin();};
        const auto has=[&](unsigned word) {return size_t(at(word))<bus.early.size();};
        assert(has(0x3c45) && has(0xa) && at(0x3c45)<at(0xf08) && at(0xf08)<at(0xe01) && at(0xe01)<at(0xb606));
        assert(has(0xf09) && has(0xae10) && has(0xae11) && at(0xf08)<at(0xae10) && at(0xae11)<at(0xe01));
        assert(bus.regs[0xf08]==0x4000000 && bus.regs[0xae10]==0x4000000 && !bus.regs[0xf09] && !bus.regs[0xae11]);
        assert(has(0xb619) && has(0xae09) && has(0x100000|0x9e0a) && has(0x200000|0x9e0a) && has(0x200000|0x8700) && has(0xb604));
        assert(at(0xb606)<at(0xae09) && at(0xae09)<at(0x100000|0x9e0a) && at(0x100000|0x9741)<at(0x200000|0x8702));
        // Behind them what Linux writes for this GPU besides. The one register a switch of rings needs is not the driver's.
        assert(has(0x814) && has(0x8) && has(0x9d) && has(0x460) && has(0x500) && at(0xae0f)==long(bus.early.size())-1 && at(0xb604)<at(0x814));
        assert(bus.regs[0x814]==0x101 && bus.regs[0x8]==0x22122212 && !has(0x100000|0x8e50) && s.caches==0xcc900db0);
        // CP_APRIV_CNTL for BR and BV only where it was asked for, behind BV's group; never the protected ranges.
        assert(has(0x100000|0x84d)==(test!=2) && has(0x200000|0x84d)==all && !has(0x850) && !has(0x100000|0x84e) && !has(0x100000|0x8e07));
        if (test!=2) assert(at(0x200000|0x9741)<at(0x100000|0x84d) && at(all ? 0x200000|0x84d:0x100000|0x84d)<at(0x200000|0x8700));
        // The ring's own is one bit of one register, written once, before the CP starts and never behind that.
        if (ring) assert(bus.regs[0x84d]==4 && std::count(bus.early.begin(),bus.early.end(),0x100000|0x84d)==1);
        // What did not read as written: one register always, which ends nothing (27.3-0.0.16 stopped here); in test 3 every one of
        // the shader core's as well, but for the two that are 0 and what is read behind the CP's start.
        assert(t.unset[0]==(test==3 ? 27u:1u) && t.unset[1]==1 && t.unset[2]==1);
        assert(test==3 ? t.unsetAt>>16==0 && t.unsetAt>=0xae00 && !t.unsetRead:t.unsetAt==(1u<<16|0x8f00) && t.unsetRead==6);
        assert(s.compressor==0x20006 && bus.regs[0x8f00]==0x20006 && bus.regs[0xae02]==0x3026);
        // Neither a ring's registers, which are the core's, nor its interrupt mask.
        assert(!has(0x800) && !has(0x802) && !has(0x804) && !has(0x816) && !has(0x62) && !bus.regs[0x81c]);
        // Behind CP_ME_INIT: out of the mode it came up in, then the GMEM's end.
        assert(bus.transitions==1 && !bus.regs[0xf400] && bus.regs[0x8e09]==0xfc00000 && t.limit==0xfc00000);
        // The service: it ran until the system ended it, or the rings failed; the core heard of the program's fault and the
        // service went on. At the end the core was stopped first; then the CP was halted, the SMMU given back and the power taken.
        assert(t.engine && turnip::stops==1 && !turnip::on && bus.halts==1);
        assert(t.drain.path==2 && !t.drain.why && t.cpStopped && t.released && t.restored && pool.released && t.stopped==Engine);
        assert(t.otherEnd==(test==2 ? 2u:1u) && t.otherRounds==(test==2 ? 6u:40u) && bus.step==turnip::Stopped);
        assert(bus.heard==t.otherRounds);
        std::vector<std::pair<unsigned,unsigned>> gating={{0x10b,0x702},{0x23b09,0},{0x23b0a,0x110111},{0x23b0b,0x55555},{0x9a,1},{0x9b,1},{0x9c,1}};
        if (test!=3) gating.push_back({0x9a,0});
        assert(bus.gating==gating && t.gated==(test==3 ? 0u:0x80000001u));
        assert(t.otherFaults==(test!=2) && turnip::faultAt==(test==1 ? 0x7123457000ull:test==3 ? 0x7123456000ull:0) && !t.mmuFault && bus.traps==(test!=2));
        assert(!(bus.mm[0x20058]&0x1fe));
    }
    // A start of the core that fails: it is stopped all the same before the power goes, and the service does not begin.
    {
        Pool pool{};
        Bus bus(pool);
        bus.test=4;
        Trial<Bus,Pool> t(bus,pool,images());
        t.route=1;
        turnip::refuse=true;
        assert(!t.run(M7_REQUIRED) && turnip::stops==1 && !t.otherRounds && !t.otherEnd && bus.step==turnip::Idle);
        assert(t.other.status==0xe00002bc && t.released && t.restored && pool.released);
        turnip::refuse=false;
    }
    puts("PASS the core's start: what the driver hands over, its registers before and after the CP's start, its service loop");
}
// The GPU does not go on, and is brought back (turnipRevive), or that fails at some step (Bus::revive).
static void recovery() {
    using O=OffState;
    for (unsigned how=1;how<=8;how++) {
        Pool pool{};
        Bus bus(pool);
        bus.revive=how;
        Trial<Bus,Pool> t(bus,pool,images());
        t.route=3;
        t.acd=AcdWanted;bus.acdTest=1;
        turnip::failAt=7;turnip::why=turnip::Overdue;turnip::revives=0;turnip::dead=0;
        bus.vote=0;
        // A shader that never ends keeps the cores busy; a GMU that fails is found by the service itself.
        bus.display=[&] {
            if (bus.pauses==3) bus.regs[0x12]=1u<<22|1;
            if (how==8 && bus.pauses==4) {turnip::failAt=0;bus.powerless();bus.regs[0x23b05]=1;}
        };
        const bool ok=t.run(M7_REQUIRED);
        const auto &r=t.revival;
        const bool back=how==1 || how==2 || how==5 || how==8;
        if (ok!=back) fprintf(stderr,"recovery %u: ok %u step %u sub %u why %u late %x end %u stop %u drain %x %x %x %x clear %x acks %x %x %x\n",how,ok,r.step,t.sub,t.drain.why,r.late,t.otherEnd,t.stopped,t.drain.request,t.drain.initialAck,t.drain.gxRequest,t.drain.gxInitial,t.drain.clear,t.drain.gxAck,t.drain.client,t.drain.arbiter);
        assert(ok==back && t.revivals==1 && bus.revivals==1 && turnip::stops==1);
        assert(turnip::poweredThen==(how!=8) && bus.first.powered==unsigned(how!=8) && r.why==(how==8 ? 8u:2u));
        assert(bus.first.late==(how==2 ? 15u:unsigned(how!=8)) && !r.votes);
        // Once if it comes back, and otherwise four times, for longer in the dark each time; what it was is told.
        assert(r.tries==(back ? 1u:4u) && bus.failed==(back ? 0u:4u) && bus.rested==(back ? 0u:305u) && t.off.bad.count==bus.failed);
        if (!back) assert(t.off.bad.why==r.why && t.off.bad.step==r.step && t.off.why==OffState::Gone && t.off.state==OffState::Ended && !t.off.us && bus.told.why==OffState::Gone);
        else assert(t.off.why!=OffState::Gone);
        // The way down, word for word: the CP, the two halves of the bus, the GMU, the power of the graphics part, its sequencer.
        const std::vector<unsigned> gpu={0x815,3,0xa,1},bits={0x3c45,1,0x3c45,2,0x1f993,~0u,0x23b06,~0u,0x1f991,~0u,0x23b04,~0u,0x1f7ed,1,0x1f7e4,0,
            0x23b14,7,0x23b10,0,0x1f800,1},rail={0x1a009,0x8001},sleep={0x23b07,1,0x23b07,0,0x3c45,0},wake={0x23b07,2,0x23b07,0};
        std::vector<unsigned> want;
        const auto then=[&](const std::vector<unsigned> &more) {want.insert(want.end(),more.begin(),more.end());};
        if (how!=8) then(gpu);
        then(bits);
        if (how!=3) {
            if (how!=8) then(rail);
            then(sleep);
            if (how!=4 && how!=5) then(wake);
        }
        assert(bus.order.size()>=want.size() && std::equal(want.begin(),want.end(),bus.order.begin()));
        const unsigned steps[]={0,7,7,1,2,7,3,4,7};
        assert(r.step==steps[how]);
        if (back) {
            // A start like the first, but for the core, which only starts the CP: the tables, the adaptive clock again, the same vote, the same
            // registers before the CP runs, out of its first mode, the clocks' gating. Then the service goes on to its end.
            assert(turnip::revives==1 && turnip::blamed==(how!=8) && bus.anew==1 && bus.arms==1 && t.acd==AcdOn && t.acdAcks==2);
            assert(t.otherEnd==1 && bus.cooled==0 && !bus.dark && bus.regs[0x8e09]==0xfc00000 && bus.gating.size()==8 && bus.early.size()>50);
            assert(t.stage==Complete && t.released && t.restored && !t.drain.why && pool.released && bus.transitions==1);
        } else {
            // The device is lost, as before. The pages go back only if nothing can write to them any more.
            assert(!turnip::revives && t.otherEnd==2 && bus.cooled==1 && t.released==pool.released && pool.released==(how==6 || how==7));
        }
    }
    // The same when the journal has been full for a while: it is there to tell of a start, not to forbid one. Until 27.3-1.1.18 the first start of the GMU behind that failed, and the one after it, and the
    // GPU was lost for good: for a program that hung it, and on 2027-01-03 for a change of debug.surface_gpu_off. In ordinary use the file was full after two hours.
    {
        Pool pool{};
        Bus bus(pool);
        bus.revive=1;
        Trial<Bus,Pool> t(bus,pool,images());
        t.route=3;turnip::failAt=7;turnip::why=turnip::Overdue;turnip::revives=turnip::dead=0;
        bus.display=[&] {if (bus.pauses==3) bus.logFull=true;};
        (void)t.run(M7_REQUIRED);
        if (getenv("OFF_SHOW")) fprintf(stderr,"a full journal: end %u step %u sub %u stage %u revives %u\n",t.otherEnd,t.revival.step,t.sub,t.stopped,turnip::revives);
        assert(t.otherEnd==1 && turnip::revives==1 && t.revival.step==7 && t.revivals==1 && !t.drain.why && t.released && pool.released);
    }
    // A start that fails once, twice, three times or for good, at each place where one can, behind a program that hangs the GPU and behind a change of debug.surface_gpu_off. 3 to 7 as above; 8: the core.
    unsigned saved=0,lost=0;
    for (const unsigned way:{3u,4u,6u,7u,8u}) for (unsigned times=1;times<=4;times++) for (const bool change:{false,true}) for (unsigned at=1;at<=3;at+=2) {
        Pool pool{};
        Bus bus(pool);
        bus.revive=1;bus.most=400;
        Trial<Bus,Pool> t(bus,pool,images());
        t.route=3;t.acd=AcdWanted;bus.acdTest=1;
        turnip::failAt=turnip::rounds=0;turnip::revives=turnip::dead=0;turnip::why=turnip::Overdue;turnip::blamed=false;turnip::guilty=0;
        unsigned begun=0;
        // The AT-th start behind the first is the one.
        bus.display=[&] {
            const unsigned n=bus.pauses;
            if (n<20 || n%40!=20 || begun>=3) return;
            if (++begun==at) {if (way==8) turnip::dead=1;else bus.revive=way;bus.failFor=times;}
            if (change) bus.offWished=begun*100+200;
            else {bus.regs[0x12]=1u<<22|1;turnip::failAt=1;turnip::rounds=0;}
        };
        const bool ok=t.run(M7_REQUIRED),back=times<4;
        const auto &o=t.off;
        if (ok!=back) fprintf(stderr,"way %u, %u times, change %u, start %u: ok %u end %u failed %u turns %u revivals %u\n",way,times,change,at,ok,t.otherEnd,bus.failed,bus.turns,bus.revivals);
        assert(ok==back && bus.failed==times && o.bad.count==times && o.bad.why==(change ? 9u:2u));
        const unsigned places[]={0,0,0,1,2,0,3,4,6};
        assert(o.bad.step==places[way] && (way!=8 || o.bad.code==0xe00002ca) && (way!=7 || (o.bad.stage && o.bad.reg)));
        // One program for one hang, however often it takes.
        if (way==8 && !change) assert(turnip::guilty==begun);
        assert(bus.rested==(times==1 ? 5u:times==2 ? 55u:305u) && bus.told.bad.count==times);
        if (back) {
            // After a failed change the GPU is always on for the rest of this start, and after a hang as well.
            assert(t.otherEnd==1 && o.why==(change ? O::NoAnswer:O::Hung) && t.revival.step==7 && !t.drain.why && t.released && pool.released && bus.turns+bus.revivals>=at);
            ++saved;
        } else {
            assert(t.otherEnd==(change ? 4u:2u) && o.state==O::Ended && o.why==O::Gone && !o.us && bus.told.why==O::Gone && turnip::stops==1);
            static char text[OffNote::room];
            const struct {unsigned count,sum,most;} none{};
            OffNote::say(o,bus.guard,none,0);
            OffNote::print(text);assert(strstr(text,"state=3 why=9 us=0"));
            OffNote::printStarts(text,sizeof text);assert(strstr(text,"failed=4") && strstr(text," gone=1"));
            ++lost;
        }
    }
    OffNote::last={};
    // A core that does not come back, and a program that hangs the GPU again and again: nine times in a minute is once too often.
    {
        Pool pool{};
        Bus bus(pool);
        bus.revive=1;
        Trial<Bus,Pool> t(bus,pool,images());
        t.route=3;turnip::failAt=7;turnip::why=turnip::StoodStill;turnip::dead=1;turnip::revives=0;
        assert(!t.run(M7_REQUIRED) && turnip::revives==4 && !turnip::blamed && t.revival.step==6 && t.otherEnd==2 && turnip::stops==1 && t.off.bad.count==4 && t.off.bad.step==6 && t.off.bad.code==0xe00002ca);
        turnip::dead=0;
    }
    {
        Pool pool{};
        Bus bus(pool);
        bus.revive=1;bus.test=2;
        Trial<Bus,Pool> t(bus,pool,images());
        t.route=3;turnip::failAt=2;turnip::revives=0;
        bus.display=[&] {if (!turnip::failAt) {turnip::failAt=2;turnip::rounds=0;}};
        assert(!t.run(M7_REQUIRED) && turnip::revives==8 && t.revivals==9 && t.otherEnd==2);
    }
    turnip::failAt=0;
    printf("PASS a GPU that hangs comes back: the order of the way down, eight ways it may answer, no look at a part without power, an end to it; %u starts that failed at first and %u for good\n",saved,lost);
}
// The GPU switches itself off between two pictures (GpuOff.h). In every case the model stops at a look at a register of a part that is off, and the service goes on to its end afterwards.
static void offs() {
    using O=OffState;
    enum Case {Goes,Refuses,Silent,Loses,Trespass,Hangs,HangsDeaf,DeafWatch,LeavesDark,LeavesDeaf,NoDisk,DiedLast,SwitchedOff,Changed,NeverDark,Busy,Rehearse,RehearseHang,RehearseThenReal,RehearseMoves,Switches,Comes,Later,Crowded,Steady,Toggled,Cases};
    for (unsigned how=0;how<Cases;how++) {
        Pool pool{};
        Bus bus(pool);
        bus.revive=1;bus.most=400;
        Trial<Bus,Pool> t(bus,pool,images());
        t.route=3;t.acd=AcdWanted;bus.acdTest=1;
        turnip::failAt=turnip::rounds=0;turnip::revives=turnip::dead=0;turnip::why=turnip::Overdue;
        bus.offTest=how==Refuses ? 2:how==Silent ? 3:1;
        bus.offAnswer=how==NoDisk ? O::NoNote:how==DiedLast ? O::Died:0;
        if (how==Loses) bus.loses=0x62;
        const bool practice=how>=Rehearse && how<=RehearseMoves;
        bus.most=practice ? 6000:how==Later ? 3000:how==Crowded ? 24000:how==Toggled ? 2800:400;
        bus.comes=how==Comes;
        unsigned began=0, refused=0, stayed=0, went=0, lastTight=0;
        bool worked=false;
        bus.display=[&] {
            const unsigned n=bus.pauses;
            if (n%50==7) turnip::calls_=true;
            if (n==10) {assert(!bus.notes.size() && !bus.turns);bus.offWished=practice ? O::rehearse:300;began=bus.us;}
            if (how==Busy && n>=10 && n<300) turnip::rounds=1;      // something is always under way
            if (how==Busy && n==299) {assert(!bus.turns);turnip::rounds=0;}
            // A job for the sleeping GPU, and then a rest in which it goes off again.
            // A row of the clock, whether it is on or off.
            if (how==Goes && bus.turns && n%7==0) {bus.voting=true;bus.vote=3;assert(!t.otherVote(3));bus.voting=false;bus.vote=0;assert(!bus.held || !bus.guard.on);}
            // A page fault of the GPU is counted while it may go off, and only then.
            if (how==Goes && (n==5 || n==200)) bus.inject(0,0x408,0x10140,0x1f0033);
            // Long in use, and then one register does not come back any more.
            if (how==Later && n==2000) {assert(t.off.state==O::On && t.off.compares>3 && !t.off.unequal);bus.loses=0xe12;}
            // Pictures that need nearly all of the GPU's time, from 100 on and, with the switch at 0, from 300 on: from the next look it stays on, until there has been none for a tenth of a second.
            if (how==Steady && bus.turns) {
                bus.steadies=n<300;
                if (n>=100 && n<300) assert(t.pictures.rests!=t.offSteadied);
                if ((n>=100 && n<160) || n>=300) {lastTight=bus.us;Pictures::store(t.pictures.tight,lastTight);if (n==100) Pictures::store(t.pictures.rests,0);}
                if (bus.dark) bus.wr(0x807,bus.regs[0x807]);
                const bool goes=bus.collapse();
                if (n>101 && (n<160 || (n<300 && bus.us-lastTight<100000))) {assert(!goes && t.offSteadied && bus.held && !bus.dark);++stayed;}
                else if (n>20 && (n<100 || (n>160 && bus.us-lastTight>110000) || n>301)) {assert(!t.offSteadied);went+=goes;}
                if (n==399 && bus.dark) bus.light();
                return;
            }
            // A setting for forty looks each: the first waits for a tenth of a second without work, for it is a start.
            if (how==Toggled) {
                if (n<2410) bus.offWished=n<10 || (n-10)/40%2 ? 0:300;
                else bus.offWished=n<2600 ? 1000:0;
                if (bus.dark) bus.wr(0x807,bus.regs[0x807]);
                const bool goes=bus.collapse();
                // Always on is always on, whoever comes and without a vote of his own.
                if (bus.guard.on==OffGate::Open) {assert(!goes && !bus.dark && bus.rd(0x806)!=~0u && (!t.off.us || t.offDue));stayed++;}
                else went+=goes;
                if (bus.dark && n%20==19) bus.light();
                return;
            }
            const bool slow=how==Switches;
            if (n%(slow ? 6:3)==0 && bus.dark) bus.wr(0x807,bus.regs[0x807]);
            else if (n%(slow ? 6:3)==(slow ? 5:1) && how!=NeverDark) (void)bus.collapse();
            // Never a pause while it is on: it can not be compared.
            if (how==Crowded) {turnip::rounds=bus.guard.on==OffGate::Guarded && !bus.dark;turnip::worked.jobs=n;turnip::worked.busyUs=bus.us;}
            if (n==200) {
                if (how==Trespass || how==Rehearse || how==RehearseThenReal) {
                    const unsigned got=bus.rd(0x806);
                    assert((got==~0u)==(how==Trespass));
                    bus.wr(0xe01,bus.regs[0xe01]);
                    refused=bus.guard.refused;
                    assert(refused==2 && bus.guard.refusedAt==(0xe01|1u<<31));
                }
                if (how==Hangs || how==HangsDeaf || how==RehearseHang) {turnip::failAt=1;turnip::rounds=0;bus.deaf=how==HangsDeaf;worked=bus.collapse() || bus.dark;}
                if (how==SwitchedOff) bus.offWished=0;
                if (how==Changed) bus.offWished=1000;
            }
            if (how==DeafWatch && bus.turns==1) bus.deaf=true;       // from the first look on, when it has just come back
            if (how==Rehearse && n==5500) {assert(t.off.compares==17 && !t.off.unequal && t.off.holds==17 && bus.guard.passed[OffGate::Thread]>1000 && bus.guard.passed[OffGate::Handler]>50 && bus.guard.passed[OffGate::Fence]>50 && t.off.state==O::Rehearsal && t.off.us==1 && !bus.turns && bus.guard.refused==2 && !bus.dark);bus.offWished=0;}
            if (how==RehearseThenReal && n==300) bus.offWished=300;
            if (how==RehearseMoves && n%700==0) bus.regs[0xe11]^=2;
            // A change of rings: what it takes from the pipes is back when the job is through.
            if (how==Switches && bus.turns && !bus.offs) assert(t.off.waiting==(bus.guard.on==OffGate::Open));
            if (how==Switches) {const bool now=bus.turns && n%6<3;if (now!=(turnip::rounds!=0)) {bus.regs[0xe11]^=2;turnip::rounds=now;}}
            if (practice && n%50==20) {
                // Somebody else's work meanwhile: a job, and its interrupt.
                bus.wr(0x807,bus.regs[0x807]);
                const unsigned held=t.offAlive();
                assert(held==(t.off.state==O::Rehearsal ? 2u:1u) && bus.regs[0x1f7e4]==(held==2));
                (void)bus.rd(0x6a);
                if (held==2) t.offDone();
                assert(!bus.guard.votes && !bus.guard.handlers && !bus.regs[0x1f7e4]);
            }
            if (n==399) {
                if (how==LeavesDark || how==LeavesDeaf) {if (!bus.dark) assert(bus.collapse());bus.deaf=how==LeavesDeaf;}
                else if (bus.dark) bus.light();
            }
        };
        const bool ok=t.run(M7_REQUIRED);
        const auto &o=t.off;
        if (getenv("OFF_SHOW")) fprintf(stderr,"off %u: ok %u state %u why %u us %u turns %u revivals %u entries %u offs %u holds %u held %u notes %zu refused %u tries %u end %u drain %u\n",how,ok,o.state,o.why,o.us,
            bus.turns,bus.revivals,o.entries,bus.offs,o.holds,o.held,bus.notes.size(),bus.guard.refused,o.tries,t.otherEnd,t.drain.why);
        assert(bus.guard.votes==0 || how==LeavesDeaf);
        std::string marks;
        for (const auto &n:bus.notes) marks+=n.first;
        const unsigned first=(bus.notes.size() ? bus.notes[0].second:0);
        if (how==LeavesDeaf) {
            // The GMU does not answer any more at the end: nothing of GX is touched, and the pages stay where they are.
            assert(!ok && t.otherEnd==4 && !t.released && !pool.released && bus.guard.on==OffGate::Guarded && marks=="?-");
            continue;
        }
        assert(ok && t.otherEnd==1 && t.released && pool.released && t.restored && t.stage==Complete && !bus.guard.on && !bus.dark);
        turnip::worked={};
        switch (how) {
        case Goes: case LeavesDark:
            assert(marks=="?+" && first==300 && o.state==O::On && bus.turns==1 && !bus.revivals && bus.offs>20 && o.entries>20 && o.held && o.faults==(how==Goes ? 1u:0u) && (!o.faults || o.faultAt==0x10140) && o.looks>200 && o.seen>o.dark && !bus.guard.refused && !o.unlike);
            break;
        case Refuses: assert(marks=="?-" && o.state==O::Ended && o.why==O::Refused && bus.turns==1 && !bus.revivals && !bus.offs);break;
        // The GMU is started once more, without the message.
        case Silent: assert(marks=="?-" && o.state==O::Ended && o.why==O::NoAnswer && bus.turns==1 && !bus.revivals && bus.failed==1 && o.bad.count==1 && !bus.offs);break;
        case Loses: assert(marks=="?-" && o.why==O::Differs && o.tries==4 && o.unequal==4 && o.compares==4 && o.unlike==1 && o.unlikeAt==0x62 && (o.was^o.is)==0x10 && bus.turns==2 && !bus.revivals &&
            bus.said.size()==4 && bus.said[0]==(std::array<unsigned,3>{0x62,o.was,o.is}));break;
        case Trespass: assert(marks=="?-" && o.why==O::NoVote && bus.turns==2 && !bus.revivals && bus.guard.refused==refused);break;
        case Hangs: case HangsDeaf:
            assert(o.hungUs==300 && (o.hungPower&3)==3 && o.hungState==3);      // it was off in both
            assert(marks=="?-" && worked && o.why==O::Hung && bus.turns==1 && bus.revivals==1 && turnip::poweredThen==(how==Hangs) && turnip::revives==2);break;
        case DeafWatch: assert(marks=="?-" && o.why==O::NoAnswer && bus.turns==2 && !bus.revivals);break;
        case NoDisk: case DiedLast: assert(marks=="?" && o.state==O::Ended && o.why==bus.offAnswer && !bus.turns && !bus.offs);break;
        // Always on again without a start of the GMU, which still knows of it: nothing but the vote keeps it on.
        case SwitchedOff: assert(marks=="?+" && o.state==O::Not && !o.us && bus.turns==1 && !bus.revivals && bus.offTicks==5760 && t.offTold==300 && !t.offWanted);break;
        // Thirty times on and off, one start; then a start for another time, and one without a word of it for the rest in the dark.
        case Toggled: if (getenv("OFF_SHOW")) fprintf(stderr,"toggled: changes %u failed %u turns %u went %u stayed %u told %u marks %zu unequal %u state %u\n",o.changes,bus.failed,bus.turns,went,stayed,t.offTold,marks.size(),o.unequal,o.state);
            assert(o.changes==29 && !bus.failed && bus.turns==2 && !bus.revivals && went>100 && stayed>100 && t.offTold==1000 && marks.size()==62 && !o.unequal && o.state==O::Not);break;
        case Changed: assert(marks=="?+" && o.state==O::On && bus.turns==2);break;
        case NeverDark: assert(marks=="?+" && o.state==O::Trying && !o.entries && !o.dark);break;
        case Busy: assert(marks=="?+" && o.state==O::On && bus.turns==1);break;
        // Nothing is told to the GMU, and nobody is stopped.
        case Rehearse: assert(marks.empty() && o.state==O::Not && !bus.turns && !bus.offs && !o.held);break;
        case RehearseThenReal: assert(marks=="-" && o.state==O::Ended && o.why==O::NoVote && !bus.turns && !bus.offs);break;
        // With a job under way nothing is compared, and what one comes into is not counted; then all is as it was.
        case Switches: assert(marks=="?+" && o.state==O::On && !o.unequal && !o.unlike && !o.spoilt && o.compares && bus.turns==1 && bus.said.empty());break;
        case Comes: assert(marks=="?+" && o.state==O::On && !o.unequal && o.spoilt==1 && o.compares && bus.turns==1 && !o.unlikeAt && !o.was && !o.is);break;
        case Later: assert(marks=="?-" && o.why==O::Differs && o.unequal==4 && o.compares>7 && o.unlikeAt==0xe12 && bus.turns==2 && bus.said.size()==4);break;
        // Nothing was wrong, but nobody could say so.
        case Crowded: assert(marks=="?-" && o.why==O::Unproven && !o.compares && !o.unequal && o.entries>100 && bus.turns==2);break;
        case Steady: assert(marks=="?+" && o.state==O::On && o.steady==1 && stayed>70 && went>150 && o.steadyUs>=100000 && o.steadyUs<2000000 && bus.turns==1 && !bus.revivals);break;
        case RehearseMoves: assert(marks.empty() && o.state==O::Rehearsal && o.compares==17 && o.unequal && o.unequal<17 && bus.said.size()==1 && bus.own.size()==1 && o.own==1 && !o.open && bus.said[0][0]==0xe11 && !bus.guard.refused && !bus.turns);break;
        case RehearseHang: assert(marks=="-" && o.state==O::Ended && o.why==O::Hung && bus.revivals==1 && !bus.turns);break;
        }
    }
    // The interrupt's handler. What is off, or going, is not touched; what it holds does not go off; and a gate that is opened meanwhile leaves no vote behind.
    {
        Pool pool{};
        Bus bus(pool);
        Trial<Bus,Pool> t(bus,pool,images());
        assert(t.offAlive()==1 && !bus.guard.votes && !bus.regs[0x1f7e4]);
        bus.guard.on=OffGate::Guarded;bus.offTicks=1;
        assert(t.offAlive()==2 && bus.guard.votes==1 && bus.regs[0x1f7e4]==1 && !bus.collapse() && bus.rd(0x6a)!=~0u);
        t.offDone();
        assert(!bus.guard.votes && !bus.regs[0x1f7e4] && bus.collapse());
        const unsigned from=bus.us;
        assert(!t.offAlive() && !bus.guard.votes && !bus.regs[0x1f7e4] && t.off.closed==1 && bus.us-from<=100 && bus.rd(0x6a)==~0u);
        bus.light();bus.regs[0x23b10]=1;
        assert(!t.offAlive() && t.off.closed==2);
        bus.regs[0x23b10]=0;
        assert(t.offAlive()==2 && t.offHold() && bus.guard.votes==2);
        t.offOpen();
        assert(bus.guard.votes==1 && !bus.guard.on);
        t.offDone();
        assert(!bus.guard.votes);
    }
    // How long a job waits for it, by length; whether its firmware was busy with something else; and how long it was off.
    {
        Pool pool{};
        Bus bus(pool);
        Trial<Bus,Pool> t(bus,pool,images());
        bus.us=100000;t.off.us=300;t.talkedAt=bus.us-700;
        const unsigned took[]={0,149,150,249,299,499,500,999,1000,1999,2000,90000};
        for (const unsigned us:took) t.offWoke(us,us<500 ? 200:1300,us,us);
        const unsigned in[]={2,1,1,1,1,2,2,2};
        for (unsigned i=0;i<O::wakeSteps;i++) assert(t.off.wakeIn[i]==in[i]);
        assert(t.off.talked==6 && t.off.rested==6000 && t.off.lateRested==7800);
        // Told something before the last job's end is long ago; at this moment is not.
        t.offWoke(500,100,500,500);assert(t.off.talked==6 && t.off.lateRested==7900);
        t.talking=1;t.offWoke(600,0,600,600);assert(t.off.talked==7 && t.off.rested==6000);
        t.off.us=0;t.offWoke(100,5000,100,100);assert(t.off.rested==6000);
    }
    // Where its time goes, the slow ones by themselves, and how far apart those are.
    {
        O o{};
        o.woke(250,100,200,1000000);o.woke(300,0,0,1000300);
        assert(o.parts[0][0]==100 && o.parts[0][1]==100 && o.parts[0][2]==350 && !o.parts[1][0] && !o.slowAt);
        // What was seen last counts where the order is not as it should be, and nothing is longer than the whole.
        o.woke(1500,1200,1100,2000000);o.woke(1600,9000,9000,2019000);
        assert(o.parts[1][0]==2800 && o.parts[1][1]==0 && o.parts[1][2]==300 && o.slowGap[0]==1);
        unsigned at=2019000;
        for (const unsigned ms:{20u,49u,99u,199u,299u,300u,399u,999u,1000u,90000u}) {at+=ms*1000+1;o.woke(1700,0,1000,at);}
        const unsigned gaps[]={1,2,1,1,1,2,1,2};
        for (unsigned i=0;i<O::gapSteps;i++) assert(o.slowGap[i]==gaps[i]);
        // Both lines with the largest numbers there are. The journal drops a line of 768 characters and more.
        for (auto &p:o.parts) for (auto &v:p) v=~0u;
        for (unsigned &v:o.slowGap) v=~0u;
        for (unsigned &v:o.wakeIn) v=1;
        const OffGate shut{};
        struct {unsigned count=~0u,sum=~0u,most=~0u;} w;
        OffNote::say(o,shut,w,~0u);
        static char text[OffNote::room];
        const int n=OffNote::printWakes(text,sizeof text);
        assert(n>0 && n<700 && strstr(text,"quickus=858993459,") && strstr(text," slowus=1431655765,") && strstr(text," slowgap=4294967295,"));
        assert(OffNote::print(text)+1+n+1<int(sizeof text));
        OffNote::last={};OffNote::wakes=OffNote::wakeSum=OffNote::wakeMost=OffNote::waits=0;
    }
    // The gate by itself: the fence's registers may be written, not read; the way to another ring is open while the core keeps it on.
    {
        OffGate g;
        assert(g.may(0x806,false) && g.may(0x12,true));
        g.on=OffGate::Guarded;
        assert(!g.may(0x806,false) && !g.may(0x62,true) && g.may(0x807,true) && !g.may(0x807,false) && g.may(0x8c0,true) && g.may(0x8f1,true) && !g.may(0x8f2,true) && !g.may(0x8bf,true) && !g.may(0x8c0,false));
        for (unsigned reg:{0x8e09u,0x9800u,0xae10u,0xf400u,0xf802u,0x13fffu}) assert(!g.may(reg,false) && !g.may(reg,true));
        g.wrote(0x1f7e5,1);assert(g.may(0x8c0,false) && !g.may(0x8c1,false));
        g.wrote(0x1f7e5,0);assert(!g.may(0x8c0,false));
        for (unsigned reg:{0x1f7e8u,0x1f992u,0x23b10u,0x3c45u,0x3c46u,0x14004u,0x1b400u}) assert(g.may(reg,false) && g.may(reg,true));
        g.vote(true);assert(g.may(0x806,false));g.vote(false);assert(!g.may(0x806,false));
        for (int us:{0,1,2,100,300,20000}) assert(OffState::allowed(us));
        for (int us:{-1,3,99,20001}) assert(!OffState::allowed(us));
    }
    puts("PASS a GPU that switches itself off: every look at it is held first, and twenty-six ways it may go");
}
// The machine sleeps (suspend-to-idle): nothing loses its power by that, the GMU is not started anew, and the kernel's clock is put back behind it. But the thread may stand still before any access to a
// register, with the GPU on by its vote or not, and its firmware goes on meanwhile. So a sleep is put before each access in turn that there is from the moment at which the firmware has been asked, through
// the restart, the first pause, the comparisons, changes of the clock, and being turned off again or a hang.
static void sleeps() {
    using O=OffState;
    unsigned all=0, off=0, relit=0, held=0, plain=0;
    // TIGHT: pictures that need all of its time keep it on for a while (offSteady), and the sleep comes into that as well.
    for (const bool tight:{false,true}) for (const bool hangs:{false,true}) for (const unsigned jumps:{0u,3600000000u}) {
        unsigned many=1;
        for (unsigned at=0;at<=many;at+=at<400 ? 1:5) {
            Pool pool{};
            Bus bus(pool);
            bus.revive=1;bus.most=150;bus.freeze=at;bus.jumps=jumps;
            Trial<Bus,Pool> t(bus,pool,images());
            t.route=3;t.acd=AcdWanted;bus.acdTest=1;
            turnip::failAt=turnip::rounds=0;turnip::revives=turnip::dead=0;turnip::worked={};turnip::why=turnip::Overdue;
            unsigned litAt=0;
            bool on=false;
            bus.display=[&] {
                const unsigned n=bus.pauses;
                if (n==10) bus.offWished=300;
                if (tight && ((n>=40 && n<50) || (n>=75 && n<100))) {Pictures::store(t.pictures.tight,bus.us ? bus.us:1);held+=bus.slept && t.offSteadied;}
                if (n%3==0 && bus.dark && !bus.mute) bus.wr(0x807,bus.regs[0x807]);
                else if (n%3==1) (void)bus.collapse();
                if (n==60) {assert(hangs || t.off.state==O::On || bus.slept);on=true;}
                // Lit again some looks later.
                if (bus.relights && !litAt) litAt=n+4;
                if (litAt && n==litAt) {bus.dim=false;bus.relights=false;}
                if (hangs && n==100) {turnip::failAt=1;turnip::rounds=0;}
                if (!hangs && n>=112 && n%8==0) bus.offWished=n==120 || n==136 ? 300:0;       // off, on, off, on, off: none of them starts the GMU
                if (n==149 && bus.dark) bus.light();
            };
            const bool ok=t.run(M7_REQUIRED);
            if (!at) many=bus.touches;
            const auto &o=t.off;
            const bool good=ok && on && t.otherEnd==1 && t.stage==Complete && t.released && pool.released && !bus.guard.on && !bus.guard.votes && !bus.guard.refused && !o.unequal &&
                bus.revivals==unsigned(hangs) && bus.turns==1 && o.changes==(hangs ? 0u:2u) && !bus.failed && o.state==(hangs ? O::Ended:O::Not) && o.why==(hangs ? O::Hung:O::None);
            if (!good) fprintf(stderr,"a sleep before access %u of %u (tight %u, hangs %u, jump %u): ok %u state %u why %u turns %u revivals %u refused %u unequal %u slept %u changes %u\n",at,many,tight,hangs,jumps,ok,o.state,o.why,bus.turns,
                bus.revivals,bus.guard.refused,o.unequal,bus.slept,o.changes);
            assert(good && (!at || bus.slept));
            // Behind a sleep the next pause is for a comparison; only those near the end have none any more.
            assert(o.relit<=(at ? 1u:0u));
            assert(tight ? o.steady>=1:!o.steady);
            ++all;off+=bus.slept==2;
            if (!tight) {++plain;relit+=o.relit;}
        }
    }
    turnip::failAt=0;
    printf("PASS a machine that sleeps while the GPU may go off: before each access in turn, %u sleeps, in %u the GPU was off, %u comparisons right behind one\n",all-8,off,relit);
    assert(relit>plain/2 && held);
}
// 27.3-1.1.21: a register that is another in the rehearsal, where GX is never off. What the last picture has left in 0x9e0d is nothing, what comes back changes by itself, and what stays another ends it. Then
// 0 and a value by hand begin anew, with a rehearsal.
static void spots() {
    using O=OffState;
    enum Case {Mask,MaskElse,Other,Back,BackLost,Nought,Many,Still,Redo,RedoFast,RedoLasts,RedoLost,RedoBarred,RedoVote,Cases};
    for (unsigned how=0;how<Cases;how++) {
        Pool pool{};
        Bus bus(pool);
        bus.revive=1;bus.most=30000;
        Trial<Bus,Pool> t(bus,pool,images());
        t.route=3;t.acd=AcdWanted;bus.acdTest=1;
        turnip::failAt=turnip::rounds=0;turnip::revives=turnip::dead=0;turnip::why=turnip::Overdue;
        bus.bySelf=true;bus.offWished=300;bus.offTest=1;
        unsigned offs=0,darkAt=0,step=0,at=0,endedAt=0;
        turnip::woken={};turnip::worked={};
        const auto flip=[&] {
            if (how==Mask) bus.regs[0x9e0d]^=1;
            else if (how==MaskElse) bus.regs[0x9e0d]^=0x10001;
            else if (how==Nought) std::swap(bus.regs[0xe11],at);
            else if (how==Many) for (const unsigned reg:{0x9e0a,0x9e22,0x9e23}) bus.regs[reg]^=2;
            else if (how==Back || how==BackLost) bus.regs[0xe11]^=2;
            else bus.regs[0x9e0a]^=2;
        };
        const bool comes=how==Mask || how==Back || how==BackLost || how==Nought || how==Many;
        bus.display=[&] {
            const unsigned n=bus.pauses;
            auto &o=t.off;
            t.showing=o.self<O::Rehearses && n<bus.most-10 ? t.Showing:t.NotShown;t.pictures.count++;
            if (o.state==O::Rehearsal) {
                assert(!bus.dark);
                if (n%5==0) {bus.wr(0x807,bus.regs[0x807]);const unsigned held=t.offAlive();(void)bus.rd(0x6a);if (held==2) t.offDone();}
                // Another behind the third comparison, and as before behind the sixth if it is of that kind.
                if (how==RedoVote && !step && o.compares==3) {++step;(void)bus.rd(0x806);}       // somebody without a vote
                if (how!=RedoLost && how!=RedoVote && (!step || (how==RedoLasts && bus.reopened && step==1)) && o.compares==3) {++step;flip();}
                if (comes && how!=Mask && step==1 && o.compares==6) {++step;flip();}
            }
            if (o.us>=O::least) {
                if (n%3==0 && bus.dark) {bus.wr(0x807,bus.regs[0x807]);++turnip::woken.count;t.offWoke(250,bus.us-darkAt+300,100,200);}
                else if (n%3==1 && bus.collapse()) {++offs;darkAt=bus.us;}
                // It goes on as it did in the rehearsal, more often than it is looked at.
                if ((how==Mask || how==Back) && n%7==0) flip();
                if ((how==BackLost || how==RedoLost) && offs==400 && !bus.reopened) bus.loses=0xe11;
            }
            // By hand, as `sysctl debug.surface_gpu_off=0` and then a value. Without the 0 nothing happens.
            if (how>=Redo && o.state==O::Ended && !endedAt) {endedAt=n;bus.bySelf=false;bus.offWished=301;bus.loses=0;if (how==RedoBarred) bus.offAnswer=O::Died;}
            if (endedAt && n==endedAt+500) {
                assert(o.state==O::Ended && !bus.reopened && !o.us);
                if (how!=RedoLasts && how!=RedoLost && how!=RedoVote) flip();
                bus.zero=true;
                if (how!=RedoFast) bus.offWished=0;
            }
            if (endedAt && n==endedAt+510) {assert(bus.reopened==1 && (how==RedoFast ? o.state==O::Rehearsal:o.state==O::Not && !o.why));bus.offWished=301;}
            if (how!=Still) {turnip::worked.jobs=n/2;turnip::worked.busyUs=n*400;}
            if (n==bus.most-1 && bus.dark) bus.light();
        };
        if (how==Nought) at=0;
        const bool ok=t.run(M7_REQUIRED);
        const auto &o=t.off;
        std::string marks;
        for (const auto &n:bus.notes) marks+=n.first;
        if (getenv("OFF_SHOW")) fprintf(stderr,"spot %u: ok %u self %u state %u why %u offs %u turns %u compares %u unequal %u open %u own %u lasting %u said %zu judged %u reopened %u told %u marks %s at %x end %u\n",how,ok,o.self,o.state,o.why,offs,bus.turns,
            o.compares,o.unequal,o.open,o.own,o.lasting,bus.said.size(),bus.judged,bus.reopened,t.offTold,marks.c_str(),o.unlikeAt,t.otherEnd);
        assert(ok && t.otherEnd==1 && t.released && t.restored && pool.released && !t.drain.why && !bus.guard.on && !bus.guard.votes && !bus.revivals && !bus.failed);
        const bool on=o.self==O::Clean && o.state==O::On && !o.unequal && !o.why && offs>400;
        switch (how) {
        // One line for each change, however often it is looked at.
        case Mask: assert(on && marks=="?+" && bus.said.empty() && bus.own.empty() && !o.own && bus.judged==1 && o.compares>10 && t.offTold==300);break;
        case MaskElse: assert(o.self==O::Unclean && o.why==O::Differs && marks=="-" && !offs && !bus.turns && bus.own.empty() && bus.said[0][0]==(1u<<16|0x9e0d) && bus.said[1][0]==(2u<<16|0x9e0d));break;
        case Other: assert(o.self==O::Unclean && o.why==O::Differs && marks=="-" && !offs && !bus.turns && bus.judged==1 && o.unequal==O::doubtMost+1 && bus.said.size()==2);break;
        case Back: assert(on && marks=="?+" && bus.own.size()==1 && bus.own[0][0]==0xe11 && bus.own[0][1]==2 && bus.judged==1);break;
        // The bit is free, the register is not.
        case BackLost: assert(o.state==O::Ended && o.why==O::Differs && marks=="?-" && bus.own.size()==1 && o.tries==4 && o.unlikeAt==0xe11 && offs>=400);break;
        case Nought: case Many: assert(o.self==O::Unclean && o.why==O::Differs && marks=="-" && !offs && bus.judged==1 && bus.own.size()==(how==Many ? O::ownMost:0u));break;
        // Nobody has drawn since, so nothing is known.
        case Still: assert(o.self==O::Rehearses && o.state==O::Rehearsal && marks.empty() && !bus.judged && o.open==2 && bus.said.size()==2);break;
        case Redo: case RedoFast: case RedoVote: assert(on && !bus.guard.refused && marks=="-?+" && bus.judged==2 && t.offTold==301 && bus.turns==1);break;
        case RedoLasts: assert(o.self==O::Unclean && o.state==O::Ended && o.why==O::Differs && marks=="--" && bus.judged==2 && !offs && bus.reopened==1);break;
        case RedoLost: assert(on && marks=="?-?+" && bus.judged==2 && t.offTold==301 && bus.turns==3);break;
        case RedoBarred: assert(o.state==O::Ended && o.why==O::Died && !offs && bus.judged==2 && !bus.turns);break;
        }
    }
    turnip::failAt=0;OffNote::last={};turnip::worked={};turnip::woken={};
    puts("PASS a register that is another in the rehearsal: the mask of bins is nothing, what comes back changes by itself, what stays or reads nothing ends it, and a 0 by hand begins anew");
}
// What debug.surface_gpu_offstate says of the last ten seconds is of the last ten seconds.
static void lives() {
    OffEffect e;
    unsigned now=0xfff00000u,jobs=0,wakes=0,busy=0;             // the clock goes round in it
    uint64_t rested=0;
    const auto second=[&](unsigned pictures,unsigned offUs,bool counts) {
        for (unsigned i=0;i<10;i++) {
            now+=100000;jobs+=pictures/10;busy+=pictures/10*1000;
            if (offUs) {wakes+=pictures/10;rested+=uint64_t(pictures/10)*offUs;}
            e.live(now,jobs,wakes,rested);assert(!e.look(counts,now,busy,jobs,wakes,rested));
        }
    };
    for (unsigned i=0;i<12;i++) second(200,3000,true);
    assert(e.said==OffEffect::Works && e.percent==60 && e.each==200);
    for (unsigned i=0;i<21;i++) second(200,1000,i%5!=4);        // never ten seconds without a break: the verdict stays, the numbers do not
    assert(e.said==OffEffect::Works && e.percent==20 && e.each==200);
    for (unsigned i=0;i<21;i++) second(200,0,false);            // held on
    assert(e.said==OffEffect::Works && !e.percent && !e.each);
    for (unsigned i=0;i<21;i++) second(200,3000,true);
    assert(e.percent==60);
    for (unsigned i=0;i<60;i++) second(0,0,true);               // a still picture: nothing is known until the next job
    assert(e.percent==60);
    now+=100000;++jobs;++wakes;rested+=60100000;e.live(now,jobs,wakes,rested);
    assert(e.percent>=90 && e.percent<=100);
    puts("PASS how much it is off, of the last ten seconds and not of some before");
}
// Nobody asks for it, and it begins by itself (GpuOff.h, Self), with one new start of the GMU behind the rehearsal. The modes need none.
static void selfs() {
    using O=OffState;
    enum Case {Comes,Full,NoDesktop,Trespass,Moves,Shut,Before,During,Later,Refused,Silent,Mode,Leaves,Lame,Lamer,Cases};
    for (unsigned how=0;how<Cases;how++) {
        Pool pool{};
        Bus bus(pool);
        bus.revive=1;bus.most=12000;
        Trial<Bus,Pool> t(bus,pool,images());
        t.route=3;t.acd=AcdWanted;bus.acdTest=1;
        turnip::failAt=turnip::rounds=0;turnip::revives=turnip::dead=0;turnip::why=turnip::Overdue;
        bus.bySelf=true;bus.offWished=300;
        bus.lame=how==Lame ? 1:how==Lamer ? 99:0;
        if (how>=Lame) bus.most=40000;
        bus.offTest=how==Refused ? 2:how==Silent ? 3:1;
        unsigned offs=0,shown=0,rehearsed=0,cleanAt=0,toggles=0;
        bool before=true, moved=false;
        unsigned darkAt=0;
        turnip::woken={};turnip::worked={};
        bus.display=[&] {
            const unsigned n=bus.pauses;
            auto &o=t.off;
            if (n==1) {
                assert(!t.offTold && !t.offWanted && !o.us && bus.guard.on==OffGate::Open && !bus.offTicks && bus.facts[0]==1);
            }
            // The desktop comes at 500, with a picture every other look.
            if (how!=NoDesktop && n>=500 && n<bus.most-10 && o.self<O::Rehearses) {t.showing=t.Showing;if (n%2) {t.pictures.count++;if (!shown++) cleanAt=bus.us;}}
            else t.showing=t.NotShown;
            if (o.self<O::Rehearses) assert(bus.guard.on==OffGate::Open && !o.holds);
            if (o.self==O::Rehearses && !rehearsed++) assert(bus.us-cleanAt>=O::selfSettled && shown>=O::selfPictures);
            if (how==Before && n==800) {turnip::failAt=1;turnip::rounds=0;}
            if (how==Full && n==300) bus.logFull=true;
            if (o.state==O::Rehearsal) {
                assert(before && !bus.dark);
                // Jobs and their interrupts, so that each gate has somebody. SHUT: the interrupt's never has.
                if (n%5==0) {
                    bus.wr(0x807,bus.regs[0x807]);
                    if (how!=Shut) {const unsigned held=t.offAlive();(void)bus.rd(0x6a);if (held==2) t.offDone();}
                }
                if (how==Trespass && o.compares==3) (void)bus.rd(0x806);
                if (how==Moves && o.compares==3 && !moved) {moved=true;bus.regs[0xe11]^=2;}
            }
            if (o.us>=O::least) {
                before=false;
                // A job behind every third look. The core tells how long it found it waking and how long there had been none (offWoke).
                if (n%3==0 && bus.dark) {bus.wr(0x807,bus.regs[0x807]);++turnip::woken.count;t.offWoke(250,bus.us-darkAt+300,100,200);}
                else if (n%3==1 && bus.collapse()) {++offs;darkAt=bus.us;}
                if (how==During && offs==50) {++offs;turnip::failAt=1;turnip::rounds=0;}
            } else {assert(!bus.dark && !bus.collapse());}
            if (how==Later && n==11000) {assert(offs>100);turnip::failAt=1;turnip::rounds=0;}
            // The performance mode and back, as offWish() tells it.
            if ((how==Mode || how==Full) && o.self==O::Clean && n%50==0) {bus.offWished=bus.offWished ? 0:300;++toggles;}
            // In the middle of a rehearsal too: it ends, and begins anew.
            if (how==Mode && n==4800) {assert(o.state==O::Rehearsal && o.compares>1);bus.offWished=0;}
            if (how==Mode && n==4810) {assert(o.state==O::Not && !o.us && bus.guard.on==OffGate::Open);bus.offWished=300;}
            // Jobs, as a film has them, with four milliseconds and more between them, for the look at what it does.
            turnip::worked.jobs=n/2;turnip::worked.busyUs=n*400;
            if (n==bus.most-1 && bus.dark && how!=Leaves) bus.light();
        };
        const bool ok=t.run(M7_REQUIRED);
        const auto &o=t.off;
        std::string marks;
        for (const auto &n:bus.notes) marks+=n.first;
        if (getenv("OFF_SHOW")) fprintf(stderr,"self %u: ok %u self %u state %u why %u us %u offs %u turns %u revivals %u changes %u compares %u unequal %u refused %u judged %u toggles %u marks %zu end %u drain %u\n",how,ok,o.self,o.state,o.why,
            o.us,offs,bus.turns,bus.revivals,o.changes,o.compares,o.unequal,bus.guard.refused,bus.judged,toggles,marks.size(),t.otherEnd,t.drain.why);
        // With a full journal the end is not what the driver calls complete, and that is all.
        assert(ok==(how!=Full) && t.otherEnd==1 && t.released && t.restored && pool.released && !t.drain.why && bus.failed==unsigned(how==Silent) && bus.facts[1]==bus.turns && bus.facts[2]==bus.turns+bus.revivals);
        assert(bus.turns==(how==Lame ? 2u:how==Lamer ? 4u:how==NoDesktop || how==Trespass || how==Moves || how==Shut || how==Before ? 0u:1u));
        switch (how) {
        case Comes: case Leaves: assert(marks=="?+" && o.self==O::Clean && o.state==O::On && offs>1000 && !o.changes && bus.judged==1 && !bus.revivals && o.effect.said==OffEffect::Works && !o.again && o.effect.percent>20);break;
        // What it says is that it is on, and that is not enough.
        case Lame: assert(o.self==O::Clean && o.state==O::On && o.again==1 && bus.idles==1 && bus.retold==1 && o.effect.nones==1 && o.effect.said==OffEffect::Works && offs>1000);break;
        case Lamer: assert(o.self==O::Clean && o.again==3 && bus.retold==3 && bus.idles>3 && o.effect.said==OffEffect::None && o.effect.percent<5 && o.state==O::On);break;
        case Full: case Mode: assert(o.self==O::Clean && offs>300 && toggles>50 && o.changes>=toggles/2-1 && o.changes<=toggles/2+1 && bus.judged==1 && !bus.revivals && marks.size()>=2*o.changes-1);break;
        case NoDesktop: assert(marks.empty() && o.self==O::Waits && !rehearsed && !offs && !bus.judged);break;
        case Shut: assert(marks.empty() && o.self==O::Rehearses && o.compares==17 && !offs && !bus.judged);break;
        case Trespass: case Moves: assert(marks=="-" && o.self==O::Unclean && o.state==O::Ended && o.why==(how==Moves ? O::Differs:O::NoVote) && !offs && bus.judged==1);break;
        // It hung: whoever was at fault, it stays on, and the GMU does not know of it any more.
        case Before: assert(marks=="-" && bus.revivals==1 && o.why==O::Hung && !rehearsed && !offs && !bus.offTicks && !t.offTold);break;
        case During: case Later: assert(marks=="?-" && bus.revivals==1 && o.why==O::Hung && offs>=50 && !bus.offTicks && !t.offTold && (how!=During || offs==51));break;
        case Refused: case Silent: assert(marks=="?-" && o.state==O::Ended && o.why==(how==Silent ? O::NoAnswer:O::Refused) && !offs && bus.judged==1 && !bus.offTicks);break;
        }
    }
    turnip::failAt=0;OffNote::last={};turnip::worked={};
    puts("PASS a GPU that begins by itself to go off between two pictures: after a clean rehearsal only, never again behind a hang, the modes and a full journal, a GMU that refuses or says nothing, and one that says yes and does nothing");
}
static void nights();
static void spots();
static void lives();
// The whole GPU goes down for a dark display (GpuOff.h, slumber).
static void naps() {
    using O=OffState;
    enum Case {Light,Jobs,Leaves,Lazy,Dead,Once,Asleep,Shy,Trespass,Works,Lit,Off,Other,Former,Cases};
    for (unsigned how=0;how<Cases;how++) {
        Pool pool{};
        Bus bus(pool);
        bus.revive=1;bus.most=8000;
        Trial<Bus,Pool> t(bus,pool,images());
        t.route=3;t.acd=AcdWanted;bus.acdTest=1;
        turnip::failAt=turnip::rounds=0;turnip::revives=turnip::dead=0;turnip::worked={};turnip::shy=how==Shy;turnip::dozing=0;turnip::wish=false;
        bus.offTest=1;bus.lazy=how==Lazy;
        unsigned began=0, slept=0, longestNeed=0;
        bus.display=[&] {
            const unsigned n=bus.pauses;
            // The GMU has been told of the other kind in this start, and has to forget it first: on its own way down it would take the power before it is asked to.
            if (how==Former) {
                if (n==10) bus.offWished=300;
                if (n==200) {assert(t.off.us==300 && t.offTold==300 && bus.turns==1);bus.offWished=0;}
                if (n==210) {assert(!t.off.us && t.offTold==300 && bus.turns==1);bus.offWished=O::slumber;}
                if (n==300) {assert(t.off.us==O::slumber && t.off.state==O::On && !t.offTold && !bus.offTicks && bus.turns==2 && bus.notes.size()==3);bus.dim=true;began=bus.us;}
            } else if (n==10) bus.offWished=O::slumber;
            if (n==100 && how!=Former) {assert(t.off.us==O::slumber && t.off.state==O::On && bus.notes.size()==1 && !bus.nights);bus.dim=how!=Lit;began=bus.us;}
            if (how==Works && n%100==0) turnip::worked.busyUs+=900;
            if (bus.mute && bus.dark) {
                if (!slept) {slept=bus.us;if (began) assert(bus.us-began>=O::slumber && bus.us-began<2100000);}
                // Who comes to a register now gets nothing. The SMMU and the GMU's are there.
                if (how==Trespass) assert(bus.rd(0x806)==~0u);
                assert(bus.guard.on==OffGate::Guarded && turnip::halts);
                assert(bus.told.naps==bus.nights);
                if (how==Light && bus.us-slept>=5000000) bus.dim=false;
                if (how==Asleep && bus.us-slept>=1000000) bus.offWished=0;
                if (how==Dead || how==Once) {bus.revive=7;bus.once=how==Once;bus.dim=false;}
                if (how==Trespass || how==Off || how==Other) turnip::wish=true;
                if (how==Jobs && bus.us-slept>=1000000) {turnip::wish=true;slept=0;began=0;if (longestNeed<t.napNeed) longestNeed=t.napNeed;}
            }
            if (n==6000 && how==Off) bus.offWished=0;
            if (n==6000 && how==Other) bus.offWished=300;
        };
        if (how==Leaves) bus.most=1000;
        if (how==Dead) bus.most=3000;
        const bool ok=t.run(M7_REQUIRED);
        const auto &o=t.off;
        std::string marks;
        for (const auto &n:bus.notes) marks+=n.first;
        if (getenv("OFF_SHOW")) fprintf(stderr,"nap %u: ok %u state %u why %u us %u naps %u ms %u down %u up %u nights %u turns %u revivals %u need %u marks %s refused %u end %u drain %u\n",how,ok,o.state,o.why,o.us,o.naps,o.napMs,
            o.napDown,o.napUp,bus.nights,bus.turns,bus.revivals,t.napNeed,marks.c_str(),bus.guard.refused,t.otherEnd,t.drain.why);
        assert(!bus.mute && bus.guard.votes==0);
        if (how==Dead) {assert(!ok && o.state==O::Ended && o.why==O::Gone && bus.revivals==1 && bus.failed==4 && t.released==pool.released && marks=="?-");continue;}
        assert(ok && t.otherEnd==1 && t.released && pool.released && t.restored && t.stage==Complete && !bus.guard.on && !bus.dark);
        switch (how) {
        case Light: assert(marks=="?+" && o.naps==1 && o.napMs>=5000 && o.napMs<5100 && t.napNeed==2*t.napLeast && turnip::revives==1 && !turnip::blamed && o.napDown && !bus.revivals && !bus.turns);break;
        case Jobs: assert(marks=="?+" && o.naps>=3 && longestNeed>=4*t.napLeast && o.naps==turnip::revives);break;
        case Leaves: assert(marks=="?+" && o.naps==1 && turnip::revives==1);break;
        // It did not sleep by itself: done by force, back at once, and never again.
        case Lazy: assert(marks=="?-" && o.why==O::NoAnswer && bus.nights==1 && turnip::revives==1 && !bus.revivals && o.napMs==0 && o.napWhy==(SleepReply|1u<<8));break;
        // It does not come back at first, and then as after a hang.
        case Once: assert((t.revival.why==Trial<Bus,Pool>::Revival::Power) && marks=="?-" && o.why==O::NoAnswer && bus.nights==1 && bus.revivals==1 && turnip::revives==1 && o.napWhy>>12);break;
        // Switched off while it sleeps.
        case Asleep: assert(marks=="?+" && o.state==O::Not && !o.us && o.naps==1 && o.napMs>=1000 && o.napMs<1100);break;
        case Shy: case Works: case Lit: assert(marks=="?+" && !bus.nights && !o.naps);break;
        case Trespass: assert(marks=="?-" && o.why==O::NoVote && bus.guard.refused && bus.nights==1);break;
        case Off: assert(marks=="?+" && o.state==O::Not && o.naps>1);break;
        case Former: assert(marks=="?+?+" && o.naps>=1 && bus.turns==2 && !bus.failed && o.state==O::On);break;
        case Other: assert(marks.substr(0,3)=="?+?" && o.state==O::Trying && bus.offTicks==5760 && bus.turns==1 && o.naps>1);break;
        }
    }
    turnip::shy=turnip::wish=false;turnip::dozing=0;turnip::worked={};
    puts("PASS a GPU that goes down for a dark display: who wakes it, a GMU that does not sleep or does not come back, no look at it meanwhile");
}
// 27.3-1.1.20: one rule for both. Lit, it goes off between two pictures; dark, all of it goes down when nobody has a job, and behind that it goes off between two pictures again.
static void nights() {
    using O=OffState;
    enum Case {Light,Jobs,Leaves,Asleep,Switched,Lazy,Once,Dead,Stale,Keeps,Cases};
    for (unsigned how=0;how<Cases;how++) {
        Pool pool{};
        Bus bus(pool);
        bus.revive=1;bus.most=8000;bus.stale=how==Stale;bus.keeps=how==Keeps;
        Trial<Bus,Pool> t(bus,pool,images());
        t.route=3;t.acd=AcdWanted;bus.acdTest=1;
        turnip::failAt=turnip::rounds=0;turnip::revives=turnip::dead=0;turnip::worked={};turnip::woken={};turnip::shy=false;turnip::dozing=0;turnip::wish=false;
        bus.offTest=1;bus.lazy=how==Lazy;bus.darks=how!=Switched;
        unsigned began=0,slept=0,offs=0,before=0,behind=0;
        bus.display=[&] {
            const unsigned n=bus.pauses;
            if (n==10) bus.offWished=300;
            if (bus.mute) {
                if (!bus.dark) return;
                if (!slept) {slept=bus.us;assert(bus.us-began>=t.napLeast-400000);before=offs;}
                assert(bus.guard.on==OffGate::Guarded && turnip::halts && !bus.offTicks);      // the GMU is in reset, and has forgotten everything
                if ((how==Light || how==Lazy || how==Stale) && bus.us-slept>=3000000) bus.dim=false;
                if (how==Asleep && bus.us-slept>=1000000) bus.offWished=0;
                if (how==Jobs && bus.us-slept>=1000000) {turnip::wish=true;slept=0;began=bus.us-t.napNeed;}
                if (how==Once || how==Dead) {bus.revive=7;bus.once=how==Once;bus.dim=false;}
                return;
            }
            // Jobs while it is lit, and it goes off between them.
            if (bus.dark && !bus.dim) {bus.wr(0x807,bus.regs[0x807]);turnip::worked.busyUs+=300;}
            else if (bus.guard.on==OffGate::Guarded && bus.collapse()) {++offs;behind+=bus.nights!=0;}
            if (n==500) {assert(t.off.us==300 && t.off.state==O::On && offs>50 && bus.turns==1 && !bus.nights);bus.dim=true;began=bus.us;}
            if ((how==Lazy || how==Keeps) && bus.nights && n==3000) bus.dim=false;              // dark for a while longer, and it is not tried again
            if (bus.dim && bus.dark) return;
            if (n==bus.most-1 && bus.dark) bus.light();
        };
        if (how==Leaves) bus.most=1500;
        if (how==Dead) bus.most=3000;
        const bool ok=t.run(M7_REQUIRED);
        const auto &o=t.off;
        std::string marks;
        for (const auto &n:bus.notes) marks+=n.first;
        if (getenv("OFF_SHOW")) fprintf(stderr,"night %u: ok %u state %u why %u naps %u ms %u nights %u turns %u revivals %u failed %u offs %u before %u behind %u told %u marks %s end %u drain %u\n",how,ok,o.state,o.why,o.naps,o.napMs,bus.nights,bus.turns,
            bus.revivals,bus.failed,offs,before,behind,t.offTold,marks.c_str(),t.otherEnd,t.drain.why);
        assert(!bus.mute && !bus.guard.votes);
        if (how==Dead) {assert(!ok && o.why==O::Gone && bus.revivals==1 && bus.failed==4 && marks=="?-");continue;}
        assert(ok && t.otherEnd==1 && t.released && pool.released && t.restored && !t.drain.why && !bus.guard.on && !bus.dark);
        switch (how) {
        case Light: case Stale: assert(marks=="?+" && o.naps==1 && o.napMs>=3000 && o.napMs<3200 && o.state==O::On && t.offTold==300 && behind>100 && bus.turns==1 && !bus.revivals && !o.unequal && !o.napWhy && t.offNights &&
            bus.nightDrains.empty() && t.napDrain.cxLatch==3 && t.napDrain.idle==3 && t.napDrain.initialAck==(how==Stale ? 3u:0u));break;
        // GX was held by somebody until the end of the patience. It is held again, done as in a recovery, and the journal has all of it.
        case Keeps: assert(marks=="?+" && o.state==O::On && !o.why && o.napWhy==(GmuIdle|1u<<8) && bus.nights==1 && bus.badNights==1 && bus.nightDrains.size()==1 && bus.nightDrains[0].why==GmuIdle && !t.offNights && behind>100 && !bus.revivals &&
            t.offTold==300);break;
        case Jobs: assert(marks=="?+" && o.naps>=3 && o.naps==turnip::revives-1 && t.offTold==300 && behind && bus.turns==1 && !bus.revivals);break;
        case Leaves: assert(marks=="?+" && o.naps==1 && bus.turns==1);break;
        case Asleep: assert(marks=="?+" && o.state==O::Not && o.naps==1 && !bus.revivals);break;          // held on behind it
        case Switched: assert(marks=="?+" && !o.naps && !bus.nights && offs>50);break;                     // GX alone rests
        case Lazy: assert(marks=="?+" && o.state==O::On && !o.why && o.napWhy && bus.nights==1 && bus.badNights==1 && behind>100 && !bus.revivals && t.offTold==300);break;     // the dark is left alone, and no more
        case Once: assert(marks=="?-" && o.why==O::NoAnswer && bus.badNights==1 && bus.revivals==1 && !bus.offTicks);break;
        }
    }
    turnip::wish=false;turnip::dozing=0;turnip::worked={};turnip::woken={};
    // The display goes dark and the machine falls asleep a few seconds later: every processor stands still before any access to a register on the way down, and goes on behind it. JUMPS: as if the time had passed
    // for the kernel's clock as well, and then an answer may seem to be late, but the GPU is there.
    unsigned asleep=0;
    for (unsigned jumps:{0u,58000000u}) for (unsigned at=1;;at+=jumps ? 9:1) {
        Pool pool{};
        Bus bus(pool);
        bus.revive=1;bus.most=1100;bus.nightFreeze=at;bus.jumps=jumps;
        Trial<Bus,Pool> t(bus,pool,images());
        t.route=3;t.acd=AcdWanted;bus.acdTest=1;
        turnip::failAt=turnip::rounds=0;turnip::revives=turnip::dead=0;turnip::worked={};turnip::woken={};turnip::shy=false;turnip::dozing=0;turnip::wish=false;
        bus.offTest=1;
        unsigned slept=0,behind=0;
        bus.display=[&] {
            const unsigned n=bus.pauses;
            if (n==10) bus.offWished=300;
            if (bus.mute) {if (bus.dark && !slept) slept=1+bus.us;if (slept && bus.us+1-slept>=1000000) bus.dim=false;return;}
            if (bus.nights && !bus.dim) bus.nightFreeze=0;
            if (bus.nights && n>900) bus.dim=false;
            if (bus.dark && !bus.dim) {bus.wr(0x807,bus.regs[0x807]);turnip::worked.busyUs+=300;}
            else if (bus.guard.on==OffGate::Guarded && bus.collapse()) behind+=bus.nights!=0;
            if (n==200) bus.dim=true;
            if (n==bus.most-1 && bus.dark) bus.light();
        };
        const bool ok=t.run(M7_REQUIRED);
        const auto &o=t.off;
        if (!bus.slept || !bus.sleptMute) {assert(at>20 && ok);break;}        // it was down already
        ++asleep;
        const bool good=ok && o.state==O::On && !o.why && bus.nights && !bus.revivals && !bus.guard.refused && behind && t.offTold==300 && (jumps || (!o.napWhy && t.offNights));
        if (!good) fprintf(stderr,"a sleep before access %u of the way down, jump %u: ok %u state %u why %u napwhy %x nights %u revivals %u refused %u behind %u told %u\n",at,jumps,ok,o.state,o.why,o.napWhy,bus.nights,bus.revivals,
            bus.guard.refused,behind,t.offTold);
        assert(good);
    }
    turnip::dozing=0;turnip::worked={};
    printf("PASS one rule for a lit and a dark display: between two pictures, then all of it, and between two pictures again; and %u sleeps of the machine on the way down\n",asleep);
}
// The display's thread, SurfaceScanout.h over the Broker, whose gate is turnipShow()'s.
static void desktop() {
    // The commands that copy a frame, word for word those of 27.3-0.0.23, which the older routes' copy had proven on the Surface.
    {
        static const unsigned known[]={
            0x70970001,0x8000001,0x70268000,0x70460001,0x19,0x70460001,0x18,0x70460001,0x33,0x70268000,0x48ab1f01,0x3f,0x70268000,
            0x48ab0201,0x0,0x48b18201,0x4,0x40b18301,0x0,0x4088f101,0x1,0x488c3401,0x0,0x48b2d101,0x0,0x4088e501,0xcc900db0,0x488c0101,
            0x0,0x408c0001,0xf03000,0x40850001,0xf03000,0x48b2d201,0x20000000,0x40a9bf01,0xf180,0x408c1704,0x30,0x17000000,0x0,0xb4,
            0x48b2c085,0x500030,0x3c00b40,0x19000000,0x0,0x16800,0x48850104,0x0,0xb3f00,0x0,0x77f00,0x40850502,0x0,0x77f0b3f,0x70268000,
            0x702c0001,0x3,0x70460001,0x21,0x70268000,0x70460001,0x31,0x70928000,0x70268000};
        unsigned now[turnip::CheckWords];
        const unsigned n=turnip::frameWords(now,turnip::CheckWords,0x19000000,0x17000000,panelWidth,panelHeight,packedRow,cacheControl);
        assert(n==sizeof(known)/4 && !memcmp(now,known,sizeof(known)));
    }
    // LOSE: the GPU is lost under a copy. STUCK: the service ends while a copy never does.
    for (const unsigned how:{0u,1u,2u}) {
        const bool lose=how==1,stuck=how==2;
        Pool pool{};
        Bus bus(pool);
        bus.screen=true;
        Trial<Bus,Pool> t(bus,pool,images());
        turnip::failAt=turnip::answer=turnip::openCode=turnip::askedCount=turnip::whose=0;turnip::there=1;
        auto &b=bus.bridge;
        const auto log=std::make_unique<PresentationLog::Data>();
        *log={};
        b.trace.data=log.get();
        auto &view=log->view;
        static unsigned posted,slot,flips,clock,restores;
        static bool latch,plane;
        posted=slot=flips=restores=0;clock=1000;latch=plane=false;
        b.console=0xb0000000;b.slots=0x94020000;
        b.dpu.board=&bus;b.dpu.base=0x94020000;
        b.dpu.post=[](void *,unsigned n) {assert(!latch && n!=slot);slot=n;++posted;latch=true;return true;};
        b.dpu.retire=[](void *,bool wait) {if (wait) latch=false;return latch ? 0:1;};
        b.dpu.flip=[](void *,unsigned n) {assert(!latch && !n);slot=0;++flips;return true;};
        // What DisplayBoard.h's does: the picture on the panel, for the CPU. Until 27.3-0.1.1 this stood in for it with nothing, and that it
        // could not run on the Surface went unnoticed.
        static unsigned recovered;
        static uint8_t scanned[3];
        recovered=0;
        b.dpu.recover=[](void *,unsigned n,uint8_t *dst) {assert(n==slot && n && n<3 && dst);++recovered;memset(dst,scanned[n],panelBytes);};
        // While the hardware is given back it is not free, though nobody uses it any more: the service must not begin anew.
        b.dpu.restore=[](void *context) {auto &b=static_cast<Bus *>(context)->bridge;assert(!Broker::read(b.dpu.enabled) && !b.unused());++restores;slot=0;return true;};
        b.dpu.pointer=[](void *,const uint8_t *,int,int,unsigned,unsigned,bool) {return plane;};
        b.trace.stamp=[] {return ++clock;};
        // The display's thread sleeps. BUSY: a program has the GPU for so many microseconds more, with the copy behind it.
        static unsigned busy,slept;
        busy=slept=0;
        b.rest=[](unsigned us) {
            clock+=us;slept+=us;
            if (busy && busy<=us) turnip::there=1;
            busy-=busy<us ? busy:us;
            if (!busy) latch=false;
        };
        std::vector<uint8_t> picture(panelBytes,7),desktop(panelBytes),output(panelBytes),glyphs(SurfaceScanout::cursorBytes),arrow(32*32*4,255);
        SurfaceScanout scan{};
        scan.width=panelWidth;scan.height=panelHeight;scan.row=packedRow;
        scan.desktop=desktop.data();scan.output=output.data();scan.cursor=glyphs.data();scan.broker=&b;
        static int held;
        held=0;
        SurfaceScanout::Pixels frame{nullptr,packedRow,panelWidth,panelHeight},pointer{arrow.data(),128,32,32};
        frame.source.memory=&held;frame.source.offset=4096;frame.source.layout=2;
        frame.source.hold=[](void *p) {++*static_cast<int *>(p);return true;};
        frame.source.drop=[](void *p) {--*static_cast<int *>(p);};
        const auto shows=[&](const SurfaceScanout::Pixels *cursor=nullptr) {
            const bool queued=scan.presentQueued(frame,cursor);
            auto one=frame;
            if (!queued) {b.finishNative();one.bytes=picture.data();}
            scan.present(&one,cursor,40,40,queued);
            return queued;
        };
        unsigned step=0;
        bus.display=[&] {
            switch (step++) {
            case 0:
                // Dark: nothing is opened, and a frame is the CPU's, with the pointer it draws.
                assert(t.showing==t.NotShown && !shows(&pointer) && output[0]==7 && output[41*packedRow+41*4]==255 && !posted);
                bus.isLit=true;b.powered(true,true);Broker::store(b.dpu.enabled,2);plane=true;
                break;
            case 1:
                assert(t.showing==t.Showing && bus.shows==1 && turnip::shownAt==0x94020000 && b.nativeReady() && !b.p.error);
                // The next frame is the GPU's; nobody waits, and it is on the way to picture 1.
                picture.assign(panelBytes,9);
                assert(shows() && turnip::askedCount==1 && turnip::asked[0]==1 && view.scan==1 && !posted && output[0]==7 && b.nativePending());
                // 27.3-1.1.7 (GpuEase.h): one that is more than any of late calls the service's thread, once, while it is still being made; and its end is noted.
                turnip::hurried=0;t.pictures.told(3,572000,0,8352,m7::Pictures::Low,2000,false);t.pictures.last=1;turnip::worked.busyUs=6300;
                assert(b.turnNative() && !posted && !turnip::hurried);
                turnip::worked.busyUs=6400;
                assert(b.turnNative() && !posted && turnip::hurried==1 && t.pictures.alarm);
                assert(b.turnNative() && turnip::hurried==1);
                turnip::there=1;
                assert(b.turnNative() && posted==1 && slot==1 && latch && !view.scan && b.dpu.slot==1);
                // A frame before that one is on the panel waits for it, held; then it goes to picture 2.
                assert(shows() && view.next.memory && held==1 && turnip::askedCount==1);
                assert(b.turnNative() && turnip::askedCount==1);
                latch=false;
                assert(b.turnNative() && !view.next.memory && !held && turnip::askedCount==2 && turnip::asked[1]==2 && b.p.confirmed==1);
                turnip::there=1;
                assert(b.turnNative() && posted==2 && slot==2);
                latch=false;
                assert(!b.turnNative() && b.p.confirmed==2 && !b.nativePending());
                // One that comes while the copy before it runs is not begun before that has ended and is on the panel.
                assert(shows() && turnip::askedCount==3 && shows() && held==1);
                assert(b.turnNative() && turnip::askedCount==3 && view.scan==1 && held==1);
                turnip::there=1;
                assert(b.turnNative() && turnip::askedCount==3 && latch);
                latch=false;
                assert(b.turnNative() && turnip::askedCount==4 && !held);
                turnip::there=1;
                assert(b.turnNative());
                latch=false;
                assert(!b.turnNative() && b.p.confirmed==4 && !b.nativePending());
                break;
            case 2:
                // The pointer has a plane of its own.
                scan.present(nullptr,&pointer,60,60);
                assert(scan.hwCursor && shows());
                // One that takes long is written down once, with who has the GPU when that is noticed, and counted when it ends.
                assert(!t.longCount && !turnip::whose);
                bus.us+=49000;
                assert(b.turnNative() && !turnip::whose);
                bus.us+=2000;
                assert(b.turnNative() && turnip::whose==1 && !t.longCount);
                bus.us+=30000;
                assert(b.turnNative() && turnip::whose==1);
                turnip::there=1;latch=false;
                (void)b.turnNative();latch=false;(void)b.turnNative();
                assert(t.longCount==1 && t.longs[0].us>=81000 && t.longs[0].us<82000 && !strncmp(t.longs[0].who,"Safari[852] for",15));
                break;
            case 3:
                // A surface the core does not know: this frame is the CPU's, on the console, and the one after it the GPU's again.
                turnip::answer=turnip::ShowRefused;
                picture.assign(panelBytes,11);
                assert(!shows() && output[0]==11 && flips==1 && !slot && !b.dpu.slot && !b.p.error);
                turnip::answer=0;
                assert(shows() && turnip::asked[(turnip::askedCount-1)&3]==1 && !turnip::besideX && !turnip::besideY);
                if (!lose) {
                    // The picture beside its place, when it is asked for, by the time; and at its place again with the next frame after that is taken back.
                    for (const unsigned on:{1u,0u}) {
                        turnip::there=1;(void)b.turnNative();latch=false;(void)b.turnNative();
                        int right=0,down=0;
                        b.shift.on=on;bus.wall=1767340000+180*on;
                        if (on) PanelShift::place(unsigned(bus.wall/180%49),right,down);
                        assert(shows() && turnip::besideX==right && turnip::besideY==down && (right || down || !on));
                        turnip::there=1;assert(b.turnNative() && b.shift.posted==slot && b.shift.right()==right && b.shift.down()==down);latch=false;(void)b.turnNative();
                    }
                    // 27.3-1.1.4: a smaller picture, and the panel's own again. The GPU hears its size and place, and the pointer goes along with it.
                    {
                        turnip::there=1;(void)b.turnNative();latch=false;(void)b.turnNative();
                        const auto before=frame;
                        frame.w=2868;frame.h=1792;frame.stride=11520;
                        auto &f=frame.source;
                        f.width=2868;f.height=1792;f.row=11520;
                        scan.coming=surface6::FramePlace::middle(2868,1792,panelWidth,panelHeight,{6,128,2868,1792});
                        f.left=unsigned(scan.coming.left);f.top=unsigned(scan.coming.top);f.shownWidth=2868;f.shownHeight=1792;
                        assert(shows(&pointer) && turnip::placedIs.width==2868 && turnip::placedIs.height==1792 && turnip::placedIs.row==11520 &&
                               turnip::placedIs.left==6 && turnip::placedIs.top==64 && turnip::placedIs.shownWidth==2868 && turnip::placedIs.shownHeight==1792 && scan.x==40 && scan.y==40-64);
                        turnip::there=1;(void)b.turnNative();latch=false;(void)b.turnNative();
                        scan.moveCursor(6,128,true);
                        assert(scan.x==6 && scan.y==64);
                        frame=before;scan.coming={};
                        assert(shows() && !turnip::placedIs.width && scan.x==6 && scan.y==128);
                        turnip::there=1;(void)b.turnNative();latch=false;(void)b.turnNative();
                    }
                    turnip::there=0;assert(shows());
                    // A program has the GPU for two seconds, and the desktop changes three times meanwhile. The third frame waits as long,
                    // and is the GPU's like the others: nobody takes the GPU for lost, and the display's pictures stay in use.
                    turnip::there=1;(void)b.turnNative();latch=false;(void)b.turnNative();
                    assert(b.dpu.slot && !b.nativePending() && !recovered);
                    const unsigned taken=turnip::askedCount,off=flips;
                    turnip::there=0;
                    assert(shows() && shows() && held==1 && turnip::askedCount==taken+1);
                    busy=2000000;slept=0;
                    assert(shows() && slept>=2000000 && slept<2050000 && turnip::askedCount==taken+2 && held==1);
                    assert(!b.p.error && !t.showLost && !recovered && flips==off && b.nativeReady());
                    while (b.nativePending()) {turnip::there=1;latch=false;(void)b.turnNative();}
                    // A panel that takes no flip is another matter: its pictures are given up, and the CPU shows the frame.
                    turnip::there=0;
                    assert(shows() && shows());
                    turnip::there=1;slept=0;
                    assert(b.turnNative() && latch);
                    scanned[1]=scanned[2]=21;
                    picture.assign(panelBytes,14);
                    b.rest=[](unsigned us) {clock+=us;slept+=us;};
                    assert(!shows() && slept>=100000 && slept<250000 && output[0]==14);
                    latch=false;
                    b.rest=[](unsigned us) {
                        clock+=us;slept+=us;
                        if (busy && busy<=us) turnip::there=1;
                        busy-=busy<us ? busy:us;
                        if (!busy) latch=false;
                    };
                    Broker::store(b.dpu.enabled,2);
                    recovered=0;
                    // The screen put out, and given up, while it shows a picture of the GPU's: the CPU goes on from that picture.
                    for (const bool dark:{true,false}) {
                        Broker::store(b.dpu.enabled,2);
                        turnip::there=0;
                        assert(shows());
                        turnip::there=1;
                        assert(b.turnNative());
                        latch=false;
                        (void)b.turnNative();
                        assert(b.dpu.slot && slot==b.dpu.slot);
                        scanned[slot]=uint8_t(30+dark);
                        const unsigned before=recovered;
                        if (dark) {
                            scan.goOut();
                            assert(recovered==before+1 && !output[0] && !output[panelBytes-1]);
                            scan.comeBack();
                            assert(recovered==before+1 && output[panelBytes-1]==31);
                        } else {
                            scan.leaveHardware();
                            assert(recovered==before+1);
                        }
                        assert(output[0]==30+dark && !Broker::read(b.dpu.enabled) && !b.dpu.slot && !b.p.error);
                    }
                    Broker::store(b.dpu.enabled,2);
                    turnip::there=0;
                    assert(shows());
                    // A frame for the CPU behind a copy that has to wait two seconds: that wait ends with the copy, not before.
                    bus.waits=0;bus.busyFor=2000;
                    frame.source.layout=3;
                    picture.assign(panelBytes,15);
                    assert(!shows() && bus.waits==2000 && output[0]==15 && !b.p.error && !t.showLost);
                    frame.source.layout=2;bus.busyFor=3;
                    assert(shows());
                    // One in a layout that only the CPU reads, behind a copy that still runs: that one ends first, and does not come
                    // up later over the new one.
                    const unsigned before=posted,over=flips;
                    bus.waits=0;
                    frame.source.layout=3;
                    picture.assign(panelBytes,12);
                    assert(!shows() && bus.waits==3 && posted==before+1 && !view.scan && !b.nativePending() && output[0]==12 && flips==over+1 && !b.dpu.slot);
                    frame.source.layout=2;
                    // Dark, no frame is the GPU's.
                    b.powered(true,false);
                    const unsigned asked=turnip::askedCount;
                    assert(b.dark() && !b.nativeReady() && !shows() && turnip::askedCount==asked);
                    b.powered(true,true);
                    Broker::store(b.dpu.enabled,2);
                    assert(shows());
                }
                if (lose) {
                    // The GPU is lost under a copy: from here on the CPU copies, and nothing waits for the GPU.
                    turnip::there=-1;
                    assert(!b.turnNative() || b.p.error==60);
                    assert(b.p.error==60 && Broker::read(b.state)==Broker::Failed && t.showLost==1);
                    picture.assign(panelBytes,13);
                    assert(!shows() && output[0]==13 && !shows(&pointer));
                } else if (stuck) {
                    if (!view.scan) {turnip::there=1;while (b.nativePending()) {latch=false;(void)b.turnNative();}turnip::there=0;assert(shows());}
                    turnip::there=0;bus.busyFor=0;
                    assert(view.scan && !b.p.error);
                } else turnip::there=1;
                break;
            }
        };
        assert(t.run(M7_REQUIRED));
        // The end: the display's side first, then the core.
        assert(step>4 && t.showing==t.Tried && turnip::stops==1 && !b.trace.data->gate && !b.context);
        assert(Broker::read(b.state)==(lose ? Broker::Failed:Broker::Closed) && !held && t.released && t.otherEnd==1);
        assert((how || restores>=2) && !Broker::read(b.dpu.leaving) && b.unused()==!Broker::read(b.dpu.enabled));
        // A second is what the end of the service gives a copy.
        assert(!t.showLost==!how && (!stuck || (b.p.error==60 && bus.pauses>=1000 && bus.pauses<1100)));
    }
    // Where the pictures cannot be the GPU's, nothing is opened.
    {
        Pool pool{};
        Bus bus(pool);
        bus.screen=bus.isLit=true;bus.bridge.console=0xb0000000;bus.bridge.dpu.base=0x94020000;
        Trial<Bus,Pool> t(bus,pool,images());
        const auto log=std::make_unique<PresentationLog::Data>();
        *log={};
        bus.bridge.trace.data=log.get();
        Broker::store(bus.bridge.dpu.enabled,2);
        turnip::openCode=0xe00002bd;
        assert(t.run(M7_REQUIRED) && t.showing==t.Tried && t.showCode==0xe00002bd && bus.shows==1 && Broker::read(bus.bridge.state)==Broker::Cold);
        turnip::openCode=0;
    }
    puts("PASS the desktop: the copy's commands, two pictures in turn, a frame that waits, the CPU's way and back, a lost GPU");
}
int main(int argc,char **argv) {
    if (argc==4) {
        micro=file(argv[1],117596); mainSQ=file(argv[2],119828);auxAQ=file(argv[3],31940);
    } else {assert(argc==1);synthetic();}
    assert(images().valid());
    votesCheck();
    core();
    recovery();
    offs();
    sleeps();
    selfs();
    naps();
    nights();
    spots();
    lives();
    desktop();
    // 27.3-0.0.3: the adaptive clock. Firmware that refuses it still gives a GPU;
    // firmware that does not answer gives none, and everything is put back.
    for (unsigned test:{1u,2u,3u,4u}) {
        Pool pool{};
        Bus bus(pool);
        bus.acdTest=test;
        Trial<Bus,Pool> t(bus,pool,images());
        t.acd=AcdWanted;
        const bool ok=t.run(M7_REQUIRED);
        assert(ok==(test!=4) && t.acd==(test==1 ? AcdOn:AcdRefused) && t.acdAcks==(test==1 ? 2u:test>2 ? 1u:0u));
        assert(bus.acdSeen==(test==2 ? 1u:2u) && (test==4 || t.acks==6+t.acdAcks) && t.released && t.restored);
    }
    puts("PASS adaptive clock sent between the tables and the core, a refusal survived, no answer ends the start");
    // A GMU that something else has used since the power came on is left alone.
    for (unsigned word:{0x1f81cu,0x1f980u}) {
        Pool pool{};
        Bus bus(pool);
        bus.regs[word]=1;
        Trial<Bus,Pool> t(bus,pool,images());
        assert(!t.run(M7_REQUIRED) && !t.accepted && t.stopped==Ownership && !t.firmware && !bus.requests && t.released && t.restored);
    }
    for (unsigned i=0;i<Last;i++) check(Fault(i));
    for (unsigned i=0;i<Modes;i++) check(Good,M7_REQUIRED,ClockMode(i));
    assert(M7Platform(0x100ff,2)==M7_SURFACE_EL2 && !M7Platform(0x100ff,1));
    for (unsigned i=0;i<32;i++) assert(!M7Platform(0x100ff^(1u<<i),2));
    for (unsigned i=0;i<32;i++) check(Good,M7_REQUIRED^(1u<<i));
    check(Good,(M7_REQUIRED&0xffffu)|((M7_TAG>>16)-1)<<16);     // the loader of the version before
    for (unsigned i:{1u,2u,48u,49u,50u,51u}) {
        micro[i]^=1;
        assert(!images().valid());
        micro[i]^=1;
    }
    unsigned base[4096]{};
    Queue q;
    q.init(base);base[17]=1024;
    assert(!q.send(base,15,base,1));
    base[29]=1024;
    assert(q.response(base,1,0,base[29])<0);
    printf("PASS the start and the way back: %u failures, %u ways the hardware may answer, 33 evidence mismatches\n",Last-1,unsigned(Modes));
}

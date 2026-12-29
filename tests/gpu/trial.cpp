// SPDX-License-Identifier: MIT
// Host-only bus with independent hardware mailboxes. Never map physical memory.
#define SURFACE_M7 1
#define M6_TABLET 1
#include "../../drivers/display/SurfaceScanout.h"
#if defined(M7_LOCAL_IMAGES)
#include "GpuImages.h"
#else
// Only for the host state-machine tests without local shader assets. No
// rasterizer or shader is emulated. The release tests use the signed-off IB.
namespace m7 {
static unsigned snapTriangle[1371]{},snapWindow[3977]{},snapLayer[6348]{},snapProgram[8012]{};
struct HostTemplate {
    // The words that name a block's own tables, its constants and its source.
    static void addresses(unsigned *block,unsigned self,unsigned at) {
        block[self]=at+4032;block[self+6]=at+4416;
        block[1008]=block[1104]=0x10080000;block[1106]=0x11000000;
    }
    HostTemplate() {
        auto *r=snapTriangle+1080;
        r[4]=0x70bf8003;r[5]=0x1002c000;r[7]=1080;
        r[18]=r[25]=0x1003b0c0;r[30]=0x1003b040;
        r[20]=r[27]=r[32]=0x5ab11ead;
        for (unsigned i=0;i<4;i++) {
            auto *pass=snapLayer+1235*i+1200;
            memcpy(pass,r,35*4);pass[5]=0x10064000+i*32768;pass[7]=994;
            addresses(pass-1200,700,0x10064000+i*32768);
        }
        for (unsigned i=0;i<4;i++) {
            auto *pass=snapProgram+1235*i+1200;
            memcpy(pass,r,35*4);pass[5]=0x10094000+i*49152;pass[7]=996;
            addresses(pass-1200,702,0x10094000+i*49152);
        }
        for (unsigned i=0;i<3;i++) {
            auto *win=snapWindow+1219*i+1184;
            memcpy(win,r,35*4);win[5]=0x1004c000+i*32768;win[7]=1084;
        }
    }
} hostTemplate;
}
#endif
#include "../../drivers/gpu/GpuTrial.h"
#include "../../drivers/gpu/NativeService.h"
#include "../../drivers/gpu/GpuScale.h"
#include "client_mock.h"
#include <array>
#include <cassert>
#include <cstdio>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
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

enum Fault {Good,FileExists,NoMemory,BadPage,WrongDb,NoClock,NoLock,Busy,AlreadyMapped,
            UnknownStream,SmmuSync,NoInit,HfiTimeout,BadAck,GmuError,NoGx,Occupied,QueueStall,
            NoFence,BadFill,Overflow,FaultStatus,StopFail,LostLog,ExtendedId,WrongClass,
            CpStuck,SlumberFailed,PendingInterrupt,MaskedIrq,RestoreLost,StaleBank,
            CxoOff,CxoMissing,RsOff,CbOff,WrongPll,LostClock,WrongTcm,WrongVersion,
            PendingHfi,TableLost,ArmLost,FirmwareFault,HfiInitStall,QueueError,Watchdog,
            GxStall,Permission,AddressHigh,AddressUnstable,BothFaults,PreexistingFault,
            PageChanged,SlumberFault,QueueFault,BadFsr,WrongId,StaleSequence,ShortReply,
            TruncatedReply,OversizedReply,BadRxIndex,ReplyLogLost,UnknownMode,
            BusStall,HighBase,NoSqe,InitBusy,FillBusy,DirtyPixels,DirtyFence,FenceOverflow,
            FenceChanged,FillStall,FillFault,WrongLevel,WrongGeometry,WrongMmu,NoPlatform,
            ActiveSqe,ReservedRing,ProtectedRange,ProtectedControl,ModeDenied,ModeLost,
            ModeChanged,RegionChanged,ModeFault,InitLogLost,ModeLogLost,CpSetupLost,
            SqeStopLost,LostReadback,IdleStuck,StaleHalt,ClientTimeout,ArbTimeout,ClearTimeout,
            CounterHeld,BusyAfterSleep,GxOn,InvalidGx,TransientOff,MaskLost,ControlLost,RouteLost,
            SyncLost,ReleaseLost,ClockUndoLost,DrainLogLost,BlitStall,BlitFault,PipeFault,BlitBusy,NoProgress,
            BlitNoFence,BadRect,BadTexture,BadAlpha,BadDesktop,SourceLost,BlitOverflow,
            BlitUnderflow,BlitClobber,BlitStampLost,RasterLogLost,MissingRb,CacheLost,
            ApertureBusy,ApertureLost,LostLimit,LimitAndFault,ZeroTiles,DirtyMismatch,LostRetryFence,
            MismatchFault,TriangleBR,TriangleBV,TriangleWrong,TriangleSource,TriangleGuard,
            TriangleMissing,TriangleStall,TriangleLog,StreamWrong,StreamFence,StreamStall,StreamLog,ProbeMissing,ProbeExtra,ProbeWrong,ProbeGuard,ProbeFence,
            GxTimeout,GxReadFault,GxReqHeld,GxAckHeld,GxClearFault,GxBusy,CxNoLatch,CxTaken,Reacquired,LatePartial,PostFault,Last};
enum ClockMode {Echo,SurfaceR1,NoCOn,ExistingPll,SurfaceR2,SurfaceR4,AlreadyNormal,SlowStop,Ifpc,AckAfterDrop,RearmAck,Primed,IdleHigh,Hidden,Moving,NoLayer,Unconsumed,SurfaceR7,Undeclared,LongSession};
struct Pool {
    static constexpr uint64_t base=0x910000000ull;
    // The window of the native route has a pool of its own, elsewhere.
    uint64_t origin=base;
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
    uint64_t phys(unsigned off) {return fault==BadPage && off==0x2000 ? 1 : origin+off;}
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
        const uint64_t pa=desc&0xffffff000ull;
        if (pa>=fixture::Caller::base && pa<base) return static_cast<unsigned *>(fixture::caller.host(pa+va%page));
        return static_cast<unsigned *>(ptr((desc&~0xfffull)-base+(va%page)));
    }
};

struct Bus {
    Pool &pool;
    Fault fault;
    std::map<unsigned,unsigned> clocks,regs,mm;
    unsigned us=0, stages=0, requests=0, writes=0, last=0, gates=0, arms=0;
    unsigned traps=0, farReads=0, replies=0;
    unsigned transitions=0, samples=0, fills=0;
    unsigned drops=0, drains=0, halts=0, gbifStep=0, gxWrites=0, gxDelay=0, cycles=0, offReads=0, pending=0;
    uint8_t *panelOut=nullptr;
    ClockMode mode;
    Bus(Pool &p,Fault f,ClockMode m=Echo):pool(p),fault(f),mode(m) {
        if (m==LongSession) bridge.console=0xb0000000ull;
        layer.advertised=m!=Undeclared && m!=LongSession && m!=NoLayer && !(f>=StreamWrong && f<=StreamLog);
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
        if (f==ActiveSqe) regs[0x815]=1;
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
    }
    unsigned polls=0;
    void delay(unsigned n) {us+=n;polls+=n;assert(nativeTest || polls<900000);}
    unsigned ticks() {return us;}
    unsigned level() {return fault==WrongLevel ? 1:2;}
    void clean(void *,unsigned) {}
    bool canWitness() {return directTest>=4;}
    unsigned sampleNs=0;
    // DISTURBED: that many reads after the fence are interrupted once each.
    // A read takes two samples, the interruption is in the second.
    unsigned disturbed=0,afterSamples=0;
    unsigned witnessTime(unsigned phase) {
        const bool hit=phase==2 && (afterSamples++&1) && disturbed && disturbed--;
        return sampleNs+=phase==0 ? 65000:hit || (phase==2 && (directTest==5 || directTest==9)) ?
            53000:phase==1 && directTest==10 ? 28000:6500;
    }
    void sourceBarrier() {}
    // What the CPU has written back since the last doorbell.
    std::vector<std::pair<const uint8_t *,unsigned>> written,lately;
    void cleanSource(const uint8_t *p,unsigned n) {written.push_back({p,n});}
    bool writtenBack(const void *at,unsigned n) const {
        for (auto &w:lately) if (at>=w.first && static_cast<const uint8_t *>(at)+n<=w.first+w.second) return true;
        return false;
    }
    std::vector<std::array<unsigned,4>> cleaned,dropped; // offset, row, bytes, rows
    void cleanRows(uint8_t *p,unsigned row,unsigned n,unsigned rows) {
        cleaned.push_back({unsigned(p-reinterpret_cast<uint8_t *>(pool.translate(0,resultVA))),row,n,rows});
    }
    void invalidateRows(uint8_t *p,unsigned row,unsigned n,unsigned rows) {
        dropped.push_back({unsigned(p-reinterpret_cast<uint8_t *>(pool.translate(0,resultVA))),row,n,rows});
    }
    std::vector<std::pair<unsigned,unsigned>> gates23;
    // The other route (GpuTrial.h, turnipRun) on turnip::start and its fellows below, which stand in for SurfaceTurnip.cpp.
    unsigned otherTest=0, otherLast=0, otherRecords=0, otherPauses=0;
    bool otherOn=false;
    uint64_t wide=0;
    std::vector<unsigned> early;
    void mmuWide(unsigned reg,uint64_t value) {assert(reg==0x20620);wide=value;}
    void *service() {return this;}
    static uint64_t memoryBytes() {return 32ull<<30;}
    bool leaving() {return otherPauses>=(otherTest==2 ? ~0u:40u);}
    // The display's part of that route (turnipShow): lit from the third look on, and in test 5 its thread between two rounds.
    bool otherLit=false;
    unsigned otherShows=0;
    std::function<void()> otherDisplay;
    bool lit(Broker &b) {assert(&b==&bridge);return otherLit;}
    template<class T> void recordShow(const T &) {otherShows++;}
    void pause(unsigned ms) {assert(ms==1 || ms==4);otherPauses++;if (otherDisplay) otherDisplay();us+=ms*1000;if (otherTest==3 && otherPauses==5) inject(0,0x402,0x7123456000ull,0x11);}
#ifdef SURFACE_TURNIP
    template<class T> bool recordTurnip(const T &t,unsigned step,uint64_t) {
        assert(t.route && t.stage==Engine && !pool.released);
        if (step==turnip::Tables) otherOn=true;
        otherRecords++;otherLast=step;
        return true;
    }
#endif
    // The governor's place in that route (GpuDriver.h, turnipTune; its own test is tests/gpu/clock.cpp). VOTE: a row it asks for once.
    unsigned otherTunes=0, otherVoted=~0u, vote=0;
    int otherCooled=-1;
#ifdef SURFACE_TURNIP
    template<class T> void turnipTune(T &t) {
        assert(turnip::running() && otherCooled<0 && !pool.released);
        ++otherTunes;
        if (!vote) return;
        const unsigned kept=t.acks;
        // The model's GMU takes the rows in turn: 1 is behind it, 2 is next.
        votesSeen=1;votesOn=true;
        // A program's page fault at that very moment is no reason to give up the vote, or the GPU.
        if (vote==2) inject(0,0x402,0x7123457000ull,0x11);
        otherVoted=t.otherVote(vote);
        assert(t.acks==kept && votesSeen==(vote==2 ? 2u:1u));
        votesOn=false;vote=0;
    }
    template<class T> void turnipCool(T &,bool lost) {assert(otherCooled<0 && turnip::running() && !pool.released);otherCooled=lost;}
#endif
    void turnipLine(const char *) {}
    unsigned otherHeard=0;
    void turnipHeard() {++otherHeard;}
    void invalidate(void *ptr,unsigned size) {
        if (fault==FenceChanged && regs[0x807]==277 && size==2*page &&
            ptr==pool.translate(0,pixels)) *pool.translate(0,fence)^=1;
    }
    bool recordRaster(const Trial<Bus,Pool> &t,unsigned done) {
        assert(t.stage==Readback && t.acks==5+t.acdAcks && t.engine && !drops && !pool.released);
        if (!done) assert(t.render.begin==regs[0x807] && t.render.end>t.render.begin);
        if (t.render.pass==DesktopLayer) assert(!t.render.got && !t.render.want && !t.render.first &&
            !t.render.zero && !t.render.poison && !t.render.opaque && !t.render.middle && !t.render.last);
        if (t.render.pass==MetalTriangle && !done && fault==TriangleLog) return false;
        return !(fault==RasterLogLost && !done);
    }
    bool checkpoint(const Trial<Bus,Pool> &t) {
        stages++;last=t.stage;
        if (t.stage==Fill && fault==ModeLost) regs[0xf400]=1;
        if (t.stage==Firmware && fault==PageChanged) pool.data.at(pool.leaf(1,code)/4)|=64;
        return fault!=FileExists && !(fault==LostLog && t.stage==Firmware);
    }
    bool trap(unsigned stage,unsigned bank,const FaultRecord &f) {
        assert(stage>=Mapping && stage<=Readback && bank<2 && f.error());
        assert(!pool.released && (mm[0x20000+bank*page]&1));
        assert(regs[0x1f800]==0);
        assert(otherTest || !(traps&(1<<bank)));
        traps|=1<<bank;
        return true;
    }
    bool recordCp(const Trial<Bus,Pool> &t,unsigned event) {
        ++samples;
        assert(!pool.released && t.ready && t.acks==5+t.acdAcks && t.el==2);
        assert(event==StopCp || event==samples);
        if (event==BeforeFill && fault==ModeChanged) regs[0xf400]=1;
        if (event==InitDone && fault==RegionChanged) regs[0xf802]=1;
        return !(event==InitDone && fault==InitLogLost) && !(event==NormalMode && fault==ModeLogLost);
    }
    bool recordDrain(const Trial<Bus,Pool> &t,unsigned event) {
        assert(event==++drains);
        if (event<5) assert(!pool.released);
        if (event==1 && (mode==RearmAck || mode==IdleHigh || fault>=Reacquired)) regs[0x3c46]=3;
        if (event==1 && fault==GxBusy) regs[0xa]=1;
        if (event==1 && fault==CxTaken) regs[0x3c45]=1;
        if (t.engine) {
            assert(drops==unsigned(event>=2));
            if (t.drain.path==1 || t.drain.path==3) assert(!halts && t.seen==t.cookie);
            if (event>=2) {
                assert(regs[0x3c45]==unsigned(fault==CxTaken || (fault==Reacquired && event>=3)));
                if (t.drain.order==DrainState::GmuOnly)
                    assert(!gxWrites && !cycles && !t.drain.beforeDrop && !t.drain.cxLatch);
                assert(regs[0xa]==unsigned(fault==GxBusy || fault==GxReqHeld));
                if (t.drain.beforeDrop) assert(!regs[0xb] && gxWrites==2 && t.drain.cxLatch==3);
            }
            if (pool.released) assert(t.cpStopped && t.drain.stable==2 && t.halted && t.slumber);
        }
        return fault!=DrainLogLost || event!=3;
    }
    bool arm(const Trial<Bus,Pool> &t) {
        assert(t.stage==Firmware && t.version==0x50020026 && t.power.on==0xfff);
        assert(regs[0x1f800]==1 && regs[0x1f985]==hfi && regs[0x1f984]==1);
        for (unsigned i=0;i<4;i++) assert(regs[0x3c03+i]==0x71e20);
        ++arms;
        return fault!=ArmLost;
    }
    bool recordReply(const Trial<Bus,Pool> &t,unsigned id) {
        constexpr unsigned order[]={15,3,14,10,30,33};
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
        return fault!=ReplyLogLost;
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
        if (otherTest && dw==0x8f00) return regs[dw]&~0x20000u;
        if (otherTest==3 && otherOn && dw>=0xae00 && dw<0xb700 && dw!=0xae10 && dw!=0xae11) return 0;
        if (drops) assert(dw>=0x1b400 || (dw>=0x3c00 && dw<=0x3c46));
        // rc24: behind the pipe select only after the service and its first record of a hang.
        if (dw>=0x900 && dw<=0x906) {assert(!serving && (regs[0x81c]==0x1000 || regs[0x81c]==0x2000));++pipesRead;}
        if (dw==0x8b3 || dw==0x8b7 || dw==0x8bb || dw==0x8e09)
            if (regs[0x81c]!=0x1000) return 0xdeafbead;
        if (dw==0xb && drains) {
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
        if (dw==0x81c) {
            assert(fault!=ApertureBusy && (v==0 || v==0x1000 || ((nativeTest || otherTest) && v==0x2000)));
            if (fault==ApertureLost && v) return;
        }
        if (dw==0x8e09) {
            assert(!regs[0xf400] && !drops && regs[0x81c]==0x1000 && v==0xfc00000 && regs[0x806]==(otherTest ? 10u:277u));
            if (fault==LimitAndFault) {regs[0x8b3]=1;return;}
            if (fault==LostLimit) return;
        }
        if (dw==0xf02 && fault==CacheLost) return;
        // The native route gives BV its two registers later, with the GPU idle.
        if (dw==0x8702 || dw==0x8600 || dw==0x8f01 || dw==0x8f02)
            assert((regs[0x81c]==0x1000 && !regs[0x807]) ||
                   (nativeTest && regs[0x81c]==0x2000 && dw<0x8f00 && regs[0x806]==regs[0x807]) ||
                   // The other route: BV's two as well, before the CP has started.
                   (otherTest && regs[0x81c]==0x2000 && dw<0x8f00 && !regs[0x815] && !regs[0x807]));
        if (drops) assert(dw>=0x1b400 || (dw>=0x3c00 && dw<=0x3c46));
        if (dw==0x1f994 && v==(1u<<31)) {
            assert(!drops++);
            if (fault==IdleStuck) regs[0x1f7e9]=3;
            if (mode==AckAfterDrop) regs[0x3c46]=3;
            if (mode==RearmAck) regs[0x3c46]=0;
            if (mode==Primed || fault==StaleHalt) regs[0x3c46]=3;
            if (mode==Ifpc) {regs[0x1f7e9]=3;regs[0x1f7e8]=3;}
        }
        if (dw==0xa && drains) {
            assert(!drops && v==unsigned(!gxWrites) && gxWrites<2);
            ++gxWrites;
            if (!v && fault==GxReqHeld) return;
            if (v && mode==RearmAck) regs[0x3c46]=0;
            if (mode==SlowStop) gxDelay=4;
            else if (!((v && fault==GxTimeout) || (!v && fault==GxAckHeld))) regs[0xb]=v;
        }
        if (dw==0x3c45 && drains) {
            if (drops) assert(!regs[0xa] && !regs[0xb] && !gxWrites && !regs[0x1fc10]);
            else assert(regs[0xa] && regs[0xb] && gxWrites==1);
            if (gbifStep==3) {assert((mode==Primed || mode==AckAfterDrop) && cycles==1);gbifStep=0;}
            assert((!v && (gbifStep==1 || gbifStep==2)) || v==gbifStep+1);
            gbifStep=v ? v:3;
            if (!v) ++cycles;
            if (fault==CxNoLatch && v) return;
            if (mode==SlowStop) pending=8;
            else if (fault!=StaleHalt && !((v==1 && fault==ClientTimeout) || (v==2 && fault==ArbTimeout) ||
                       (!v && fault==ClearTimeout))) regs[0x3c46]=v;
        }
        if (dw==0x815 && v==3) {assert((fault!=Good || otherTest || (directTest==2 && bridge.p.error==17) || ((directTest==11 || directTest==14) && lost && bridge.p.error) ||
                                         (nativeTest>=2 && nativeTest!=5 && bridge.p.error>=21)) && !drops);++halts;}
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
        // The other route's registers before the CP starts, in the order they came.
        if (otherOn) {
            if (dw==0x815 && v==1) otherOn=false;
            else early.push_back(regs[0x81c]>>12<<20|dw);
        }
        // The clock gating (GpuTrial.h, turnipGate): only on the other route, once, with every block's settings in place before the
        // transfer, and the override off behind its end. In test 3 the transfer does not end.
        if (dw==0x9a || dw==0x9b || dw==0x9c || dw==0x10b || (dw>=0x23b09 && dw<=0x23b0b)) {
            assert(otherTest && !regs[0x81c] && !regs[0xf400]);
            gates23.push_back({dw,v});
            if (dw==0x9c && v==1 && otherTest!=3) regs[0x9f]=1;
        }
        if (dw==0x802 && fault==CpSetupLost) regs[dw]=0;
        if (dw==0x807 && v==277) {
            assert(!regs[0xf400] && !regs[0xf802] && !regs[0xf803]);
            ++fills;
        }
        if (dw==0x1b401 && fault==WrongTcm) regs[dw]^=1;
        if (dw==0x1d3f8 && fault==WrongVersion) regs[dw]^=1;
        if (dw==0x1f985 && v==hfi && fault==TableLost) regs[dw]=0;
        if (dw==0x1f800 && v==0) {
            assert(arms==1 && fault!=ArmLost);
            assert((pool.pte(1,hfi)&0xfff)==0xe43 && (pool.pte(0,ring)&0xfff)==0xe43);
            assert((pool.pte(1,dummy)&0xfff)==0xe03 && (pool.pte(1,debug)&0xfff)==0xe03);
            // Replay the r2 syndrome with a synthetic IOVA. r2 did not log FAR.
            if (fault==Permission) pool.data.at(pool.leaf(1,code)/4)|=1u<<6;
            if ((pool.pte(1,code)&0xc0)==0x40 || fault==AddressUnstable || fault==BothFaults) {
                mm[0x20058]=0x400;
                inject(1,0x408,0x4320,0x50063);
                if (fault==BothFaults) inject(0,0x402,ring,0x10);
                return;
            }
            if (fault==BadFsr) {mm[0x21058]=~0u;return;}
            if (fault==AddressHigh) {inject(1,0x402,0x112345678ull,3);return;}
            if (fault!=NoInit) regs[0x1f81c]=256;
            if (fault==FirmwareFault) regs[0x1f992]=1<<23;
        }
        if (dw==0x1f800 && v==1 && requests && fault==StopFail) regs[dw]=0;
        if (dw==0x815 && v==3 && (fault==CpStuck || fault==ZeroTiles || fault==MismatchFault ||
                                 fault==LostLimit || fault==LimitAndFault)) regs[dw]=1;
        if (dw==0x815 && v==1 && fault==NoSqe) regs[dw]=0;
        if (dw==0x801 && fault==HighBase) regs[dw]=1;
        if (dw==0xa && fault==BusStall) regs[dw]=1;
        if (dw==0x1f986 && fault!=HfiInitStall) regs[0x1f980]=v;
        if (dw==0x1f994 && v==1) reply();
        if (dw==0x1f994 && v==(1u<<30) && fault!=NoGx) {
            regs[0x1f992]=1u<<31;
            if (fault==Good) regs[0x1f7e8]=0; // OOB powers GX back on
        }
        if (dw==0x1f991) regs[0x1f992]&=~v;
        if (dw==0x807 && otherTest) regs[0x806]=v;         // the other route's CP reads what its ring has
        else if (dw==0x807 && fault!=QueueStall && fault!=CpStuck && !(fault==FillStall && v>10)) consume(v);
        if (dw==0x807 && v==277 && fault==SqeStopLost) regs[0x815]=0;
        if (dw==0x807 && v==277 && fault==LostReadback) regs[0xf400]=~0u;
    }
    void reply() {
        auto *base=pool.translate(1,regs[0x1f985]);
        assert(base[1]==168 && base[4]==3 && base[5]==3);
        auto *send=base+6,*recv=base+18;
        auto *req=pool.translate(1,send[1])+send[10];
        unsigned ids[]={15,3,14,10,30,33};
        if (votesOn) {
            // rc22: Linux's a6xx_hfi_set_freq(), again and again. Both queues go around.
            assert((*req&0xfffff)==0x41e && *req>>20 && *req>>20<0xfff);
            const unsigned level=pool.translate(1,send[1])[(send[10]+2)&1023];
            assert(level==1+votesSeen%3);
            ++votesSeen;
            unsigned *page0=pool.translate(1,recv[1]);
            page0[recv[11]]=0x1031e;page0[(recv[11]+1)&1023]=*req;page0[(recv[11]+2)&1023]=0;
            send[10]=send[11];recv[11]=(recv[11]+4)&1023;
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
            if (regs[0x807]>=277) {
                assert(!regs[0x1fc10]);
                if (mode==IdleHigh || fault>=Reacquired) assert(!gbifStep && !gxWrites);
                else assert(gbifStep==3);
            }
            if (fault==Reacquired) regs[0x3c45]=1;
            if (fault==LatePartial) regs[0x3c46]=2;
            if (fault==PostFault) regs[0x3c46]=~0u;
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
    Broker bridge{};
    // The adaptive clock: 1 accepted, 2 refused, 3 its table refused, 4 the table not answered.
    unsigned acdTest=0,acdSeen=0;
    unsigned streamRecords=0;
    Broker *liveBroker() {return mode==Undeclared || mode==LongSession || mode==NoLayer || (fault>=StreamWrong && fault<=StreamLog) ? &bridge:nullptr;}
    bool recordStream(const Trial<Bus,Pool> &t,const Broker &b,unsigned event) {
        assert(t.stage==Readback && t.render.pass==MetalTriangle && &b==&bridge);
        assert(streamRecords++==event);
        return fault!=StreamLog || event!=0;
    }
    // 11 to 13 run like 4, then lose a store, a loaded pixel or a stored one.
    unsigned directTest=0,pins=0;
    bool snooped() const {return nativeTest>=8 || directTest==4 || directTest==8 || directTest>=11;}
    bool lost=false;
    const uint8_t *prepared=nullptr;
    void directSession(Broker &b) {
        std::vector<uint8_t> image(panelBytes,0x51),output(panelBytes),shadow(panelBytes);
        FrameSource view{};
        view.memory=this;
        view.layout=directTest>=4 && directTest!=7 ? 1:directTest==3 ? 0:3;
        view.hold=[](void *p) {return ++static_cast<Bus *>(p)->pins==1;};
        view.drop=[](void *p) {assert(--static_cast<Bus *>(p)->pins==0);};
        view.segment=[](void *,uint64_t n,unsigned &len)->uint64_t {
            len=16384;
            return 0x200000000ULL+n*2;
        };
        b.dpu.recover=[](void *,unsigned,uint8_t *) {assert(false);};
        b.dpu.flip=[](void *p,unsigned slot) {
            auto *bus=static_cast<Bus *>(p);
            assert(!bus->pins && !bus->pool.pte(Gfx,importVA));
            return slot==bus->bridge.p.flips+1;
        };
        b.dpu.board=this;
        if (directTest==1) {
            b.dpu.post=b.dpu.flip;
            b.dpu.retire=[](void *p,bool wait) {
                auto *t=static_cast<Bus *>(p);
                assert(!t->pins);
                return int(wait || t->bridge.dpu.polls!=0);
            };
        }
        panelOut=output.data();
        prepared=image.data();
        // Statistics of stores live outside of the display object.
        static PresentationLog::Data statistics;
        statistics={};
        b.trace.data=&statistics;
        fixture::Connection ws(b);
        assert(ws.query()==1);
        for (unsigned k=0;k<3;k++) {
            image[k*8192+71]++;
            b.surfaceID=9+k;
            // The first frame mirrors r18: a generic WS store, followed
            // by independent verification of the real swap's plane.
            if (directTest==3 || !k) assert(!ws.ack(b.surfaceID,14));
            else {
                uint64_t info[]={b.surfaceID,3,6};
                fixture::IOExternalMethodArguments args{};
                args.scalarInput=info;args.scalarInputCount=3;
                assert(!ws.call(19,args));
            }
            bool ok=b.present(prepared,packedRow,shadow.data(),panelOut,panelWidth,panelHeight,packedRow,k,false,&view);
            if (directTest==1 && k) {
                assert(b.p.waiting && b.p.submitted==k && b.p.confirmed==k-1);
                assert(!b.advanceDisplay(false));
                b.harvest();
                assert(b.p.flips==k-1 && b.p.direct==k-1);
                assert(b.advanceDisplay(k==1)==1);
                b.harvest();b.harvest();
                assert(!b.p.waiting && b.p.confirmed==k && b.p.reclassified==1);
                assert(b.p.renderStores==k && b.p.indexStores==k && b.p.sixStores==k);
            }
            if (directTest==2) {
                assert(!ok && b.p.error==17 && pins==1 && !b.p.flips);
                return;
            }
            assert(ok && image==output && !pins && b.p.wsMatch==k+1);
            if (directTest==3) assert(!b.p.indexed && !b.p.indexChecked);
            else assert(b.p.indexAsked==k+1 && b.p.indexed==k+1 &&
                        b.p.indexFlips==k && b.p.indexChecked==1);
            assert(b.p.verifiedSource && b.p.direct==k && b.p.wsDirect==k);
            assert((image==shadow)==(k==0));
        }
        assert(b.p.unmaps==3 && b.p.count==5+b.p.tests && b.p.flips==2);
        if (directTest==4 || directTest>=11) placedSession(b);
    }
    // ---- The native route (GpuNative.h) ----
    // 1: a whole session. 2: BR's timestamp never arrives. 3: the CP stops in
    // a buffer. 4: the GPU faults on a page. 5: no memory for the window.
    // 6: the window's tables cannot be published.
    unsigned nativeTest=0,nativeFrames=0,nativeCalls=0,nativeWraps=0,nativeWrites=0,nativeParts=NativeFrameAll,nativeSnooped=0;
    Pool *nativePool=nullptr,*appPools[NativeApps::most]{};
    unsigned nativeOwner=~0u,nativeResets=0;
    unsigned strays=0,strayFsr=0x402;     // so many of the next command buffers name an address nothing is mapped at
    unsigned hangAt=~0u;     // the command buffer an application's submission stops at
    struct NativeBo {
        uint64_t pa;
        std::vector<unsigned> words;
    };
    std::vector<NativeBo *> nativeBos;
    static bool nativeAt(const unsigned *r,unsigned pos) {
        // After the first word: the reset or what stands in for it, the flush, or straight to both threads.
        return r[pos]==packet(0x17,1) && r[pos+1]==0x80000001 &&
               ((r[pos+2]==packet(0x14,4) && r[pos+7]==packet(0x17,1) && r[pos+8]==0x80000003 && r[pos+9]==packet(0x1f,1)) || r[pos+2]==packet(0x10,10) ||
                (r[pos+2]==packet(0x46,1) && r[pos+3]==0x26) || (r[pos+2]==packet(0x17,1) && r[pos+3]==3));
    }
    // A leaf of the window, by the walk the SMMU makes: L1 of CB0, then the
    // window's own L2 and L3.
    uint64_t nativeLeaf(uint64_t wide) {
        if (wide>=nativeAppVA(1)) return appLeaf(wide);
        const uint64_t va=wide;
        assert(nativePool && va>=nativeVA && va-nativeVA<nativeWindow);
        uint64_t l1=0,l2=0,leaf=0;
        memcpy(&l1,pool.ptr(8*(va>>30)),8);
        const unsigned root=unsigned(va>>30)-(nativeVA>>30);
        assert(root<nativeRoots && l1==((nativePool->origin+root*page)|3));
        memcpy(&l2,nativePool->ptr(root*page+8*((va>>21)&511)),8);
        assert((l2&3)==3 && (l2&~4095ull)>nativePool->origin);
        memcpy(&leaf,nativePool->ptr(unsigned((l2&~4095ull)-nativePool->origin)+8*((va>>12)&511)),8);
        return leaf;
    }
    // rc23: an application's part, behind entries 4 and up of the same L1 table.
    uint64_t appLeaf(uint64_t va) {
        assert(va<1ull<<39);
        uint64_t l1=0,l2=0,leaf=0;
        memcpy(&l1,pool.ptr(8*unsigned(va>>30)),8);
        if (!l1) return 0;
        const unsigned app=unsigned((va>>30)-nativeAppFirst)/nativeAppRoots,root=unsigned((va>>30)-nativeAppFirst)%nativeAppRoots;
        assert(app<NativeApps::most && appPools[app]->allocated && !appPools[app]->released && l1==((appPools[app]->origin+root*page)|3));
        memcpy(&l2,appPools[app]->ptr(root*page+8*(unsigned(va>>21)&511)),8);
        assert((l2&3)==3);
        memcpy(&leaf,appPools[app]->ptr(unsigned((l2&~4095ull)-appPools[app]->origin)+8*(unsigned(va>>12)&511)),8);
        return leaf;
    }
    unsigned *nativeWord(uint64_t va,bool write) {
        const uint64_t leaf=nativeLeaf(va);
        if ((leaf&3)!=3 || (write && (leaf&4095)!=sharedPage)) return nullptr;
        assert((leaf&4095)==sharedPage || (leaf&4095)==metalReadOnly);
        assert(leaf>>53==3);
        const uint64_t pa=(leaf&0xfffffffff000ull)+(va&4095);
        if (pa-nativePool->origin<NativeSpace<Pool>::poolBytes) return static_cast<unsigned *>(nativePool->ptr(unsigned(pa-nativePool->origin)));
        for (auto *bo:nativeBos) if (pa>=bo->pa && pa-bo->pa<bo->words.size()*4) return &bo->words[(pa-bo->pa)/4];
        assert(false);return nullptr;
    }
    // One buffer of the client, or the kernel's closing commands.
    bool nativeBuffer(uint64_t va,unsigned words) {
        for (unsigned at=0;at<words;) {
            auto *h=nativeWord(va+4*at,false);
            if (!h) {inject(0,0x402,unsigned(va+4*at),0x11);return false;}
            const unsigned n=*h&0x3fff,op=(*h>>16)&127;
            assert(*h>>28==7 && n<words-at);
            if (op==0x3d) {
                // CP_MEM_WRITE: the GPU writes one word of a mapped page.
                assert(n==3 && (va>>32 || !*nativeWord(va+4*at+8,false)));
                const uint64_t to=*nativeWord(va+4*at+4,false)|uint64_t(*nativeWord(va+4*at+8,false))<<32;
                auto *dst=nativeWord(to,true);
                if (!dst) {inject(0,0x402,unsigned(to),0x13);return false;}
                *dst=*nativeWord(va+4*at+12,false);
                ++nativeWrites;
            } else if (op==0x43) assert(va==nativeEpilogue && n==3 && *nativeWord(va+4,false)==1u<<18);
            else assert(op==0x10);
            at+=1+n;
        }
        return true;
    }
    void nativeJob(unsigned *r,unsigned tail) {
        unsigned pos=regs[0x806];
        if (tail<=pos) {
            assert(pos<=8192-maxPacketWords && (r[pos]>>28)==7 && ((r[pos]>>16)&127)==0x10 && (r[pos]&16383)==8191-pos);
            for (++pos;pos<8192;pos++) assert(!r[pos]);
            pos=0;++nativeWraps;
        }
        assert(nativeAt(r,pos) && tail<=8192-90-maxPacketWords && regs[0x81c]==0);
        ++doorbells;++nativeFrames;
        unsigned thread=0,calls=0,stamps=0,resets=0,flushes=0,closing=0,dropped=0,behind=0,skipped=0,owner=0;
        for (unsigned at=pos;at<tail;) {
            const unsigned h=r[at++],n=h&0x3fff,op=(h>>16)&127;
            assert(h>>28==7 && h==packet(op,n) && n<=tail-at);
            if (op==0x17) {assert(n==1);thread=r[at]&3;}
            // Only behind the end of the frame before, and before anything of this one.
            else if (op==0x1f) {assert(n==1 && r[at]==0xf && thread==3 && behind && !calls && !stamps);++resets;}
            else if (op==0x10) {assert(n==10 && !calls);for (unsigned i=0;i<n;i++) assert(!r[at+i]);++skipped;}
            else if (op==0x46 && n==1) {
                assert(r[at]==0x26 || r[at]==0x32 || r[at]==0x33 || r[at]==0x18 || r[at]==0x19);
                flushes+=r[at]==0x26 || r[at]==0x32 || r[at]==0x33;
                // The two invalidations come together, on BR, before the stamps.
                if (r[at]==0x18 || r[at]==0x19) {assert(thread==1 && !stamps && r[at]==0x18+dropped);++dropped;}
            }
            else if (op==0x46) {
                assert(n==4 && r[at]==0x08000031 && !r[at+2] && r[at+1]==(thread==2 ? nativeBvStamp:nativeStamp));
                // The value before is lower: the wait below is for this write.
                assert(int(*nativeWord(r[at+1],true)-r[at+3])==-1);
                if (nativeTest==2 && thread==1) {regs[0x806]=tail;return;}
                *nativeWord(r[at+1],true)=r[at+3];++stamps;
            } else if (op==0x14 && !stamps) {
                assert(n==4 && thread==1 && !r[at] && r[at+1]==nativeStamp && *nativeWord(nativeStamp,false)==r[at+3]);
                ++behind;
            } else if (op==0x14) assert(n==4 && thread==1 && !r[at] && r[at+1]==nativeBvStamp && *nativeWord(nativeBvStamp,false)==r[at+3]);
            else if (op==0x3f) {
                const uint64_t from=r[at]|uint64_t(r[at+1])<<32;
                assert(n==3 && (from<nativeAppVA(1) || nativeTest>=10) && thread==3 && r[at+2] && r[at+2]<=nativeMostWords);
                if (nativeTest==11 && from>=nativeAppVA(1) && calls==hangAt) {regs[0x806]=at+3;regs[0x12]=4;return;}
                if (nativeTest==3 && r[at]!=nativeEpilogue) {regs[0x806]=at-1;regs[0x12]=4;return;}
                // 27.3-0.0.13: an answer of the bus, and not of the tables, is none of the client's.
                if (nativeTest==4 && r[at]!=nativeEpilogue) inject(0,0x410,r[at],0x11);
                else if (!nativeBuffer(from,r[at+2])) {regs[0x806]=at-1;return;}
                if (!calls) owner=from>=nativeAppVA(1) ? 1+unsigned((from>>30)-nativeAppFirst)/nativeAppRoots:0;
                // As ControlCenter's on the Surface: the upper half of an address lost, a read, in a third level table.
                if (strays && r[at]!=nativeEpilogue) {--strays;inject(0,strayFsr,0xbe010080u+0x40*strays,0x1f0003);}
                calls+=r[at]!=nativeEpilogue;
                closing+=r[at]==nativeEpilogue;
            } else if (op==0x3d) {
                assert(n==3 && r[at]==nativeDone && !r[at+1] && thread==1 && stamps==2);
                *nativeWord(nativeDone,true)=r[at+2];
            } else assert((op==0x26 || op==0x12) && !n);
            at+=n;
        }
        // Each part of the frame is there exactly when it was asked for.
        assert(thread==1 && !calls==!(nativeParts&NativeFrameCalls) && closing==(nativeParts&NativeFrameEpilogue ? 1u:0u) &&
               flushes==(nativeParts&NativeFrameFlush ? 3u:0u) && resets+skipped==(nativeParts&NativeFrameReset ? 1u:0u) &&
               dropped==(nativeParts&NativeFrameKeep ? 0u:2u));
        // From one client to another the state between BR and BV is made anew.
        if ((nativeParts&(NativeFrameReset|NativeFrameCalls))==(NativeFrameReset|NativeFrameCalls)) assert(resets || owner==nativeOwner);
        nativeOwner=owner;nativeResets+=resets;
        nativeCalls+=calls;
        regs[0x806]=tail;
    }
    // rc7: the opening one stage at a time, frames that grow part by part,
    // and a group of registers left out.
    void nativeStaged(Broker &b) {
        const auto &gate=*b.trace.data->gate;
        const auto &seen=b.trace.data->native.v;
        void *ctx=b.context;
        const auto phys=[](void *who,unsigned offset)->uint64_t {return static_cast<NativeBo *>(who)->pa+offset;};
        NativeBo &commands=*nativeBos[0],&target=*nativeBos[1];
        const unsigned at=nativeUser+0x40000,out=nativeUser+0x80000;
        unsigned fence=0;
        uint64_t l1=0;
        for (unsigned bad:{0u,12u,2u,3u,9u,7u,10u,11u}) assert(gate.stage(ctx,bad)==1);
        assert(gate.parts(ctx,32)==1 && gate.parts(ctx,64)==1 && !seen[NativeStats::Stages]);
        // The tables alone: memory, nothing that the GPU or the SMMU sees.
        assert(!gate.stage(ctx,1) && seen[NativeStats::Stages]==2 && !seen[NativeStats::State] && seen[NativeStats::Parts]==NativeFrameAll);
        memcpy(&l1,pool.ptr(8),8);
        assert(!l1 && !regs[0xb619] && gate.stage(ctx,3)==1 && gate.map(ctx,at,page,false,phys,&commands)==2 && !gate.stage(ctx,1));
        assert(!gate.stage(ctx,2) && seen[NativeStats::Stages]==6 && seen[NativeStats::State]==1 && !seen[NativeStats::Writes] && !gate.stage(ctx,2));
        memcpy(&l1,pool.ptr(8),8);
        assert(l1==(nativePool->origin|3) && !regs[0x84e] && !regs[0xb619]);
        assert(!gate.map(ctx,at,2*page,false,phys,&commands) && !gate.map(ctx,out,page,true,phys,&target));
        commands.words[0]=packet(0x3d,3);commands.words[1]=out+64;commands.words[2]=0;commands.words[3]=0x1badcafe;
        commands.words[1024]=packet(0x10,3);
        NativeCall both[2]{{at,4},{at+page,4}};
        unsigned frames=0;
        // rc10: 16 leaves the cache invalidations out, with any of the others.
        for (unsigned parts:{0u,1u,3u,7u,15u,8u,4u,2u,31u,17u,16u}) {
            nativeParts=parts;
            commands.words[3]=0x77000000+parts;
            const unsigned before=target.words[16];
            assert(!gate.parts(ctx,parts) && seen[NativeStats::Parts]==parts && !gate.submit(ctx,both,2,&fence) && fence==++frames);
            assert(target.words[16]==(parts&NativeFrameCalls ? 0x77000000+parts:before));
        }
        nativeParts=NativeFrameAll;
        assert(!gate.parts(ctx,NativeFrameAll));
        // The registers in groups, a frame after each. The skipped stage stays
        // refused once the window is linked, and writes nothing.
        unsigned expected=0;
        assert(gate.stage(ctx,nativeStageSkipped)==1 && !regs[0x84d] && !b.p.error);
        for (unsigned which:{3u,4u,5u,6u,8u,9u}) {
            assert(!gate.stage(ctx,which) && !gate.stage(ctx,which) && !gate.submit(ctx,both,2,&fence) && fence==++frames);
            expected+=nativeStageRegs[which-2]-nativeStageRegs[which-3];
            assert(seen[NativeStats::Writes]==expected && !seen[NativeStats::Mismatch] && !regs[0x81c]);
        }
        assert(seen[NativeStats::Stages]==0x37e && expected==nativeRegCount-2 && nativeStageWrites(0x37e)==expected);
        // rc9: the layout registers and the colour cache control, each with what it held before.
        assert(!seen[NativeStats::Before] && !seen[NativeStats::Before+6]);
        regs[0x8700]=0x11;regs[0x8e08]=0x5;regs[0x8f00]=0x7;regs[0xae02]=0x9;regs[0xb604]=0xb;regs[0x8e07]=0x3;
        assert(!gate.stage(ctx,10) && !gate.stage(ctx,10) && !gate.submit(ctx,both,2,&fence) && fence==++frames);
        assert(regs[0x8700]==0x78 && regs[0x8e08]==0x36 && regs[0x8f00]==0x20006 && regs[0xae02]==0x3026 && regs[0xb604]==0xc6 &&
               regs[0x8e07]==0x3 && !regs[0x81c]);
        // BV first, then BR: this model keeps one copy, so BR "had" what BV was given.
        assert(seen[NativeStats::Before]==0x11 && seen[NativeStats::Before+1]==0x78 && seen[NativeStats::Before+2]==0x5 &&
               seen[NativeStats::Before+3]==0x7 && seen[NativeStats::Before+4]==0x9 && seen[NativeStats::Before+5]==0xb &&
               !seen[NativeStats::Before+6] && seen[NativeStats::Writes]==expected+6 && !seen[NativeStats::Mismatch]);
        // rc10: and what each read back.
        assert(seen[NativeStats::After]==0x78 && seen[NativeStats::After+1]==0x78 && seen[NativeStats::After+2]==0x36 &&
               seen[NativeStats::After+3]==0x20006 && seen[NativeStats::After+4]==0x3026 && seen[NativeStats::After+5]==0xc6 &&
               !seen[NativeStats::After+6]);
        assert(!gate.stage(ctx,11) && !gate.submit(ctx,both,2,&fence) && fence==++frames && regs[0x8e07]==0x68 &&
               seen[NativeStats::Before+6]==0x3 && seen[NativeStats::After+6]==0x68 && seen[NativeStats::Writes]==expected+7 &&
               seen[NativeStats::Stages]==0xf7e);
        expected+=nativeLateCount;
        assert(!regs[0x84d] && regs[0x84e]==0xffff000b && regs[0x850]==0x0e6c0008 && regs[0x883]==0x80027c06 && regs[0x8af]==0x80027c06 &&
               regs[0xae09]==0x00820800 && regs[0x9741]==1 && regs[0xb619]==0x3f7227f7);
        // A client that opens after the tool gets what the tool chose.
        assert(!gate.open(ctx) && seen[NativeStats::Stages]==0xf7e && seen[NativeStats::Writes]==expected);
        assert(nativeFrames==frames && frames==19 && seen[NativeStats::Completed]==19 && !seen[NativeStats::Fail] && !b.p.error);
        assert(!gate.unmap(ctx,at,2*page) && !gate.unmap(ctx,out,page));
        b.release();
    }
    void nativeSession(Broker &b) {
        assert(b.trace.data && b.trace.data->gate && b.context && nativePool);
        const auto &gate=*b.trace.data->gate;
        const auto &seen=b.trace.data->native.v;
        void *ctx=b.context;
        const auto phys=[](void *who,unsigned offset)->uint64_t {return static_cast<NativeBo *>(who)->pa+offset;};
        NativeBo commands{0xb00000000ull,std::vector<unsigned>(2*page/4)},target{0xb00100000ull,std::vector<unsigned>(page/4)};
        nativeBos={&commands,&target};
        unsigned fence=0;
        const unsigned at=nativeUser+0x40000,out=nativeUser+0x80000;
        NativeCall one{at,4};
        assert(b.claim());
        // Nothing before the window is open.
        assert(gate.map(ctx,at,2*page,false,phys,&commands)==2 && gate.submit(ctx,&one,1,&fence)==2 && gate.unmap(ctx,at,page)==2);
        if (nativeTest==5) nativePool->fault=NoMemory;
        if (nativeTest==6) mm[0x207f4]=1;
        if (nativeTest==7) {nativeStaged(b);return;}
        const unsigned opened=gate.open(ctx);
        if (nativeTest==5) {
            // The display's service is unharmed, and it is not tried again.
            assert(opened==2 && seen[NativeStats::State]==2 && !b.p.error && gate.open(ctx)==2);
            uint64_t l1=0;
            memcpy(&l1,pool.ptr(8),8);
            assert(!l1 && gate.map(ctx,at,page,false,phys,&commands)==2);
            b.release();
            return;
        }
        if (nativeTest==6) {
            assert(opened==3 && b.p.error==22 && seen[NativeStats::Fail]==22 && gate.open(ctx)==2);
            mm[0x207f4]=0;
            b.release();
            return;
        }
        // The default: the stages that ran on the Surface. No privileged access, no protection.
        assert(!opened && !gate.open(ctx) && seen[NativeStats::State]==1 && seen[NativeStats::Stages]==nativeStagesDefault &&
               seen[NativeStats::Writes]==nativeStageWrites(nativeStagesDefault) && seen[NativeStats::Writes]==59 &&
               !seen[NativeStats::Mismatch] && !regs[0x81c]);
        assert(!regs[0x84d] && !regs[0x84e] && !regs[0x850] && !regs[0x883] && !regs[0x8af] &&
               regs[0xae09]==0x00820800 && regs[0x9741]==1 && regs[0xb619]==0x3f7227f7 && gate.stage(ctx,nativeStageSkipped)==1);
        // rc20: the default leaves the hardware with the layout the driver is told of, and RB_CCU_CNTL alone.
        assert(regs[0x8700]==layout::gras && regs[0x8e08]==layout::colorCache && regs[0x8f00]==layout::compressor &&
               regs[0xae02]==layout::shader && regs[0xb604]==layout::texture && !regs[0x8e07] &&
               seen[NativeStats::After+5]==layout::texture && !seen[NativeStats::After+6]);
        assert((nativeLeaf(nativeEpilogue)&4095)==metalReadOnly && (nativeLeaf(nativeStatus)&4095)==sharedPage &&
               !nativeLeaf(nativeStatus+page) && !nativeLeaf(nativeUser-page) && !nativeLeaf(nativeUser));
        // Ranges outside the client's part of the window, and pages that are not its own.
        for (uint64_t bad:std::initializer_list<uint64_t>{nativeVA,nativeUser-page,nativeUser+1,nativeVA+nativeWindow-page+4096u,0x3ffff000u})
            assert(gate.map(ctx,bad,page,true,phys,&commands)==1);
        assert(gate.map(ctx,nativeVA+nativeWindow-page,2*page,true,phys,&commands)==1 && gate.map(ctx,at,0,true,phys,&commands)==1 &&
               gate.map(ctx,at,page+1,true,phys,&commands)==1 && gate.map(ctx,at,page,true,nullptr,&commands)==1);
        // rc19: the window's second and third gigabyte, 27.3-0.0.10: and the fourth, above 32 bits, to its last page, each
        // through its own L1 entry.
        for (uint64_t high:{0x7ffff000ull,0x80000000ull,0xbffff000ull,0xc0000000ull,0xfffff000ull,0x100000000ull,0x13ffff000ull}) {
            assert(!nativeLeaf(high) && !gate.map(ctx,high,page,true,phys,&commands) && nativeLeaf(high)==(commands.pa|sharedPage|panelXN));
            assert(!gate.unmap(ctx,high,page) && !nativeLeaf(high));
        }
        assert(gate.map(ctx,0x13ffff000ull,2*page,true,phys,&commands)==1 && !nativeLeaf(0x13ffff000ull) && nativeAppVA(1)==0x140000000ull);
        NativeBo tables{pool.phys(0),{}},own{nativePool->phys(page),{}},screen{b.console,{}},null{0,{}},odd{0xb00200010ull,{}},far{1ull<<36,{}};
        for (auto *bo:{&tables,&own,&screen,&null,&odd,&far}) {
            assert(gate.map(ctx,at,2*page,true,phys,bo)==1);
            assert(!nativeLeaf(at) && !nativeLeaf(at+page));
        }
        assert(!gate.map(ctx,at,2*page,false,phys,&commands) && (nativeLeaf(at)&4095)==metalReadOnly &&
               nativeLeaf(at+page)==((commands.pa+page)|metalReadOnly|panelXN) && !nativeLeaf(at+2*page));
        assert(gate.map(ctx,at+page,page,true,phys,&target)==1 && gate.map(ctx,at-page,2*page,true,phys,&target)==1);
        assert(!gate.map(ctx,out,page,true,phys,&target) && nativeLeaf(out)==(target.pa|sharedPage|panelXN));
        assert(seen[NativeStats::Maps]==9 && seen[NativeStats::Pages]==3 && seen[NativeStats::MostPages]==3);
        // The GPU writes a word of the second buffer.
        commands.words[0]=packet(0x3d,3);commands.words[1]=out+64;commands.words[2]=0;commands.words[3]=0x1badcafe;
        commands.words[1024]=packet(0x10,3);
        NativeCall both[2]{{at,4},{at+page,4}};
        if (nativeTest>=2) {
            // rc22: the submission itself is accepted; whoever waits for it finds out.
            // A page fault behind a frame that ended already is found by the look at the end of the call.
            const unsigned code=gate.submit(ctx,both,2,&fence);
            assert(code==(nativeTest==4 ? 3u:0u) && fence==1);
            if (!code) assert(!gate.poll(ctx) && gate.drain(ctx)==3);
            assert(gate.submit(ctx,both,2,&fence)==2 && gate.open(ctx)==2 && gate.poll(ctx)==3);
            assert(b.p.error==(nativeTest==2 ? 34u:nativeTest==3 ? 32u:33u) && seen[NativeStats::Fail]==b.p.error && seen[NativeStats::Sequence]==1);
            const unsigned ended=seen[NativeStats::BvStamp]+2*seen[NativeStats::Stamp]+4*seen[NativeStats::Done];
            assert(ended==(nativeTest==2 ? 1u:nativeTest==3 ? 0u:7u));
            assert((seen[NativeStats::Rptr]==seen[NativeStats::Wptr])==(nativeTest!=3));
            assert(gate.map(ctx,out+page,page,true,phys,&target)==2 && gate.unmap(ctx,out,page)==2);
            b.release();
            return;
        }
        assert(!gate.submit(ctx,both,2,&fence) && fence==1 && target.words[16]==0x1badcafe && nativeWrites==1);
        // Wrong requests leave everything as it is.
        NativeCall wrong[]{{at,0},{at+2,4},{at,2*page/4+1},{at+2*page,4},{out+page,4},{nativeUser-page,4},{at,nativeMostWords+1}};
        for (auto &w:wrong) assert(gate.submit(ctx,&w,1,&fence)==1 && fence==1);
        assert(gate.submit(ctx,both,0,&fence)==1 && gate.submit(ctx,nullptr,1,&fence)==1 && gate.submit(ctx,both,2,nullptr)==1);
        // A read-only page is not written: the GPU faults, here it is refused before.
        assert(nativeFrames==1 && nativeCalls==2 && !b.p.error);
        b.release();
        // The display's own jobs run between two of the client's.
        fixture::Connection ws(b);
        assert(ws.query()==1);
        fixture::Descriptor a(16384),z(16384);
        assert(!ws.fill(0x83,a,8) && !ws.transfer(9,a,z) && a.words==z.words);
        // The self-test above runs once. An application's copy can repeat.
        fixture::Connection app(b,false);
        assert(app.query()==1);
        fixture::Descriptor upload(49152),download(49152);
        memset(upload.words.data(),0x3a,49152);
        std::vector<NativeCall> many(nativeMostCalls,NativeCall{at+page,4});
        for (unsigned i=0;i<40;i++) {
            assert(b.claim());
            const unsigned count=i%5==4 ? nativeMostCalls:1+i%3;
            commands.words[3]=0x51000000+i;
            many[0]={at,4};
            assert(!gate.submit(ctx,many.data(),count,&fence) && fence==2+i && target.words[16]==0x51000000+i);
            b.release();
            if (i%7==3) assert(!app.transfer(1,upload,download) && upload.words==download.words);
        }
        assert(nativeResets==1 && nativeWraps>=1 && nativeFrames==41 && seen[NativeStats::Submits]==41 && seen[NativeStats::Completed]==41 &&
               seen[NativeStats::Calls]==nativeCalls && !seen[NativeStats::Fail]);
        assert(b.claim());
        assert(gate.unmap(ctx,at,page)==0 && !nativeLeaf(at) && nativeLeaf(at+page) && gate.unmap(ctx,at,page)==1 &&
               gate.unmap(ctx,at,2*page)==1 && gate.unmap(ctx,nativeEpilogue,page)==1 && gate.unmap(ctx,nativeStatus,page)==1);
        assert(gate.submit(ctx,&one,1,&fence)==1 && !gate.submit(ctx,both+1,1,&fence) && fence==42);
        assert(!gate.unmap(ctx,at+page,page) && !gate.unmap(ctx,out,page) && seen[NativeStats::Unmaps]==10 && !seen[NativeStats::Pages]);
        // rc15: the most pages the window held stays on record after they are gone.
        assert(seen[NativeStats::MostPages]==3);
        assert(gate.submit(ctx,both+1,1,&fence)==1);
        // The same addresses again, for other pages.
        assert(!gate.map(ctx,at,page,true,phys,&target) && nativeLeaf(at)==(target.pa|sharedPage|panelXN) && !gate.unmap(ctx,at,page));
        // rc14: a borrowed page through the CPU's caches, for writing and for
        // reading alone, where the context has the write-back bank; refused
        // where it has not, and no other access exists.
        const unsigned mapsBefore=seen[NativeStats::Maps];
        if (!gate.map(ctx,at,page,3,phys,&target)) {
            assert(seen[NativeStats::Snooped]==1 && nativeLeaf(at)==(target.pa|snoopShared|panelXN) &&
                   !gate.map(ctx,at+page,page,2,phys,&commands) && nativeLeaf(at+page)==(commands.pa|snoopReadOnly|panelXN) &&
                   seen[NativeStats::Snooped]==2 && seen[NativeStats::Maps]==mapsBefore+2 && !gate.unmap(ctx,at,2*page));
            nativeSnooped=1;
        } else {
            assert(gate.map(ctx,at,page,3,phys,&target)==1 && gate.map(ctx,at,page,2,phys,&target)==1 && !nativeLeaf(at) &&
                   !seen[NativeStats::Snooped] && seen[NativeStats::Maps]==mapsBefore);
            nativeSnooped=2;
        }
        assert(gate.map(ctx,at,page,4,phys,&target)==1 && gate.map(ctx,at,page,7,phys,&target)==1 && !nativeLeaf(at));
        b.release();
        assert(!app.transfer(4,upload,download) && upload.words==download.words && !b.p.error);
    }
    // rc22. The client is ahead of the GPU: submissions pile up, a frame of
    // the display goes behind them, and the flips follow as the copies end.
    unsigned posts[8]{},posted=0,latch=0;
    // Where the worker would make a record (the replay of the journal's code puts it here).
    void sample(Broker &) {}
    void nativeShared(Broker &b) {
        // rc23: applications beside WindowServer.
        const auto &gate=*b.trace.data->gate;
        const auto &seen=b.trace.data->native.v;
        auto &view=b.trace.data->view;
        auto &apps=b.trace.data->apps;
        void *ctx=b.context;
        const auto phys=[](void *who,unsigned offset)->uint64_t {return static_cast<NativeBo *>(who)->pa+offset;};
        static_assert(native::appStart(1)==nativeAppVA(1) && native::appStart(24)==nativeAppVA(24) && native::appBytes==nativeAppBytes);
        // 0 WindowServer, 1 and 2 applications: commands and a target each, the applications' at the same offsets.
        NativeBo commands[3]{{0xb00000000ull,std::vector<unsigned>(page)},{0xb10000000ull,std::vector<unsigned>(page)},{0xb20000000ull,std::vector<unsigned>(page)}};
        NativeBo target[3]{{0xb00100000ull,std::vector<unsigned>(page/4)},{0xb10100000ull,std::vector<unsigned>(page/4)},{0xb20100000ull,std::vector<unsigned>(page/4)}};
        for (auto &x:commands) nativeBos.push_back(&x);
        for (auto &x:target) nativeBos.push_back(&x);
        const unsigned place[3]={0,1,24};
        // 27.3-0.0.10: WindowServer's commands and target in the gigabyte above 32 bits.
        const auto base=[&](unsigned i)->uint64_t {return i ? nativeAppVA(place[i]):1ull<<32;};
        const auto map=[&](unsigned i,uint64_t va,unsigned bytes,unsigned access,NativeBo &bo) {
            return i ? gate.appMap(ctx,place[i],va,bytes,access,phys,&bo):gate.map(ctx,va,bytes,access,phys,&bo);
        };
        assert(b.claim());
        // Nobody maps for an application before the window is open.
        assert(gate.appMap(ctx,1,nativeAppVA(1),page,1,phys,&target[1])==2 && !gate.open(ctx));
        uint64_t l1=0;
        for (unsigned i=0;i<3;i++) assert(!map(i,base(i)+0x40000,4*page,0,commands[i]) && !map(i,base(i)+0x80000,page,1,target[i]));
        for (unsigned i=1;i<3;i++) {
            assert(nativeLeaf(base(i)+0x80000)==(target[i].pa|sharedPage|panelXN) && nativeLeaf(base(i)+0x43000)==((commands[i].pa+3*page)|metalReadOnly|panelXN));
            // Its part from the first page to the last, nothing beyond, nothing of anybody else's.
            assert(!map(i,base(i),page,1,target[i]) && !gate.appUnmap(ctx,place[i],base(i),page) &&
                   !map(i,base(i)+nativeAppBytes-page,page,1,target[i]) && !gate.appUnmap(ctx,place[i],base(i)+nativeAppBytes-page,page));
            for (uint64_t bad:{base(i)-page,base(i)+nativeAppBytes,base(i)+nativeAppBytes-page+1,uint64_t(nativeUser)+0x100000,base(3-i)+0x100000})
                assert(map(i,bad,page,1,target[i])==1);
            assert(map(i,base(i)+nativeAppBytes-page,2*page,1,target[i])==1 && map(i,base(i)+0x80000,page,1,target[i])==1 && gate.appUnmap(ctx,place[i],base(i)+0x90000,page)==1);
            // The kernel's own pages and the display's.
            NativeBo own{appPools[place[i]-1]->phys(page),{}},window{nativePool->phys(page),{}},tables{pool.phys(0),{}},screen{b.console,{}};
            for (auto *bad:{&own,&window,&tables,&screen}) assert(map(i,base(i)+0x90000,page,1,*bad)==1 && !nativeLeaf(base(i)+0x90000));
        }
        memcpy(&l1,pool.ptr(8*(nativeAppFirst+nativeAppRoots)),8);
        assert(!l1 && gate.appMap(ctx,0,nativeAppVA(1),page,1,phys,&target[1])==1 && gate.appMap(ctx,25,nativeAppVA(1),page,1,phys,&target[1])==1);
        assert(gate.map(ctx,nativeAppVA(1),page,1,phys,&target[1])==1);
        unsigned value=0x100,fence=0,wrote[3]{};
        const auto submit=[&](unsigned i,unsigned want=0,unsigned count=1) {
            const unsigned slot=value&3;
            auto *c=commands[i].words.data()+slot*1024;
            const uint64_t to=base(i)+0x80000+64;
            c[0]=packet(0x3d,3);c[1]=unsigned(to);c[2]=unsigned(to>>32);c[3]=value;
            std::vector<NativeCall> calls(count,NativeCall{base(i)+0x40000+slot*page,4});
            const unsigned before=fence,code=i ? gate.appSubmit(ctx,place[i],calls.data(),count,&fence):gate.submit(ctx,calls.data(),count,&fence);
            assert(code==want && fence==before+(code ? 0:1));
            if (!code) wrote[i]=value++;
        };
        for (unsigned i=0;i<3;i++) {submit(i);assert(target[i].words[16]==wrote[i] && view.done==fence && !view.since);}
        // Command buffers in the part of another, or in WindowServer's window.
        NativeCall theirs{base(2)+0x40000,4},desktop{base(0)+0x40000,4};
        assert(gate.appSubmit(ctx,1,&theirs,1,&fence)==1 && gate.appSubmit(ctx,1,&desktop,1,&fence)==1 && gate.submit(ctx,&theirs,1,&fence)==1);
        assert(seen[NativeStats::Submits]==1 && seen[NativeStats::Completed]==1 && apps.app[0].submits==1 && apps.app[0].done==1 && apps.app[23].done==1);
        if (nativeTest==11) {
            // An application's command buffer that hangs: whose, which, where, and the desktop's waits behind it.
            hangAt=2;
            const unsigned first=fence;
            submit(2,0,5);
            stall=true;     // a hung GPU does not come to what is behind
            submit(0);
            us+=2500000;
            assert(!gate.poll(ctx) && view.done==first && view.since && Governor::worked(view.busyUs,view.since,us)-view.busyUs>=2400000);
            assert(gate.drain(ctx)==3 && b.p.error==32 && seen[NativeStats::LostWho]==24 && seen[NativeStats::LostTaken]==3 && seen[NativeStats::LostOf]==5 &&
                   (seen[NativeStats::LostLow]|uint64_t(seen[NativeStats::LostHigh])<<32)==base(2)+0x40000+((value-2)&3)*page &&
                   seen[NativeStats::LostWords]==4 && seen[NativeStats::LostUs]>4000000 && seen[NativeStats::LostFlying]==2);
            assert(gate.appLeave(ctx,1)==2 && gate.appSubmit(ctx,1,&theirs,1,&fence)==2 && nativeLeaf(base(2)+0x80000));
            b.release();
            return;
        }
        const auto &log=*b.trace.data->stalls;
        // 27.3-0.0.13. A wrong address of one: noted with whose it was, and everybody goes on, that one as well. The
        // first of a boot stays on record beside the latest. (For the GPU the context lets go on what comes behind.)
        assert(mm[0x20000]==0x1127 && mm[0x21000]==0x1027 && !log.strays);
        const auto strayed=[&](unsigned count,unsigned many,unsigned who,unsigned low,unsigned late,unsigned lateLow) {
            return log.strays==count && log.crowds==many && log.first.who==who && !log.first.high && log.first.low==low &&
                   log.first.syndrome==0x1f0003 && log.late.who==late && !log.late.high && log.late.low==lateLow &&
                   log.late.syndrome==0x1f0003 && !(mm[0x20058]&0xc00001fe) && !b.p.error && !seen[NativeStats::Fail];
        };
        strays=1;submit(2);
        assert(strayed(1,0,24,0xbe010080,24,0xbe010080) && target[2].words[16]==wrote[2] && view.done==fence);
        for (unsigned i=0;i<3;i++) {submit(i);assert(target[i].words[16]==wrote[i] && view.done==fence);}
        strays=3;submit(1,0,3);
        assert(!strays && strayed(2,1,24,0xbe010080,1,0xbe010100));
        // WindowServer's own does not end the service either: that picture is wrong, the next is not.
        strayFsr=0x408;strays=1;submit(0);strayFsr=0x402;
        assert(strayed(3,1,24,0xbe010080,0,0xbe010080) && target[0].words[16]==wrote[0]);
        // Tables and submissions of all go on as before.
        assert(!map(2,base(2)+0xa0000,page,1,target[2]) && !gate.appUnmap(ctx,24,base(2)+0xa0000,page));
        // Two of one application, three of all, and WindowServer's eight go in all the same.
        stall=true;
        const unsigned first=fence;
        submit(1);submit(1);submit(1,4);submit(2);submit(2,4);
        for (unsigned i=0;i<8;i++) submit(0);
        submit(0,4);submit(1,4);
        assert(rung.size()==11 && seen[NativeStats::NoRoom]==1 && seen[NativeStats::Flying]==11 && view.since);
        // One that still has work in the ring does not leave, and its pages stay.
        assert(gate.appLeave(ctx,1)==4 && nativeLeaf(base(1)+0x80000));
        // Applications map while the others work.
        assert(!map(2,base(2)+0xa0000,page,1,target[2]) && !gate.appUnmap(ctx,24,base(2)+0xa0000,page));
        turnGpu();turnGpu();
        assert(!gate.poll(ctx) && view.done==first+2 && !gate.appLeave(ctx,1));
        // Gone at once, with everything it had mapped; the others are where they were.
        memcpy(&l1,pool.ptr(8*nativeAppFirst),8);
        assert(!l1 && !nativeLeaf(base(1)+0x80000) && appPools[0]->released && nativeLeaf(base(2)+0x80000) && !gate.appLeave(ctx,1));
        assert(gate.appSubmit(ctx,1,&theirs,1,&fence)==1);
        // The next one in its place finds nothing of it.
        assert(!map(1,base(1)+0x40000,4*page,0,commands[1]) && !nativeLeaf(base(1)+0x80000) && !map(1,base(1)+0x80000,page,1,target[1]));
        while (!rung.empty()) turnGpu();
        assert(!gate.poll(ctx) && view.done==fence && !view.since && target[2].words[16]==wrote[2] && target[0].words[16]==wrote[0]);
        // Around the end of the ring, all three in turn.
        for (unsigned i=0;i<900;i++) {
            submit(i%3,0,1+i%7*4);
            while (rung.size()>2) turnGpu();
        }
        while (!rung.empty()) turnGpu();
        assert(!gate.poll(ctx) && view.done==fence && nativeWraps>=2);
        for (unsigned i=0;i<3;i++) assert(target[i].words[16]==wrote[i]);
        assert(seen[NativeStats::Submits]==311 && seen[NativeStats::Completed]==311 && apps.app[0].submits==305 && apps.app[0].done==305 && apps.app[23].done==304);
        stall=false;
        // No memory for the tables of one: it is refused, the rest go on.
        appPools[4]->fault=NoMemory;
        assert(gate.appMap(ctx,5,nativeAppVA(5),page,1,phys,&target[1])==2 && !b.p.error);
        submit(0);submit(2);
        b.release();
        // One of them is still there when the service ends.
    }
    void nativeAsync(Broker &b) {
        const auto &gate=*b.trace.data->gate;
        const auto &seen=b.trace.data->native.v;
        auto &view=b.trace.data->view;
        void *ctx=b.context;
        const auto phys=[](void *who,unsigned offset)->uint64_t {return static_cast<NativeBo *>(who)->pa+offset;};
        NativeBo commands{0xb00000000ull,std::vector<unsigned>(16*page/4)},target{0xb00100000ull,std::vector<unsigned>(page/4)};
        nativeBos={&commands,&target};
        const unsigned at=nativeUser+0x40000,out=nativeUser+0x80000;
        assert(b.p.proven && b.claim() && !gate.open(ctx) && !gate.map(ctx,at,16*page,false,phys,&commands) && !gate.map(ctx,out,page,true,phys,&target));
        const auto write=[&](unsigned i,unsigned value) {
            auto *c=commands.words.data()+i*1024;
            c[0]=packet(0x3d,3);c[1]=out+64;c[2]=0;c[3]=value;
            return NativeCall{at+i*page,4};
        };
        unsigned fence=0,value=0x100;
        const auto submit=[&](unsigned want=0) {
            NativeCall c=write(value&15,value);
            const unsigned before=fence,code=gate.submit(ctx,&c,1,&fence);
            assert(code==want && fence==before+(code ? 0:1));
            if (!code) ++value;
        };
        // The desktop: two frames the old way, the second read through the caches and compared.
        std::vector<uint8_t> image(panelBytes,0x51),output(panelBytes),shadow(panelBytes);
        prepared=image.data();panelOut=output.data();
        FrameSource src{};
        src.memory=this;src.layout=1;
        src.hold=[](void *p) {++static_cast<Bus *>(p)->pins;return true;};
        src.drop=[](void *p) {assert(static_cast<Bus *>(p)->pins);--static_cast<Bus *>(p)->pins;};
        src.segment=[](void *,uint64_t n,unsigned &len)->uint64_t {len=16384;return 0x200000000ULL+n*2;};
        b.dpu.board=this;
        b.dpu.recover=[](void *,unsigned,uint8_t *) {};
        b.dpu.flip=[](void *,unsigned) {return true;};
        b.dpu.post=[](void *p,unsigned slot) {
            auto *t=static_cast<Bus *>(p);
            // The surface is out of the window before the flip, and one flip at a time.
            assert(!t->pool.pte(Gfx,importVA) && !t->latch);
            t->posts[t->posted++&7]=slot;t->latch=slot;
            return true;
        };
        b.dpu.retire=[](void *p,bool wait) {
            auto *t=static_cast<Bus *>(p);
            if (wait) t->latch=0;
            return t->latch ? 0:1;
        };
        static unsigned clock;
        clock=1000;
        b.trace.stamp=[] {return ++clock;};
        // Where a call waits, the GPU and the panel go on.
        static Bus *world;
        static bool turning;
        world=this;turning=false;
        b.rest=[](unsigned) {
            ++clock;
            if (!turning) return;
            if (!world->rung.empty()) world->turnGpu();
            world->latch=0;
        };
        b.trace.data->nativeDesktop=1;
        assert(b.onNative() && !b.nativeReady());
        submit();
        b.release();
        for (unsigned k=0;k<2;k++) {
            image[k*8192+71]++;
            const bool shown=!b.presentNative(&src,false) && b.present(prepared,packedRow,shadow.data(),panelOut,panelWidth,panelHeight,packedRow,k,false,&src);
            if (nativeTest==9 && k) {
                assert(!shown && !pins && !b.p.verifiedWB && b.p.refusedWB==1 && !b.p.error && !b.p.bad && Broker::read(b.failed)==1);
                sample(b);
                break;
            }
            assert(shown);
            assert(image==output && !pins && b.p.verifiedSource && b.p.verifiedWB==k && b.p.cached==k && b.p.cleaned==1 && !b.dpu.slot);
        }
        if (nativeTest==9) {
            // A read through the caches that shows other bytes: that frame goes the
            // CPU's way, later ones are cleaned from the caches, the GPU goes on.
            assert(view.snoopOff && !b.nativeReady() && !b.presentNative(&src,false));
            assert(b.present(prepared,packedRow,shadow.data(),panelOut,panelWidth,panelHeight,packedRow,1,false,&src) &&
                   b.p.cleaned==2 && !pins && !b.p.error && b.dpu.slot==1);
            b.dpu.retire(this,true);
            assert(b.advanceDisplay(true)==1 && b.claim());
            submit();
            b.release();
            sample(b);
            return;
        }
        assert(b.nativeReady() && b.claim() && view.done==fence);
        // Eight submissions and no more; none has run, none is reported.
        stall=true;
        const unsigned first=fence;
        for (unsigned i=0;i<8;i++) submit();
        submit(4);
        assert(seen[NativeStats::NoRoom]==1 && seen[NativeStats::Flying]==8 && !gate.poll(ctx) && view.done==first);
        // Memory comes and goes while the GPU works.
        NativeBo extra{0xb00300000ull,std::vector<unsigned>(page/4)};
        nativeBos.push_back(&extra);
        assert(!gate.map(ctx,out+page,page,true,phys,&extra) && !gate.unmap(ctx,out+page,page));
        b.release();
        // The frame: a place in the ring is left for its copy, and the call returns.
        image[123]++;
        assert(b.presentNative(&src,true) && view.scan==1 && pins==1 && rung.size()==9 && !posted && output!=image && b.nativePending());
        for (unsigned i=0;i<8;i++) {
            assert(target.words[16]==0x101+i-1 || !i);
            turnGpu();
            assert(b.turnNative() && view.done==first+i+1 && !posted && pins==1);
        }
        assert(target.words[16]==value-1 && output!=image);
        turnGpu();
        assert(output==image && b.turnNative() && posted==1 && posts[0]==1 && !pins && b.dpu.slot==1 && b.p.waiting==3);
        // The next frame's rendering and the frame itself while the first flip is not on the panel: it waits.
        assert(b.claim());
        submit();
        b.release();
        image[4567]++;
        assert(b.presentNative(&src,false) && view.next.memory && !view.scan && pins==1 && rung.size()==1 && seen[NativeStats::Deferred]==1);
        assert(b.turnNative() && view.next.memory && b.p.confirmed==0);
        latch=0;
        // It latches: the copy goes behind the rendering, to the other buffer.
        assert(b.turnNative() && !view.next.memory && view.scan==2 && pins==1 && rung.size()==2 && b.p.confirmed==1);
        turnGpu();
        assert(b.turnNative() && posted==1);
        turnGpu();
        assert(b.turnNative() && posted==2 && posts[1]==2 && output==image && !pins);
        // A flip is under way.
        sample(b);
        latch=0;
        assert(!b.turnNative() && b.p.confirmed==2 && b.p.direct==2 && !b.p.waiting && !b.nativePending());
        // Around the end of the ring, frames and copies in turn, the GPU one behind.
        sample(b);
        turning=true;
        for (unsigned i=0;i<120;i++) {
            assert(b.claim());
            submit();
            b.release();
            image[i]++;
            assert(b.presentNative(&src,false));
            if (i%3==0) {assert(b.claim());submit();b.release();}
            while (rung.size()>1) turnGpu();
            latch=0;
            b.turnNative();
        }
        while (!rung.empty()) turnGpu();
        latch=0;
        for (unsigned i=0;i<4 && b.nativePending();i++) {b.turnNative();while (!rung.empty()) turnGpu();latch=0;}
        turning=false;
        assert(!b.nativePending() && !pins && nativeWraps>=1 && !b.p.error && b.claim() && !gate.poll(ctx));
        assert(view.done==fence && seen[NativeStats::Completed]==seen[NativeStats::Submits] && seen[NativeStats::Submits]==fence);
        assert(target.words[16]==value-1 && b.p.confirmed==b.p.submitted && b.p.confirmed==122);
        b.release();
        sample(b);
        assert(b.claim());
        // GMU votes, many times around its queue and the sequence number.
        const unsigned base=requests;
        votesSeen=0;votesOn=true;
        for (unsigned i=0;i<5000;i++) assert(!gate.vote(ctx,1+i%3));
        votesOn=false;
        b.trace.data->native.v[NativeStats::Votes]+=votesSeen;   // as setLevel() of the driver counts them
        assert(requests==base && votesSeen==5000 && gate.vote(ctx,0)==1 && gate.vote(ctx,4)==1);
        // A job of the display's own waits for all of it. So does the end of the service.
        b.release();
        assert(b.claim());
        submit();submit();
        b.release();
        image[99]++;
        assert(b.presentNative(&src,false) && rung.size()==3);
        stall=false;
        while (!rung.empty()) turnGpu();
        assert(b.present(prepared,packedRow,shadow.data(),panelOut,panelWidth,panelHeight,packedRow,1,false,&src) && image==output && !pins && b.dpu.slot);
        assert(view.done==fence && !view.scan);
        b.dpu.retire(this,true);
        image[98]++;
        assert(b.advanceDisplay(true)==1);
        assert(b.presentNative(&src,false) && view.scan && pins==1);
    }
    bool votesOn=false;
    unsigned votesSeen=0;
    bool serving=false;
    unsigned pipesRead=0;
    void displayAt(unsigned base,bool after) {
        bridge.slots=base;litLater=after;
        if (!after) {bridge.dpu.base=base;bridge.dpu.enabled=2;}
    }
    bool litLater=false;    // rc29: the display is lit only when the GPU already runs
    void serve(Broker &b) {
        if (litLater) {
            // The check has passed without the display, and nothing was shown yet.
            assert(b.slots && !b.dpu.base && !b.dpu.enabled && !b.nativeReady() && b.p.calibrated && !b.p.targets && !b.p.flips);
            b.dpu.base=b.slots;
            Broker::store(b.dpu.enabled,2);
        }
        struct Within {bool &on;~Within() {on=false;}} within{serving};
        serving=true;
        if (nativeTest>=10) {nativeShared(b);return;}
        if (nativeTest>=8) {nativeAsync(b);return;}
        if (nativeTest) {nativeSession(b);return;}
        if (directTest) {directSession(b);return;}
        if (mode==NoLayer) return;
        assert(b.p.calibrated==1 && b.claim() && !b.claim());
        assert(!b.execute(SystemCheck,{1024,8}));
        b.release();
        fixture::checkUpload(b);
        fixture::Connection ws(b);
        assert(ws.query()==1);
        fixture::Descriptor a(16384),z(16384);
        assert(!ws.fill(0x83,a,8));
        assert(!ws.transfer(9,a,z) && a.words==z.words);
        assert(!ws.ack(1,7) && b.commandAck==1 && b.p.testFills==1 && b.p.testCopies==1);
        fixture::Connection app(b,false);
        assert(app.query()==1);
        fixture::Descriptor upload(49152),download(49152);
        memset(upload.words.data(),0x3a,49152);
        assert(!app.transfer(1,upload,download) && upload.words==download.words);
        assert(!app.fill(0x83,upload));
        for (auto word:upload.words) assert(word==0x83838383);
        assert(!app.transfer(4,upload,download) && upload.words==download.words);
        assert(b.p.fills==2 && b.p.copies==2);
        std::vector<uint8_t> src(panelBytes,0xa5), out(panelBytes,0x00), back(panelBytes,0x56);
        assert(!b.present(src.data(),packedRow-4,back.data(),out.data(),2880,1920,packedRow,false));
        SurfaceScanout screen{};
        screen.width=panelWidth;screen.height=panelHeight;screen.row=packedRow;
        std::vector<uint8_t> cpu;
        if (b.console) {panelOut=out.data();cpu.resize(panelBytes,0xde);}
        screen.desktop=back.data();screen.output=b.console ? cpu.data():out.data();screen.broker=&b;
        assert(!b.execute(Publish,{64,64,panelWidth-1,0,2,1}));
        assert(!b.execute(Erase,{64,64,0,panelHeight,1,1}));
        assert(!b.execute(Publish,{64,64,~0u,0,1,1}));
        unsigned icon[]={0xff123456,0xff765432}, pixels[2]{};
        screen.cursor=reinterpret_cast<uint8_t *>(pixels);
        SurfaceScanout::Pixels main{src.data(),packedRow,panelWidth,panelHeight};
        SurfaceScanout::Pixels ptr{reinterpret_cast<uint8_t *>(icon),8,2,1},empty{};
        screen.present(&main,&ptr,4,5);
        assert(!memcmp(out.data()+5*packedRow+16,icon,8) && back==src && b.p.dirty==panelBytes);
        assert(!b.execute(Publish,{panelWidth,16,0,0,panelWidth,16,panelBytes}));
        assert(!b.execute(Publish,{64,64,0,0,64,64,bandBytes}));
        src[260]^=1;src.back()^=64;
        screen.present(&main,&ptr,300,40);
        assert(!memcmp(out.data()+40*packedRow+1200,icon,8));
        assert(b.p.cursorFrames==2 && b.p.frames==2 && b.p.dirty==panelBytes+(b.console ? 2*bandBytes:512));
        assert(b.p.partial==1 && b.p.blends==2 && b.p.blendBytes==32768);
        assert(b.p.frameBytes==panelBytes+2*bandBytes);
        unsigned before=b.p.count;
        screen.present(&main,&empty,0,0);
        assert(b.p.unchanged==1 && b.p.count==before+unsigned(!!b.console) && b.p.frames==2);
        assert(out==src && back==src && !screen.cw && !screen.ch);
        if (mode==LongSession) {
            assert(b.p.published==5 && b.p.erases==2);
            assert(b.p.panelTraffic==panelBytes+2*bandBytes+32);
            for (auto c:cpu) assert(c==0xde);
            for (unsigned j=0;j<270;j++) {
                memset(upload.words.data(),j,upload.getLength());
                assert(!app.transfer(1,upload,download) && upload.words==download.words);
            }
            assert(b.p.wraps==3 && b.p.count==288);
            fixture::IOExternalMethodArguments args{};
            args.structureOutputDescriptor=&a;
            assert(!ws.call(12,args) && !ws.ack(1,13));
            assert(a.words[0]==0xff4080bfu && a.words[2048+32]==0xffff4020u);
            assert(!app.fill(0xffb35722u,a,11));
            for (auto px:a.words) assert(px==0xffb35722u);
            assert(b.p.count==290 && b.p.clear==1 && b.p.draw==1 && b.p.probeDraw==1);
            // Submit through both real selector paths with opposite blend
            // modes. Only a matching ring fence may expose the result.
            constexpr unsigned len=2*packedRow;
            fixture::Descriptor packet(page+4+len),reply(len);
            auto *u=packet.words.data();
            u[22]=layerFloat(panelWidth);u[23]=layerFloat(2);
            u[24]=u[25]=layerFloat(1);
            u[1024]=0xff36c2a3;
            uint64_t shape[]={2,1,1,0};
            fixture::IOExternalMethodArguments draw{};
            draw.scalarInput=shape;draw.scalarInputCount=4;
            draw.structureInputDescriptor=&packet;draw.structureOutputDescriptor=&reply;
            u[26]=layerFloat(1);
            assert(!app.call(21,draw) && reply.words[0]==u[1024]);
            shape[3]=1; u[26]=0;
            assert(!ws.call(21,draw) && reply.words[0]==u[1024]);
            assert(b.p.layerApp==1 && b.p.layerWS==1 && b.p.layerIssued==2 && b.p.layerTextured==1 &&
                   b.p.layerOver==1 && b.p.wsDraw==1 && b.p.draw==3 && b.p.count==292);
            shape[3]=2;
            assert(app.call(21,draw)==fixture::kIOReturnBadArgument); // clip extends outside half row
            u[23]=layerFloat(1);
            assert(!app.call(21,draw) && reply.words[0]==u[1024]);
            fixture::Descriptor wide(page+8+len);
            memcpy(wide.words.data(),u,page+4);
            wide.words[26]=layerFloat(1);wide.words[27]=layerFloat(2);
            draw.structureInputDescriptor=&wide;
            shape[3]=7;
            assert(!ws.call(21,draw) && reply.words[0]==u[1024]);
            assert(b.p.halfWS==1 && b.p.halfApp==1 && b.p.layerIssued==4 &&
                   b.p.layerOver==2 && b.p.draw==5 && b.p.count==294);
            // Program.metal through the same path: one image word, an empty
            // program, and every combination of format and blending.
            draw.structureInputDescriptor=&packet;
            memset(u,0,page);
            u[1]=1|1u<<16;
            u[22]=layerFloat(panelWidth);u[23]=layerFloat(1);
            for (unsigned i=0;i<4;i++) {
                shape[3]=8|i;
                assert(!(i&1 ? ws:app).call(21,draw) && reply.words[0]==u[1024]);
            }
            assert(b.p.layerIssued==8 && b.p.programs==4 && b.p.layerOver==4 && b.p.layerTextured==6 && b.p.halfWS==2 && b.p.halfApp==2 &&
                   b.p.draw==9 && b.p.count==298);
            // Four draws of one batch. Slots 4, 4, 0 and 1, three sources.
            fixture::Descriptor many(LayerBatch::head+12),result(8192);
            const unsigned order[]={4,4,0,1};
            for (unsigned i=0;i<4;i++) {
                auto *t=many.words.data()+4*i,*v=many.words.data()+1024*(i+1);
                t[0]=order[i]<4 ? order[i]:8;t[1]=t[2]=1;t[3]=i ? i-1:0;
                if (order[i]<4) v[24]=v[25]=v[26]=layerFloat(1);
                else v[1]=1|1u<<16;
                v[20]=layerFloat(64+i);v[21]=layerFloat(i);v[22]=layerFloat(80);v[23]=layerFloat(4);
            }
            for (unsigned i=0;i<3;i++) many.words[LayerBatch::head/4+i]=0xff000010+i;
            uint64_t window[]={4,4,64,16,1024,0},finished=0;
            draw={};
            draw.scalarInput=window;draw.scalarInputCount=6;draw.scalarOutput=&finished;draw.scalarOutputCount=1;
            draw.structureInputDescriptor=&many;draw.structureOutputDescriptor=&result;
            cleaned.clear();dropped.clear();
            const unsigned rung=doorbells;
            // The first one both ways, to compare them.
            assert(!ws.call(36,draw) && finished==4 && b.p.batches==1 && b.p.layerIssued==16 && b.p.count==306);
            assert(doorbells-rung==5 && b.p.chains==1 && b.p.chained==4 && b.p.chainChecked==1 && !b.p.chainOff);
            const std::array<unsigned,4> rows{256,packedRow,64,4};
            assert(cleaned.size()==2 && dropped.size()==2);
            for (unsigned i=0;i<2;i++) assert(cleaned[i]==rows && dropped[i]==rows);
            for (unsigned y=0;y<4;y++) for (unsigned x=0;x<256;x++)
                assert(result.words[y*256+x]==(x==64+y ? 0xff000010+(y ? y-1:0):0));
            assert(b.claim() && !b.detach());
            b.release();
            assert(!b.claim());
        }
    }
    // Selector 37. Both sides of a move from the registers alone, through the
    // leaves the GPU would use. No size, address or offset is assumed.
    const unsigned *slots=nullptr;
    unsigned slotCount=0,moved=0,chainDraw=0,slotsSeen=0;
    void move(std::map<unsigned,unsigned> &state) {
        const unsigned to=state[0x8c18],pitch=state[0x8c1a]*64,x0=state[0x8505]&65535,y0=state[0x8505]>>16;
        const unsigned x1=state[0x8506]&65535,y1=state[0x8506]>>16;
        const bool solid=state[0x8c00]&128;
        assert(x1>=x0 && y1>=y0 && !state[0x8c01] && !state[0x8c19] && (to==resultVA || to==exportVA));
        assert(pool.pte(Gfx,exportVA)==0 || to==exportVA);
        unsigned color=0;
        for (unsigned c=0;c<4;c++) color|=state[0x8c2c+c]<<(8*c);
        const unsigned from=state[0xb2c2],row=state[0xb2c4]>>3,sx=state[0x8501]>>8,sy=state[0x8503]>>8;
        if (!solid) {
            bool window=to!=resultVA && from==resultVA;
            for (unsigned k=0;to==resultVA && k<readWindows;k++) window|=from==windowBase(readWindow(k));
            assert(window && !state[0xb2c3]);
            assert(row==(state[0xb2c1]&32767)*4 && state[0x8502]>>8==sx+x1-x0 && state[0x8504]>>8==sy+y1-y0);
            assert(sx+x1-x0<(state[0xb2c1]&32767) && sy+y1-y0<(state[0xb2c1]>>15));
        }
        for (unsigned y=y0;y<=y1;y++) for (unsigned x=x0;x<=x1;x++) {
            const unsigned at=to+y*pitch+4*x;
            assert((pool.pte(Gfx,at)&4095)==sharedPage && 4*x<pitch);
            const unsigned src=from+(sy+y-y0)*row+4*(sx+x-x0);
            if (!solid) assert((pool.pte(Gfx,src)&4095)==(to==resultVA ? snoopReadOnly:sharedPage));
            *pool.translate(Gfx,at)=solid ? color:*pool.translate(Gfx,src);
            if (x==x0+9 && y==y0+3 && directTest==(to==exportVA ? 13:12)) *pool.translate(Gfx,at)^=1;
        }
        lost|=directTest==11 && to==exportVA;
        ++moved;
    }
    void placedSession(Broker &b) {
        using fixture::caller;
        constexpr unsigned size=panelBytes;
        struct Block {
            unsigned *data;
            Block(unsigned n,unsigned seed):data(static_cast<unsigned *>(aligned_alloc(16384,n))) {
                for (unsigned i=0;i<n/4;i++) data[i]=i*seed;
                caller.ranges.push_back({reinterpret_cast<unsigned char *>(data),n,true});
            }
            ~Block() {free(data);}
        } surface(size,0x01000193),canvas(size,0x00a24baf),image(size,0x05bd1e95);
        const auto place=[](Block &k,unsigned pitch=packedRow,unsigned height=panelHeight) {
            return LayerPlan::Place{uintptr_t(k.data),pitch,height};
        };
        constexpr unsigned order[]={4,0};
        slots=order;slotCount=2;slotsSeen=0;
        fixture::Connection ws(b),app(b,false);
        assert(ws.query()==1);
        fixture::Descriptor in(LayerBatch::head+64);
        uint64_t info[]={2,64,64,256,packedRow,0},done=0;
        fixture::IOExternalMethodArguments a{};
        a.scalarInput=info;a.scalarInputCount=6;a.scalarOutput=&done;a.scalarOutputCount=1;a.structureInputDescriptor=&in;
        auto &plan=*reinterpret_cast<LayerPlan *>(in.words.data()+LayerPlan::word);
        plan={};
        plan.loads=3;plan.images=1;plan.top=100;plan.store=1;
        plan.load[0]={place(surface),64,100,256,64,0,1};
        plan.load[1]={place(canvas),100,110,50,20,0,1};
        plan.load[2]={{},70,150,9,4,0xff123456,0};
        plan.image[0]=place(image);
        plan.stage=place(canvas);plan.target=place(surface);
        for (unsigned i=0;i<2;i++) {
            auto *t=in.words.data()+4*i,*v=in.words.data()+1024*(i+1);
            t[0]=i ? 0:8;t[1]=i ? 1:panelWidth;t[2]=i ? 1:panelHeight;t[3]=i ? 2:LayerPlan::imported;
            if (i) v[24]=v[25]=v[26]=layerFloat(1);
            else v[1]=panelWidth|panelHeight<<16;
            v[20]=layerFloat(72+i);v[21]=layerFloat(3+i);v[22]=layerFloat(80);v[23]=layerFloat(9);
        }
        in.words[LayerBatch::head/4+2]=0xffabcdef;
        // The first request compares everything, later ones wrap the ring.
        const auto expect=[&](bool visible) {
            std::vector<unsigned> want(surface.data,surface.data+size/4);
            for (unsigned y=110;y<130;y++) for (unsigned x=100;x<150;x++) want[y*panelWidth+x]=canvas.data[y*panelWidth+x];
            for (unsigned y=150;y<154;y++) for (unsigned x=70;x<79;x++) want[y*panelWidth+x]=0xff123456;
            want[103*panelWidth+72]=image.data[0];
            if (visible) want[104*panelWidth+73]=0xffabcdef;
            return want;
        };
        const auto quiet=[&] {
            assert(!caller.live && !caller.wired && !in.prepared && Broker::read(b.state)==Broker::Open);
            for (unsigned off=0;off<panelBytes;off+=page) assert(!pool.pte(Gfx,importVA+off) && !pool.pte(Gfx,exportVA+off));
            for (unsigned off=0;off<panelBytes;off+=page) {
                assert((pool.pte(Gfx,sourceVA+off)&4095)==metalReadOnly);
                assert((pool.pte(Gfx,sourceVA+off)&0xffffff000ull)==pool.phys(0)+uint64_t(reinterpret_cast<char *>(pool.translate(Gfx,sourceVA+off))-static_cast<char *>(pool.ptr(0))));
            }
        };
        if (directTest>=11) {
            const auto want=expect(true);
            image.data[0]=want[103*panelWidth+72];
            const std::vector<unsigned> old(surface.data,surface.data+size/4);
            const unsigned issued=b.p.layerIssued;
            const int rc=ws.call(37,a);
            auto &p=b.p;
            if (directTest==14) {
                // The last job of a chain never ends. No image was in reach.
                assert(rc==fixture::kIOReturnIOError && !done && p.error && !p.layerStores && !p.rescued && !p.chained);
                assert(!memcmp(surface.data,old.data(),size) && Broker::read(b.state)==Broker::Failed);
            } else if (directTest==15) {
                // It draws something else. The request is drawn a third time.
                assert(!rc && done==2 && p.chainOff==1 && !p.chainChecked && p.chains==1 && !p.rescued && !p.directBad);
                assert(!memcmp(surface.data,want.data(),size) && p.layerIssued-issued==6);
                quiet();
                const unsigned rung=doorbells;
                assert(!ws.call(37,a) && done==2 && doorbells-rung==6 && p.chains==1);
                quiet();slots=nullptr;caller={};
                return;
            } else if (directTest==12) {
                // Nothing drawn over a wrong background is ever visible.
                assert(rc==fixture::kIOReturnNoMemory && !done && !p.layerStores && p.directBad==1 && p.directOff);
                assert(!memcmp(surface.data,old.data(),size));
                quiet();
            } else {
                assert(!rc && done==2 && p.rescued==1 && !memcmp(surface.data,want.data(),size));
                assert(p.directBad==(directTest==13) && p.directOff==(directTest==13));
                if (directTest==13) quiet();
                // The GPU may still own these pages. They stay wired.
                else assert(p.error && caller.live==1 && caller.wired==1 && Broker::read(b.state)==Broker::Failed);
            }
            const auto n=p.count;
            assert(ws.call(37,a)==(directTest==11 || directTest==14 ? fixture::kIOReturnBusy:fixture::kIOReturnUnsupported) && p.count==n);
            slots=nullptr;
            return;
        }
        const unsigned firstMove=moved,firstBell=doorbells;
        for (unsigned round=0;round<40;round++) {
            for (unsigned i=0;i<size/4;i+=4099) surface.data[i]^=round;
            const auto want=expect(true);
            image.data[0]=want[103*panelWidth+72];
            const std::vector<unsigned> before(canvas.data,canvas.data+size/4);
            assert(!ws.call(37,a) && done==2);
            assert(!memcmp(surface.data,want.data(),size) && !memcmp(canvas.data,before.data(),size));
            image.data[0]=0xff000000|round*77;
            if (!round || round==39) quiet();
        }
        auto &p=b.p;
        // Drawn twice once. Job by job in requests 1, 16 and 32.
        assert(p.directs==40 && p.loads==82 && p.fillsLayer==41 && p.layerStores==40 && p.images==41 && moved-firstMove==163);
        assert(p.chainChecked==1 && !p.chainOff && p.chained==38*5 && p.chains>=38 && p.chains<=38+p.wraps);
        assert(doorbells-firstBell==3*5+40+p.chains);
        assert(p.directChecked==3 && !p.directBad && !p.directOff && !p.directDenied && !p.rescued && p.wraps>=2);
        // The display waits: the finished part is kept in private.
        const auto part=expect(false);
        const std::vector<unsigned> before(surface.data,surface.data+size/4);
        b.urgent=1;p.chainOff=1;
        assert(!ws.call(37,a) && done==1 && p.yields==1);
        b.urgent=p.chainOff=0;
        assert(!memcmp(surface.data,before.data(),size));
        for (unsigned y=100;y<164;y++) assert(!memcmp(canvas.data+y*panelWidth+64,part.data()+y*panelWidth+64,1024));
        quiet();
        // Another process, an address it cannot write, and unproven snooping.
        const auto n=p.count;
        assert(app.query()==1 && app.call(37,a)==fixture::kIOReturnUnsupported && p.count==n);
        caller.ranges[0].writable=false;
        assert(ws.call(37,a)==fixture::kIOReturnNoMemory && p.count==n && p.directDenied==1 && p.directWhy==1);
        caller.ranges[0].writable=true;
        const auto proven=p.proven;
        p.proven=0;
        assert(ws.call(37,a)==fixture::kIOReturnUnsupported && p.count==n);
        p.proven=proven;
        quiet();
        // The display's own imports still work next to it.
        assert(!memcmp(surface.data,before.data(),size));
        slots=nullptr;
        caller={};
    }
    void privateCopy(unsigned *r,unsigned tail) {
        unsigned pos=regs[0x806];
        if (nativeTest && nativeAt(r,tail<=pos ? 0:pos)) {nativeJob(r,tail);return;}
        if (tail<=pos) {
            assert(tail && !(tail%90) && tail<=90*maxChain && pos>(nativeTest>=8 ? 8192u-180-maxPacketWords:7954u) && pos<=8044);
            assert((r[pos]>>28)==7 && ((r[pos]>>16)&127)==0x10 && (r[pos]&16383)==8191-pos);
            for (++pos;pos<8192;pos++) assert(!r[pos]);
            pos=0;
        }
        ++doorbells;chainDraw=0;
        jobsRung=(tail-pos)/90;
        // A chain is prepared as a whole, before the first of its doorbells.
        if (!written.empty()) lately=std::move(written);
        written.clear();
        if (tail-pos>90) {
            // A chain: strictly one after the other, each by the same rules.
            assert(!((tail-pos)%90) && tail-pos<=90*maxChain && (tail-pos)/90<=8192/90);
            const unsigned most=(tail-pos)/90;
            for (unsigned i=0;i<most;i++,pos+=90) {
                regs[0x806]=pos;
                // The render thread waits for a signed difference. A value left
                // by the job before must not satisfy it.
                const unsigned mine=r[pos]==packet(0x10,42) ? r[pos+47+27]:slotToken(r+pos);
                assert(int(*pool.translate(Gfx,rbStamp)-mine)==-1 && *pool.translate(Gfx,stamp)==mine-1);
                if (directTest==14 && i==most-1) {lost=true;return;}
                slotJob(r,pos,pos+90,i);
                if (directTest==15 && i==most-1) *lastPixel^=1;
            }
            regs[0x806]=tail;
            return;
        }
        slotJob(r,pos,tail,0);
    }
    unsigned doorbells=0,jobsRung=0,*lastPixel=nullptr;
    unsigned slotToken(const unsigned *slot) {
        for (unsigned i=0;i<90;i++) if (slot[i]==rbStamp && !slot[i+1]) return slot[i+2];
        assert(false);return 0;
    }
    void slotJob(unsigned *r,unsigned pos,unsigned tail,unsigned link) {
        unsigned writes=0;
        std::map<unsigned,unsigned> state;
        if (r[pos]==packet(0x10,42)) {
            assert(mode==LongSession && tail-pos==90);
            for (unsigned i=1;i<43;i++) assert(!r[pos+i]);
            regs[0x806]=pos+43;
            if (r[pos+54]==994 || r[pos+54]==996) {
                // Check all eight relocated IBs, data and code page permissions.
                // Model the result fence, never claim this emulates IR3.
                auto *ib=r+pos+47;
                // The jobs above run slots 0..3, then 4..7, in order.
                // A batch follows with the slots listed here.
                unsigned i=bridge.p.layerIssued+chainDraw++;
                constexpr unsigned batch[]={4,4,0,1};
                if (slots) i=slots[slotsSeen++%slotCount];
                else {
                    assert(i<16);
                    if (i>=8) i=batch[(i-8)%4];
                }
                const unsigned base=layerSlot(i);
                const bool lane=ib[5]!=base+0x4000;
                assert((r[pos+54]==996)==(i>=4) && ib[20] && ib[20]==ib[27] && ib[20]==ib[32]);
                // A chain that meets the end of the ring goes on in the next one.
                const unsigned which=(ib[5]-laneVA)/laneStride;
                assert(lane ? which<maxChain && ib[5]==laneAddress(which) && which>=link:jobsRung==1);
                for (unsigned j=0;j<layerStride(i);j+=page)
                    assert((pool.pte(Gfx,base+j)&4095)==metalReadOnly);
                for (unsigned j=0;j<layerStride(i)/4;j++)
                    assert(*pool.translate(Gfx,base+4*j)==layerWord(i,j));
                // Follow the addresses of the block, as the GPU would.
                const auto word=[&](unsigned j) {return *pool.translate(Gfx,ib[5]+4*j);};
                const unsigned self=i<4 ? 700:702,constants=word((word(self)-ib[5])/4),source=word((word(self+6)-ib[5])/4+2);
                assert(word(self)==ib[5]+4032 && word(self+6)==ib[5]+4416 && word(1104)==constants);
                for (unsigned j=0;j<layerBlock;j++) if (j!=self && j!=self+6 && j!=1008 && j!=1104 && j!=1106)
                    assert(word(j)==layerWord(i,4096+j));
                assert(lane ? constants==ib[5]+2*page:constants==uniformVA && source==sourceVA);
                assert(writtenBack(pool.translate(Gfx,constants),page));
                for (unsigned j=0;lane && j<2*page;j+=page) assert(writtenBack(pool.translate(Gfx,ib[5]+j),page));
                for (unsigned j=0;lane && j<laneStride;j+=page) assert((pool.pte(Gfx,ib[5]+j)&4095)==metalReadOnly);
                assert((pool.pte(Gfx,constants)&4095)==metalReadOnly);
                const unsigned how=pool.pte(Gfx,source)&4095;
                assert(how==(source>=sourceVA && source<sourceVA+panelBytes && !bridge.span.imported ? metalReadOnly:snoopReadOnly));
                // Texels are written once and may then serve several draws.
                if (lane && how==metalReadOnly) assert(writtenBack(pool.translate(Gfx,source),4));
                const unsigned x=layerWhole(*pool.translate(Gfx,constants+20*4)),y=layerWhole(*pool.translate(Gfx,constants+21*4));
                assert(*pool.translate(Gfx,constants+22*4)==layerFloat(x ? 80:panelWidth));
                lastPixel=pool.translate(Gfx,resultVA+y*packedRow+4*x);
                *lastPixel=*pool.translate(Gfx,source);
                *pool.translate(Gfx,fence+192)=*pool.translate(Gfx,fence+64)=ib[20];
                *pool.translate(Gfx,fence+128)=3;
                regs[0x806]=tail;
                return;
            }
            // A calibration job: the only one whose neighbouring source
            // pages have different attributes. The first page tells the round.
            if (canWitness() && !pins && pool.pte(Gfx,importVA) && pool.pte(Gfx,importVA+page) &&
                (pool.pte(Gfx,importVA)&4095)!=(pool.pte(Gfx,importVA+page)&4095)) {
                using T=Trial<Bus,Pool>;
                unsigned *ib=r+pos+47;
                unsigned k=(pool.pte(Gfx,importVA)&4095)==snoopReadOnly;
                assert(k==(bridge.p.tests&1) && bridge.p.tests<2*T::witnessAttempts);
                assert(ib[5]==windowVA+0x4000 && ib[7]==1084 && !pins);
                for (unsigned off=0;off<panelBytes;off+=page) {
                    bool wb=Tables<Pool>::witnessWB(off/page,k);
                    assert((pool.pte(Gfx,importVA+off)&4095)==(wb ? snoopReadOnly:metalReadOnly));
                    assert(pool.translate(Gfx,importVA+off)==pool.translate(Gfx,sourceVA+off));
                    auto *dst=pool.translate(Gfx,resultVA+off);
                    memcpy(dst,pool.translate(Gfx,sourceVA+off),page);
                    if (off<T::witnessBytes && directTest!=5 && (directTest<8 || directTest>=11) && (!wb || directTest==6))
                        for (unsigned i=7*k;i<page/4;i+=16) dst[i]=T::before((off/4)+i);
                }
                *pool.translate(0,fence+192)=*pool.translate(0,fence+64)=ib[20];
                *pool.translate(0,fence+128)=3;
                regs[0x806]=tail;
                return;
            }
            if (directTest && directTest!=3) {
                // Decode the actual user-independent indexed packet before
                // modelling the pixel output. No GPU timing is simulated.
                unsigned *ib=r+pos+47;
                unsigned slot=bridge.p.indexed;
                unsigned arena=0x10048000+32768*slot;
                unsigned dest=slot==0 ? resultVA:slot==1 ? flipVA:flipVA+flipStep;
                assert(slot<3 && pins==1 && ib[5]==arena+0x4000 && ib[7]==1084);
                assert(ib[20]==ib[27] && ib[27]==ib[32] && ib[20] && ib[20]!=0x5ab11ead);
                assert(ib[18]==fence+192 && ib[25]==ib[18] && ib[30]==fence+64);
                for(unsigned i=0;i<32768;i+=4096) assert((pool.pte(0,arena+i)&4095)==0xec3);
                for(unsigned i=0;i<1184;i++)
                    assert(*pool.translate(0,ib[5]+4*i)==snapWindow[1219*slot+i]);
                assert(*pool.translate(0,arena+0x7800)==65536 && *pool.translate(0,arena+0x7804)==2);
#ifdef M7_LOCAL_IMAGES
                auto *cmd=pool.translate(0,ib[5]);
                assert(cmd[352]==dest && cmd[360]==dest && cmd[465]==dest &&
                       cmd[588]==arena+0x6000 && cmd[617]==arena+0x7000);
                assert(*pool.translate(0,ib[5]+1056*4)==arena+0x7800);
                assert(*pool.translate(0,ib[5]+1088*4)==importVA);
#endif
                for(unsigned off=0;off<panelBytes;off+=page) {
                    uint64_t expected=0x200000000ULL+2*(off&~16383u)+(off&16383u);
                    assert(pool.pte(Gfx,importVA+off)==(expected|(snooped() ? snoopReadOnly:metalReadOnly)|panelXN));
                    if (slot) assert(pool.pte(Gfx,dest+off)==
                        ((bridge.dpu.base+(slot-1)*panelBytes+off)|panelXN|sharedPage));
                    void *dst=slot ? panelOut+off:static_cast<void *>(pool.translate(Gfx,resultVA+off));
                    memcpy(dst,prepared+off,page);
                }
                if (directTest==2) pool.translate(Gfx,resultVA)[32]^=1;
                *pool.translate(0,fence+192)=*pool.translate(0,fence+64)=ib[20];
                *pool.translate(0,fence+128)=3;
                regs[0x806]=tail;
                return;
            }
            triangle(r,tail);
            return;
        }
        assert(tail-pos==90 && !pool.pte(0,sourceVA+panelBytes) && !pool.pte(0,resultVA+panelBytes));
        assert((pool.pte(0,sourceVA)&4095)==0xec3 && (pool.pte(0,resultVA)&4095)==0xe43);
        while (pos<tail) {
            unsigned h=r[pos++],n=h&((h>>28)==4 ? 127:16383);
            assert(pos+n<=tail);
            auto *v=r+pos;
            pos+=n;
            if ((h>>28)==4) {
                for (unsigned j=0;j<n;j++) state[((h>>8)&0x3ffff)+j]=v[j];
                continue;
            }
            unsigned op=(h>>16)&127;
            if (op==0x2c) {
                unsigned w=state[0xb2c1]&32767, ht=state[0xb2c1]>>15;
                assert(n==1 && v[0]==3 && ++writes==1);
                if (slots) {move(state);continue;}
                if (state[0xb2c2]==importVA) {
                    // rc22: a frame that waits for the panel is held as well.
                    assert(directTest && w==panelWidth && ht==panelHeight &&
                           pins==(nativeTest>=8 && bridge.trace.data->view.next.memory ? 2u:1u));
                    unsigned va=state[0x8c18];
                    assert(va==resultVA || va==flipVA || va==flipVA+flipStep);
                    // rc22, the native route: the first frame past the caches, later ones through them.
                    const unsigned how=nativeTest>=8 && bridge.p.verifiedSource && !bridge.trace.data->view.snoopOff ? snoopReadOnly:metalReadOnly;
                    for (unsigned off=0;off<panelBytes;off+=page) {
                        uint64_t expected=0x200000000ULL+2*(off&~16383u)+(off&16383u);
                        assert(pool.pte(Gfx,importVA+off)==(expected|how|panelXN));
                        assert(!pool.pte(Micro,importVA+off));
                        if (va!=resultVA) assert(pool.pte(Gfx,va+off)==
                            ((bridge.dpu.base+(va==flipVA ? 0:panelBytes)+off)|panelXN|sharedPage));
                        void *dst=va==resultVA ? static_cast<void *>(pool.translate(Gfx,resultVA+off)):panelOut+off;
                        memcpy(dst,prepared+off,page);
                    }
                    if (directTest==2 || (nativeTest==9 && how==snoopReadOnly && va==resultVA)) pool.translate(Gfx,resultVA)[32]^=1;
                    continue;
                }
                if (state[0x8c18]==panelVA) {
                    assert(panelOut && bridge.console && !state[0x8c19] && !state[0x8c01] &&
                           state[0x8c1a]==panelWidth/16);
                    unsigned x=state[0x8505]&65535,y=state[0x8505]>>16;
                    unsigned nx=1+(state[0x8506]&65535)-x,ny=1+(state[0x8506]>>16)-y;
                    assert(nx<=w && ny<=ht && x+nx<=panelWidth && y+ny<=panelHeight);
                    unsigned from=state[0xb2c2];
                    assert((from==resultVA || from==sourceVA || from==resultVA+bandBytes) &&
                           !state[0xb2c3] && state[0xb2c4]==w*32);
                    assert(state[0x8502]==(nx-1)*256 && state[0x8504]==(ny-1)*256);
                    assert(!pool.pte(0,panelVA-page) && !pool.pte(0,panelVA+panelBytes));
                    for (unsigned j=0;j<ny;j++) {
                        unsigned off=((y+j)*panelWidth+x)*4;
                        assert(pool.pte(0,panelVA+off)==((bridge.console+(off&~4095u))|panelXN|sharedPage));
                        memcpy(panelOut+off,pool.translate(0,from+j*w*4),nx*4);
                    }
                    continue;
                }
                if (state[0x8c00]&128) {
                    assert(!state[0x8c01] && !state[0x8505] && state[0x8c18]==resultVA);
                    w=1+(state[0x8506]&65535);ht=1+(state[0x8506]>>16);
                    assert(w==1024 && ht>=4 && ht<=1024 && state[0x8c1a]==64);
                    unsigned rgba=0;
                    for (unsigned c=0;c<4;c++) {
                        assert(state[0x8c2c+c]<=255);
                        rgba|=state[0x8c2c+c]<<(8*c);
                    }
                    for (unsigned i=0;i<w*ht*4;i+=4096) {
                        auto *dst=pool.translate(0,resultVA+i);
                        for (unsigned j=0;j<1024;j++) dst[j]=rgba;
                    }
                    continue;
                }
                bool over=state[0x8c01]!=0;
                if (over) {
                    assert(state[0x8c01]==(1|(1<<6)|(7<<14)|(1<<19)|(7u<<27)));
                    assert(w==ht && (w==64 || w==128 || w==256));
                } else assert((w==2880 && ht && ht<=1920 && ht%16==0) || (w==1024 && ht>=4 && ht<=1024));
                assert(state[0x8c18]==resultVA && !state[0x8c19] && state[0x8c1a]==w/16);
                assert(state[0xb2c2]==sourceVA && !state[0xb2c3] && state[0xb2c4]==w*32);
                assert(!state[0x8505] && state[0x8506]==((ht-1)<<16 | (w-1)));
                assert(state[0x8502]==(w-1)*256 && state[0x8504]==(ht-1)*256);
                for (unsigned i=0;i<w*ht*4;i+=4096) {
                    auto *source=pool.translate(0,sourceVA+i);
                    auto *dest=pool.translate(0,resultVA+i);
                    if (!over) memcpy(dest,source,4096);
                    else for (unsigned k=0;k<1024;k++) {
                        unsigned value=0;
                        for (unsigned c=0;c<=24;c+=8) {
                            unsigned x=(source[k]>>c)&255,y=(dest[k]>>c)&255;
                            unsigned z=x+(y*(255-(source[k]>>24))+127)/255;
                            value|=(z>255 ? 255:z)<<c;
                        }
                        dest[k]=value;
                    }
                }
                if (fault==StreamWrong) *pool.translate(0,resultVA+4)^=1;
            } else if (op==0x3d) {
                assert(n==3 && v[0]==progress && !v[1]);
                *pool.translate(0,progress)=v[2];
            } else if (op==0x46 && n==4) {
                assert((v[1]==stamp || v[1]==rbStamp) && !v[2] && writes);
                if (fault!=StreamFence && !lost) *pool.translate(0,v[1])=v[3];
            } else if (op==0x10) assert(n==5);
            else assert(op==0x46 || op==0x17 || op==0x26 || op==0x12);
        }
        if (fault!=StreamStall) regs[0x806]=tail;
    }
    CursorLayer layer{};
    unsigned blits=0, rendered=0, passes=0;
    CursorLayer *cursor() {return mode==NoLayer ? nullptr:&layer;}
    SurfaceScanout scan{};
    Words desktop=Words(96*96),fb=Words(96*96),sprite=Words(tileCount),source=Words(tileCount);
    void pauseLayer() {
        us+=2000;assert(us<9000000);
        if (layer.get()==CursorLayer::Wanted && mode!=Hidden) {
            assert(!drops && passes>=3 && layer.advertised);
            scan.layer=&layer;
            scan.width=scan.height=96;scan.row=384;scan.ready=true;
            scan.desktop=reinterpret_cast<uint8_t *>(desktop.data());
            scan.output=reinterpret_cast<uint8_t *>(fb.data());
            scan.cursor=reinterpret_cast<uint8_t *>(sprite.data());
            for (unsigned j=0;j<tileCount;j++) {
                desktop[(j/64+8)*96+8+j%64]=0xff647281u+j;
                source[j]=(j&1) ? 0x803f1f1fu:0xff74aa35u;
            }
            if (!scan.cw) {
                layer.motion(14,11,true);assert(layer.applyMotion(scan));
                layer.recordSwap(true,true);
                SurfaceScanout::Pixels ptr{reinterpret_cast<uint8_t *>(source.data()),256,64,64};
                scan.present(nullptr,&ptr,-6,-3);
            } else scan.drawCursor(false);
            assert(layer.get()==CursorLayer::Ready && scan.x==8 && scan.y==8);
        } else if (layer.get()==CursorLayer::Rendered && mode!=Unconsumed) {
            if (mode==Moving) layer.motion(15,11,true);
            // Remove the CPU output so only a successful present can satisfy this check.
            if (mode!=Moving) for (auto &v:fb) v=0;
            assert(layer.present(scan)==(mode!=Moving));
            for (unsigned j=0;j<tileCount;j++) {
                unsigned k=(j/64+8)*96+8+j%64;
                assert(layer.image[j]==CursorLayer::over(source[j],desktop[k]));
                assert(fb[k]==layer.image[j]);
            }
            rendered++;
            if (mode==Moving) {layer.motion(14,11,true);assert(layer.applyMotion(scan));}
        }
    }
    // Decode the submitted PM4 stream, never fill a tile from the oracle.
    // Model 4 KiB pages separately even when a linear image crosses them.
    unsigned triangles=0;
    void triangle(unsigned *r,unsigned tail) {
        unsigned start=regs[0x806];
        assert(++triangles<=(mode==LongSession ? 2u:1u) && tail==start+47 && r[start+2]==0 && r[start+3]==1);
        auto *ib=r+start+4;
        assert(ib[4]==0x70bf8003 && ib[5]==0x1002c000 && ib[7]==1080);
        unsigned mark=ib[20];
        assert(mark && mark==ib[27] && mark==ib[32] && mark!=0x5ab11ead);
        assert(ib[18]==fence+192 && ib[25]==ib[18] && ib[30]==fence+64);
        for (unsigned va=0x10028000;va<ring;va+=4096) assert((pool.pte(0,va)&4095)==0xec3);
        assert((pool.pte(0,target)&4095)==0xe43);
        for (unsigned i=0;i<1080;i++) assert(*pool.translate(0,ib[5]+4*i)==snapTriangle[i]);
#ifdef M7_LOCAL_IMAGES
        auto *cmd=pool.translate(0,ib[5]);
        assert(cmd[352]==target && cmd[465]==target && cmd[588]==0x1002e000 &&
               cmd[617]==0x1002f000 && cmd[1049]==0x1002e180 && cmd[1054]==3);
        assert(ib[16]==packet(0x46,4) && ib[23]==packet(0x14,4) && ib[28]==ib[16]);
#endif
        if (fault==TriangleStall) return;
        for (int y=0;y<64;y++) for (int x=0;x<64;x++) {
            auto *v=pool.translate(0,target+4*(64*y+x));
            assert(*v==(triangles==1 ? signature:0u));
            // Independent row spans, including empty top and bottom rows.
            int half=y>=8 && y<56 ? (y-7)/2:0;
            if (fault!=TriangleMissing)
                *v=x>=32-half && x<32+half ? 0xffff4020:0xff4080bf;
        }
        if (fault==TriangleWrong) *pool.translate(0,target+8320)^=1;
        if (fault==TriangleSource) *pool.translate(0,snapVS)^=1;
        if (fault==TriangleGuard) *pool.translate(0,guard0)^=1;
        if (fault!=TriangleBV) *pool.translate(0,fence+192)=mark;
        if (fault!=TriangleBR) *pool.translate(0,fence+64)=mark;
        *pool.translate(0,fence+128)=3;
        regs[0x806]=tail;
    }
    void renderCommands(unsigned *r,unsigned tail) {
        unsigned pos=regs[0x806], marker=0, events=0, draws=0;
        bool fenced=false,rbDone=false;
        std::map<unsigned,unsigned> state;
        ++passes;
        assert(!regs[0x81c] && regs[0x8e09]==0xfc00000 && regs[0xe01]==0x80080000 &&
            regs[0xf01]==0x1000 && regs[0xf02]==0x800 && regs[0xe12]==0x10240e0);
        bool retry=mode==SurfaceR7 || fault==BadRect || fault==ZeroTiles || fault==LostRetryFence;
        bool swatches=retry && passes==2;
        unsigned job=passes-unsigned(retry && passes>1);
        if (job==4) return triangle(r,tail);
        bool probe=job>4 && layer.get()==CursorLayer::Closed;
        if (fault==BlitStall) return;
        if (fault==BlitFault) {inject(0,0x408,target,0x13);return;}
        if (fault==PipeFault || (fault==MismatchFault && passes==3)) regs[0x8b7]=4;
        if (fault==BlitBusy) regs[0x12]=4;
        while (pos<tail) {
            auto h=r[pos++];
            if ((h>>28)==4) {
                unsigned reg=(h>>8)&0x3ffff,n=h&127;
                assert(n && n<=tail-pos && (__builtin_popcount(h&255)&1));
                assert(((__builtin_popcount(reg)+((h>>27)&1))&1)==1);
                for (unsigned i=0;i<n;i++) {
                    unsigned key=reg+i;
                    assert(key==0xab1f || key==0xab02 || key==0xb182 || key==0xb183 ||
                           key==0x88f1 || key==0x8c34 || key==0xb2d1 ||
                           key==0x88e5 || key==0x8c01 || key==0x8c00 || key==0x8500 ||
                           key==0xb2d2 || key==0xa9bf || (key>=0x8c17 && key<=0x8c1a) ||
                           (key>=0xb2c0 && key<=0xb2c4) || (key>=0x8501 && key<=0x8506) ||
                           (key>=0x8c2c && key<=0x8c2f));
                    state[key]=r[pos++];
                }
                continue;
            }
            unsigned op=h>>16&127,n=h&0x3fff;
            assert(h>>28==7 && (__builtin_popcount(h&0xffff)&1) &&
                   (__builtin_popcount((h>>16)&255)&1) && n<=tail-pos);
            auto *v=r+pos;pos+=n;
            if (op==0x17) assert(n==1 && v[0]==0x8000001);
            else if (op==0x12 || op==0x26) assert(!n);
            else if (op==0x3d) {
                assert(n==3 && v[0]==fence+128 && !v[1] && v[2]==++marker);
                if (fault!=NoProgress) *pool.translate(0,v[0])=v[2];
            } else if (op==0x46) {
                constexpr unsigned sequence[]={0x19,0x18,0x33,0x8000016,0x21,0x31,0x8000004};
                assert(events<7 && v[0]==sequence[events++]);
                if (n==1) {assert(events!=4 && events!=7);continue;}
                assert(n==4 && !v[2] && v[3]);
                if (events==4) {
                    assert(v[1]==fence+192 && marker==2 && draws);
                    if (fault!=MissingRb) *pool.translate(0,v[1])=v[3];
                    rbDone=true;
                } else {
                    assert(events==7 && v[1]==fence+64 && marker==3 && rbDone);
                    if (fault!=BlitNoFence && !(swatches && fault==LostRetryFence)) *pool.translate(0,v[1])=v[3];
                    fenced=true;
                }
            } else {
                assert(op==0x2c && n==1 && v[0]==3 && marker==1 && events==3);
                assert(state.at(0xab1f)==0x3f && state.at(0xb182)==4 && !state.at(0xb183) &&
                       state.at(0x88f1)==1 && !state.at(0x8c34) && !state.at(0xb2d1));
                assert(state[0x88e5]==0xcc900db0 && state[0x8c17]==0x30 && !state[0x8c19]);
                assert(state[0x8c00]==state[0x8500] && state[0xb2d2]==0x20000000 && state[0xa9bf]==0xf180);
                assert(state[0x8c18]==(job==2 ? texture:target) && state[0x8c1a]==4);
                bool solid=state[0x8c00]&128;
                bool blend=state[0x8c01]&1;
                assert(solid==(passes==1) && blend==(job>=3 && !probe));
                assert(state[0x8c00]==(solid ? 0xf03080u:0xf03000u));
                assert(state[0x8c01]==(blend ? 0x3809c041u:0u));
                if (!solid) {
                    assert(state[0xb2c0]==0x500030 && state[0xb2c1]==0x200040);
                    assert(state[0xb2c2]==(job==2 ? target:texture) && !state[0xb2c3] && state[0xb2c4]==2048);
                    if (swatches) assert(state.at(0x8501)==draws*256 && state.at(0x8502)==draws*256 &&
                                         !state.at(0x8503) && !state.at(0x8504));
                    else assert(!state[0x8501] && state[0x8502]==0x3f00 && !state[0x8503] && state[0x8504]==0x3f00);
                }
                unsigned lo=state[0x8505],hi=state[0x8506];
                assert((lo&65535)<64 && (hi&65535)<64 && (lo>>16)<64 && (hi>>16)<64);
                for (unsigned y=lo>>16;y<=(hi>>16);y++) for (unsigned x=lo&65535;x<=(hi&65535);x++) {
                    unsigned off=y*state[0x8c1a]*64+x*4;
                    unsigned *dst=pool.translate(0,state[0x8c18]+off);
                    if (solid) {
                        *dst=state[0x8c2c]|(state[0x8c2d]<<8)|(state[0x8c2e]<<16)|(state[0x8c2f]<<24);
                    } else {
                        unsigned src=*pool.translate(0,state[0xb2c2]+(swatches ? (state[0x8501]>>8)*4:off));
                        if (!blend) {*dst=src;continue;}
                        unsigned result=0;
                        for (unsigned shift=0;shift<32;shift+=8) {
                            unsigned d=(*dst>>shift)&255,s=(src>>shift)&255;
                            unsigned mix=(s*255+d*(255-(src>>24))+127)/255;
                            result|=std::min(255u,mix)<<shift;
                        }
                        *dst=result;
                    }
                }
                ++draws;++blits;
            }
        }
        assert(pos==tail && draws==(job==1 ? 4u:1u) && fenced && events==7);
        if (fault==ZeroTiles || (passes==1 && mode==SurfaceR7)) {
            for (unsigned i=0;i<4096;i++) *pool.translate(0,target+i*4)=0;
        }
        if (probe) {
            if (fault==ProbeMissing) *pool.translate(0,target)=0xff1b2345u;
            if (fault==ProbeExtra) *pool.translate(0,target+4)^=1;
            if (fault==ProbeWrong) *pool.translate(0,target)^=1;
            if (fault==ProbeGuard || (fault>=GxTimeout && fault<=GxBusy)) *pool.translate(0,guard1)^=1;
            if (fault==ProbeFence) *pool.translate(0,fence+64)=0;
        }
        if (fault==DirtyMismatch) *pool.translate(0,guard0)^=1;
        if (fault==BadRect || fault==DirtyMismatch || fault==LostRetryFence ||
            (passes==3 && (fault==BadAlpha || fault==MismatchFault)) ||
            (passes==5 && fault==BadDesktop)) *pool.translate(0,target+108)^=1;
        if (passes==2 && fault==BadTexture) *pool.translate(0,texture+8192)^=1;
        if (fault==SourceLost) *pool.translate(0,texture+900)^=4;
        if (fault==BlitOverflow) *pool.translate(0,guard1)^=1;
        if (fault==BlitUnderflow) *pool.translate(0,guard0+4092)^=1;
        if (fault==BlitClobber) *pool.translate(0,pixels)^=1;
        if (fault==BlitStampLost) *pool.translate(0,fence)^=1;
        regs[0x806]=tail;
    }
    // rc22: with STALL the GPU only does what turnGpu() lets it do, one job at a time.
    bool stall=false;
    std::vector<unsigned> rung;
    void turnGpu() {
        assert(!rung.empty());
        const unsigned tail=rung.front();
        rung.erase(rung.begin());
        const bool was=stall;
        stall=false;
        const unsigned busy=regs[0x12];
        regs[0x12]=0;
        consume(tail);
        regs[0x12]=rung.empty() ? 0:busy;
        stall=was;
    }
    void consume(unsigned tail) {
        if (stall) {rung.push_back(tail);regs[0x12]=4;return;}
        auto *r=pool.translate(0,regs[0x800]);
        assert(tail<8192 && regs[0x815]==1);
        if (liveBroker() && bridge.context) {privateCopy(r,tail);return;}
        if (tail>277 || bridge.p.wraps) {renderCommands(r,tail);return;}
        if (tail==10) {
            assert((r[0]>>16&127)==0x17 && (r[2]>>16&127)==0x48);
            for (unsigned j=10;j<277;j++) assert(r[j]==0);
            if (fault==InitBusy) regs[0x12]=4;
            if (fault==DirtyPixels) pool.translate(0,pixels)[188]=0;
            if (fault==DirtyFence) pool.translate(0,fence)[100]=42;
            if (mode==SurfaceR2) regs[0x12]=1;
        } else {
            assert(regs[0x806]==10);
            unsigned at=10;
            while (at<tail) {
                auto h=r[at++], n=h&0x3fff, op=h>>16&127;
                assert(h>>28==7 && (__builtin_popcount(h&0xffff)&1) &&
                    (__builtin_popcount((h>>16)&255)&1) && n<=tail-at);
                if (op==0x3d) {
                    assert(n>=3 && !r[at+1]);
                    unsigned va=r[at];
                    assert((va==fence && n==3) || (va==pixels && n==258));
                    if (!(va==fence && fault==NoFence))
                        memcpy(pool.translate(0,va),r+at+2,4*(n-2));
                } else assert(op==0x10 || op==0x12);
                at+=n;
            }
            if (fault==BadFill) pool.translate(0,pixels)[255]^=1;
            if (fault==Overflow) pool.translate(0,pixels)[256]=0;
            if (fault==FenceOverflow) pool.translate(0,fence)[1023]=42;
            if (fault==FillBusy) regs[0x12]=4;
            if (fault==FillFault) inject(0,0x408,pixels,0x13);
            if (fault==FaultStatus) mm[0x20058]=2;
        }
        regs[0x806]=tail;
    }
};
static void check(Fault f,unsigned evidence=M7_MATCH|M7_IRQ,ClockMode mode=Echo) {
    Pool pool{};pool.fault=f;
    Bus bus(pool,f,mode);
    Trial<Bus,Pool> t(bus,pool,images());
    bool pass=t.run(evidence);
    assert(pass==(f==Good && evidence==M7_REQUIRED));
    if (f==FileExists || f==NoMemory || f==BadPage || f==WrongDb || evidence!= (M7_MATCH|M7_IRQ))
        assert(!bus.writes);
    const bool retain=f==StopFail || f==SmmuSync || f==CpStuck || f==RestoreLost ||
        f==SlumberFailed || f==SlumberFault || f==FillFault || f==FaultStatus ||
        (f>=IdleStuck && f<=TransientOff) || f==RouteLost || f==SyncLost || f==ReleaseLost ||
        f==BlitFault || f==MismatchFault || f==LimitAndFault || f>=GxTimeout;
    assert(pool.released==!retain && t.released==pool.released && bus.drains==5);
    if (retain) assert(!t.restored);
    if (f>=Reacquired) {
        assert(t.drain.order==DrainState::GmuOnly && t.drain.why==BusRelease &&
               !t.cpStopped && !t.halted && !pool.released && bus.requests==6);
    } else if (f>=GxTimeout) {
        constexpr unsigned why[]={GxHalt,GxHalt,GxRelease,GxRelease,GxRelease,GxHalt,ClientAck,BusInUse};
        assert(t.drain.why==why[f-GxTimeout] && !t.drain.beforeDrop && !pool.released && bus.requests==5);
        if (f==GxAckHeld || f==GxClearFault)
            assert(!t.drain.gxRequest && t.drain.gxAck==1 && t.drain.gxClear==(f==GxAckHeld ? 1u:~0u));
        if (f==CxTaken || f==GxBusy) assert(!bus.gxWrites && !bus.cycles);
    }
    if (f==CpStuck) assert(bus.halts==1 && t.drain.first==1 && t.drain.last==1 && !t.cpStopped);
    if (f>=IdleStuck && f<=ClockUndoLost) {
        constexpr unsigned causes[]={GmuIdle,BusInUse,ClientAck,ArbiterAck,BusRelease,Counter,
             AoBusy,GxLive,DeviceFault,GxLive,Controls,Controls,Detach,Detach,Unwire,ClocksBack};
        assert(t.drain.why==causes[f-IdleStuck] && !t.restored && t.commands && !bus.halts);
        if (f<=CounterHeld) assert(bus.requests==5);
    }
    if (f==RouteLost) assert(t.domain.routesBack==5 && !t.domain.banksBack && bus.mm[0x20000]==0x1127);
    if (f==SyncLost) assert(t.domain.synced==1 && t.domain.banksBack==1);
    if (f==DrainLogLost) assert(t.restored && !t.durable);
    if (f==AlreadyMapped) assert(bus.mm[0x20000]==1);
    if (f==UnknownStream) assert(bus.mm[0x800]==0x80010004);
    if (f==StaleBank) assert(bus.mm[0x800]==0x80000009 && bus.mm[0xc00]==1);
    if (f!=UnknownStream && f!=StaleBank && !retain)
        assert(!bus.mm[0x800] && !bus.mm[0x804] && !bus.mm[0x808]);
    if (f==SlumberFailed) assert(t.commands && !t.slumber && t.stopped==Readback);
    if (f==CxoOff || f==CxoMissing || f==RsOff || f==CbOff)
        assert(t.stopped==Power && !bus.arms && t.power.fail);
    if (f==WrongPll || f==LostClock) assert(t.stopped==Clocks && !bus.arms);
    if (f==WrongVersion || f==WrongTcm || f==TableLost || f==PendingHfi)
        assert(!bus.arms && t.stopped==Firmware);
    if (f==ArmLost) assert(bus.arms==1 && !t.armed && t.restored);
    if (f==HfiInitStall) assert(t.stopped==HfiReady && !bus.requests);
    if (f==QueueError) assert(t.q.reason==4 && t.q.error==0x81);
    if (f==WrongClass || f==WrongId) assert(t.q.reason==5 && t.q.captured==3);
    if (f==StaleSequence || f==BadAck) assert(t.q.reason==6 && t.q.echo!=t.request);
    if (f==ShortReply || f==TruncatedReply || f==OversizedReply)
        assert(t.q.reason==3 && t.q.captured==(f==ShortReply?2u:f==TruncatedReply?4u:19u));
    if (f==BadRxIndex) assert(t.q.reason==2 && !t.q.captured);
    if (f==GmuError) assert(t.q.reason==7 && t.q.reply[2]==1);
    if (f==ReplyLogLost) assert(!t.durable && !t.ready && !t.engine && bus.replies==1);
    if (f==UnknownMode || f==Occupied || f==MaskedIrq || f==ProtectedRange || f==ProtectedControl ||
        f==ActiveSqe || f==ReservedRing || f==PendingInterrupt) assert(t.phase==Inspect && !t.engine);
    if (f==WrongLevel) assert(!bus.writes);
    if (f==WrongMmu || f==WrongGeometry || f==NoPlatform) assert(!t.armed && !bus.requests);
    if (f==InitLogLost || f==RegionChanged) assert(!bus.transitions && !bus.fills);
    if (f==ModeDenied || f==ModeFault || f==ModeLogLost || f==ModeLost || f==ModeChanged)
        assert(bus.transitions==1 && !bus.fills && !t.checked && t.tail==0);
    if (f==CpSetupLost) assert(!bus.transitions && !t.engine);
    if (f==SqeStopLost || f==LostReadback) assert(!t.commands && bus.fills==1);
    if (f==BusStall) assert(t.phase==BusReady && !t.engine);
    if (f==HighBase) assert(t.phase==Program && !t.engine);
    if (f==NoSqe) assert(t.phase==StartCp && t.cpStopped);
    if (f==InitBusy) assert(t.phase==InitIdle && !t.checked);
    if (f==FillBusy) assert(t.phase==FillIdle && !t.checked);
    if (f==DirtyPixels || f==DirtyFence) assert(t.phase==CheckTarget && t.wptr==10);
    if (f==FillStall) assert(t.phase==SubmitFill && t.wptr==277 && t.rptr==10);
    if (f==FillFault) assert(t.faults[0].lo==pixels && !t.checked);
    if (f==BadFill) assert(t.checked==256 && t.bad==1);
    if (f==Overflow) assert(t.guardBad==1 && !t.bad);
    if (f==FenceOverflow) assert(t.fenceBad==1 && !t.bad);
    if (f==FenceChanged) assert(t.phase==Compare && t.seen!=t.cookie);
    if (f==Watchdog) assert(t.ao==1 && !t.engine);
    if (f==FirmwareFault) assert(t.gmuFault && !t.engine);
    if (f==GxStall) assert(t.gx==3 && t.stopped==Graphics);
    if (f==Permission || f==BothFaults) {
        const auto &err=t.faults[1];
        assert(err.valid && err.raw==0x408 && err.syndrome==0x50063 && err.sid==5);
        assert(!err.hi && err.lo==0x4320 && t.stopped==Firmware && !bus.requests);
        if (f==Permission) assert(err.attrs==0xe43 && t.mmuFault==8 && bus.traps==2);
        else assert(t.faults[0].lo==ring && t.faults[0].sid==1 && bus.traps==3);
    }
    if (f==AddressHigh) assert(t.faults[1].valid && t.faults[1].hi==1 &&
                             t.faults[1].lo==0x12345678 && !t.faults[1].attrs);
    if (f==AddressUnstable || f==BadFsr) assert(!t.faults[1].valid && !t.faults[1].lo);
    if (f==PreexistingFault) assert(!bus.arms && !bus.farReads && t.domain.fail==6);
    if (f==PageChanged) assert(!bus.arms && !t.armed && t.stopped==Firmware);
    if (f==QueueFault) assert(t.stopped==Bandwidth && t.faults[1].lo==hfi+64 && !t.ready);
    if (f==SlumberFault) assert(t.commands && t.faults[1].lo==hfi && !t.slumber);
    if (mode==SurfaceR2 || mode==SurfaceR4) assert(pass && !bus.traps && !bus.farReads && !t.mmuFault &&
        t.faults[1].raw==0x400 && t.mem.privileged==1031 && t.mem.shared==11032);
    if (!retain)
        for (unsigned i=0;i<4;i++) assert(bus.regs[0x3c03+i]==0x12300+i);
    if (mode==SurfaceR1) assert(pass && t.power.after[1]==0x08000000 && (t.power.indirect&4));
    if (f==ExtendedId || f==StaleBank || f==UnknownStream) assert(t.stopped==Mapping && !t.mapped);
    if (f==BlitFault) assert(t.faults[0].lo==target && !pool.released);
    if (f==BlitStall) assert(t.render.why==BadSubmit && !t.render.checked);
    if (f==PipeFault) assert(t.render.why==ChangedState && !t.render.checked);
    if (f==BlitBusy) assert(t.render.why==ActiveEngine);
    if (f==NoProgress || f==BlitNoFence) assert(t.render.why==FenceTimeout);
    if (f>=BadRect && f<=BadDesktop) assert(t.render.why==WrongPixels && t.render.errors==1 &&
        t.drain.path==3 && t.restored && bus.requests==6 && !bus.halts && !t.commands);
    if (f==ZeroTiles) assert(t.render.zero==4096 && bus.passes==2 && t.render.errors==4096 &&
        t.drain.path==3 && t.restored && bus.requests==6 && !bus.halts && !bus.rendered);
    if (f==DirtyMismatch) assert(t.render.why==DamagedGuard && bus.passes==1 && t.drain.path==2);
    if (f==LostRetryFence) assert(bus.passes==2 && t.drain.path==2 && !t.render.checked);
    if (f==MissingRb) assert(!t.render.rb && t.render.why==FenceTimeout && bus.passes==1);
    if (f==CacheLost || f==ApertureBusy || f==ApertureLost) assert(!t.engine && !bus.passes);
    if (f==LostLimit) assert(t.phase==Verified && !bus.passes && t.render.why==ChangedState &&
        t.drain.path==4 && !bus.halts && t.restored && bus.requests==6);
    if (f==LimitAndFault) assert(!bus.passes && t.drain.path==2 && !t.restored && bus.halts==1);
    if (f==MismatchFault) assert(t.drain.path==2 && t.drain.why==SqeHalt && bus.halts==1 && !t.restored);
    if (f==SourceLost) assert(t.render.why==ChangedSource);
    if (f>=BlitOverflow && f<=BlitStampLost) assert(t.render.why==DamagedGuard && t.render.guards==1);
    if (f==RasterLogLost) assert(!bus.blits && !t.durable && t.render.why==LostJournal);
    if (f==BadDesktop) assert(!bus.rendered);
    if (f>=TriangleBR && f<=TriangleLog) {
        assert(t.render.pass==MetalTriangle && !t.recoveryCheck && !bus.rendered);
        if (f==TriangleBR || f==TriangleBV) assert(t.render.why==FenceTimeout && t.drain.path==2);
        if (f==TriangleStall) assert(t.render.why==BadSubmit && !t.render.checked);
        if (f==TriangleWrong || f==TriangleMissing) assert(t.render.why==WrongPixels &&
            t.render.errors==(f==TriangleWrong ? 1u:4096u) && t.drain.path==3 && t.restored);
        if (f==TriangleSource) assert(t.render.why==ChangedSource && t.render.changed==1);
        if (f==TriangleGuard) assert(t.render.why==DamagedGuard && t.render.guards==1);
        if (f==TriangleLog) assert(!bus.triangles && !t.durable && t.render.why==LostJournal);
    }
    if (f>=StreamWrong && f<=StreamLog) {
        assert(!bus.bridge.context && bus.streamRecords==3 && !t.recoveryCheck);
        if (f==StreamWrong) assert(bus.bridge.p.bad==1 && bus.bridge.p.error==9);
        if (f==StreamFence) assert(bus.bridge.p.error==6);
        if (f==StreamStall) assert(bus.bridge.p.error==4);
        if (f==StreamLog) assert(!bus.bridge.p.count && !t.durable);
    }
    if (f>=ProbeMissing && f<=ProbeFence) {
        assert(!t.commands && !t.recoveryCheck && t.render.pass==RecoveryCopy && t.render.presented==8);
        if (f==ProbeMissing) assert(!t.render.errors && t.drain.path==1);
        if (f==ProbeExtra || f==ProbeWrong) assert(t.drain.path==3 && t.restored);
        if (f==ProbeGuard || f==ProbeFence) assert(t.drain.path==2 && bus.halts);
    }
    if (pass) {
        unsigned layers=mode==Hidden || mode==NoLayer || mode==Undeclared || mode==LongSession ? 0:mode==Moving ? 48:mode==Unconsumed ? 1:8;
        assert(t.render.layers==layers && bus.triangles==(mode==LongSession ? 2u:1u) && t.wptr==(mode==LongSession ? 4230u:711+90*layers+(mode==Undeclared ? 990:mode==NoLayer ? 90:0)+(mode==SurfaceR7 ? 123:0)) &&
               bus.blits==7+layers+(mode==SurfaceR7 ? 4:0));
        assert(t.render.presented==(layers==8 ? 8u:0u) && bus.layer.shown==t.render.presented);
        assert(bus.layer.captures==layers && t.render.pass==RecoveryCopy && t.recoveryCheck);
        assert(t.render.why==WrongPixels && t.render.errors==1 && !t.render.first &&
               t.render.want==0xff1b2345u && t.render.got==0xff13c8b2u);
        assert(bus.layer.get()==CursorLayer::Closed);
    }
    if (pass) {
        bool only=mode==IdleHigh;
        unsigned prime=mode==Primed || mode==AckAfterDrop;
        assert(t.drain.order==(only ? DrainState::GmuOnly:DrainState::IdleCx) && !t.drain.beforeDrop);
        assert(!bus.gxWrites && !t.drain.gxAck && !t.drain.gxRequest && !t.drain.gxClear);
        assert(bus.cycles==(only ? 0:1+prime) && t.drain.prime==prime && !t.drain.postReq);
        assert(t.drain.postAck==(only ? 3u:0u) && t.drain.cxLatch==(only ? 0u:3u));
    }
    if (pass) assert(t.drain.path==3 && !bus.halts && bus.drops==1 &&
        t.drain.stable==2 && t.drain.reset==1 && t.domain.routesBack==7 &&
        t.domain.banksBack==3 && t.domain.synced==3 && bus.regs[0x1fc10]==unsigned(mode==SlowStop) &&
        t.stage==Complete && t.rptr==t.wptr && t.bad==0 && bus.requests==6 &&
        bus.transitions==unsigned(mode!=AlreadyNormal) && bus.samples==7 && bus.fills==1 &&
        t.seen==t.cookie && bus.replies==6 && t.phase==Verified && t.checked==256 &&
        t.firstPixel==color && t.lastPixel==color && !t.guardBad && !t.fenceBad);
}
#ifdef SURFACE_TURNIP
// SurfaceTurnip.cpp is checked on its own (tests/gpu/turnip_start.cpp). Here the Surface's driver is: what it hands over, what its
// two parts of the start write, and what its service loop does with a page fault and with rings that fail.
namespace turnip {
static Setup given;
static bool on;
static unsigned rounds, stops, failAt;
static bool refuse;
static uint64_t faultAt;
static unsigned match[2], bank[2];
uint32_t start(const Setup &s,Report &r) {
    given=s; r={}; on=false; rounds=stops=0; faultAt=0;
    const Bus &b=s.bus;
    for (unsigned i=0;i<2;i++) {
        const unsigned slot=i ? s.lpacSlot:s.slot;
        match[i]=b.mmu(b.cookie,0x800+4*slot); bank[i]=b.mmu(b.cookie,0xc00+4*slot);
    }
    b.step(b.cookie,Tables,0);
    b.step(b.cookie,Hardware,s.privileged);
    r.step=Hardware;
    if (refuse) return r.status=0xe00002bc;
    if (!b.prepare(b.cookie,s.privileged)) return r.status=0xe00002ca;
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
bool round() {return on && (!failAt || ++rounds<failAt);}
void faulted(uint64_t address) {faultAt=address;}
uint32_t pending() {return rounds&1;}
size_t describe(char *out,size_t size) {return size_t(snprintf(out,size,"stand-in"));}
void stop() {on=false;++stops;}
bool running() {return on;}
static uint64_t shownAt;
static unsigned asked[4], askedCount, answer, openCode;
static int there;
uint32_t showOpen(uint64_t at,uint32_t w,uint32_t h,uint32_t row) {
    assert(on && w==panelWidth && h==panelHeight && row==packedRow);
    shownAt=at;
    return openCode;
}
uint32_t show(void *memory,uint64_t offset,uint32_t picture) {
    assert(memory && offset==4096);
    if (answer) return answer;
    asked[askedCount++&3]=picture;
    there=0;
    return 0;
}
int shown() {return there;}
static unsigned whose;
size_t busyWith(char *out,size_t size) {++whose;return size_t(snprintf(out,size,"Safari[852] for 90 ms, 2 on the rings, 1 in the line"));}
}
// The display's thread on the other route: SurfaceScanout.h over the Broker, whose gate is turnipShow()'s.
static void otherShow() {
    // The commands of the copy are the old route's (GpuBlit.h), which has run on the Surface, but for its stamps.
    {
        unsigned old[maxPacketWords],now[turnip::CheckWords];
        BlitStream stream{old,maxPacketWords};
        const unsigned n=stream.build(RenderB,0x1234567,{panelWidth,panelHeight},0,true);
        const unsigned m=turnip::frameWords(now,turnip::CheckWords,importVA,flipVA+flipStep,panelWidth,panelHeight,packedRow,cacheControl);
        assert(n==90 && m<=turnip::CheckWords);
        std::vector<unsigned> kept;
        for (unsigned i=0;i<n;) {
            const unsigned w=old[i],size=1+(w>>28==4 ? w&0x7f:w&0x3fff),op=w>>28==7 ? w>>16&0x7f:0;
            if (!(op==0x3d || (op==0x46 && size==5))) kept.insert(kept.end(),old+i,old+i+size);
            i+=size;
        }
        // The old stream waited once more behind its last stamp.
        while (kept.size()>m && kept[kept.size()-1]==packet(0x26,0) && kept[kept.size()-2]==packet(0x12,0) && kept[kept.size()-3]==packet(0x26,0)) kept.resize(kept.size()-2);
        assert(kept==std::vector<unsigned>(now,now+m));
    }
    for (const bool lose:{false,true}) {
        Pool pool{};
        Bus bus(pool,Good,LongSession);
        bus.otherTest=1;
        bus.displayAt(0x94020000,false);
        Trial<Bus,Pool> t(bus,pool,images());
        t.route=2;
        turnip::failAt=turnip::answer=turnip::openCode=turnip::askedCount=turnip::whose=0;turnip::there=1;
        auto &b=bus.bridge;
        const auto log=std::make_unique<PresentationLog::Data>();
        *log={};
        b.trace.data=log.get();
        auto &view=log->view;
        static unsigned posted,slot,flips,clock;
        static bool latch,plane;
        posted=slot=flips=0;clock=1000;latch=plane=false;
        b.dpu.board=&bus;b.dpu.base=0x94020000;
        b.dpu.post=[](void *,unsigned n) {assert(!latch && n!=slot);slot=n;++posted;latch=true;return true;};
        b.dpu.retire=[](void *,bool wait) {if (wait) latch=false;return latch ? 0:1;};
        b.dpu.flip=[](void *,unsigned n) {assert(!latch && !n);slot=0;++flips;return true;};
        b.dpu.recover=[](void *,unsigned,uint8_t *) {};
        b.dpu.restore=[](void *) {slot=0;return true;};
        b.dpu.pointer=[](void *,const uint8_t *,int,int,unsigned,unsigned,bool) {return plane;};
        b.trace.stamp=[] {return ++clock;};
        b.rest=[](unsigned) {++clock;};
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
        bus.otherDisplay=[&] {
            // The Broker is shared with the display from the start of the system: the driver marks the route (GpuDriver.h).
            Broker::store(b.otherRoute,1);
            switch (step++) {
            case 0:
                // Dark: nothing is opened, and a frame is the CPU's, with the pointer it draws. No buffer of the old service exists.
                assert(t.showing==t.NotShown && !b.input && !b.output && !shows(&pointer) && output[0]==7 && output[41*packedRow+41*4]==255 && !posted);
                bus.otherLit=true;Broker::store(b.dpu.enabled,2);plane=true;
                break;
            case 1:
                assert(t.showing==t.Showing && bus.otherShows==1 && turnip::shownAt==0x94020000 && b.nativeReady() && !b.p.error);
                // The next frame is the GPU's; nobody waits, and it is on the way to picture 1.
                picture.assign(panelBytes,9);
                assert(shows() && turnip::askedCount==1 && turnip::asked[0]==1 && view.scan==1 && !posted && output[0]==7 && b.nativePending());
                assert(b.turnNative() && !posted);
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
                assert(shows() && turnip::asked[(turnip::askedCount-1)&3]==1);
                if (lose) {
                    // The GPU is lost under a copy: from here on the CPU copies, and nothing waits for the GPU.
                    turnip::there=-1;
                    assert(!b.turnNative() || b.p.error==60);
                    assert(b.p.error==60 && Broker::read(b.state)==Broker::Failed && t.showLost==1);
                    picture.assign(panelBytes,13);
                    assert(!shows() && output[0]==13 && !shows(&pointer));
                } else turnip::there=1;
                break;
            }
        };
        assert(!t.run(M7_REQUIRED));
        // The end: the display's side first, then the core.
        assert(step>4 && t.showing==t.Tried && turnip::stops==1 && !Broker::read(b.trace.data->nativeDesktop) && !b.context && !b.run);
        assert(Broker::read(b.state)==(lose ? Broker::Failed:Broker::Closed) && !held && t.released && t.otherEnd==1);
        b.trace.data->gate=nullptr;
        fixture::caller={};
    }
    // Where the pictures cannot be the GPU's, nothing is opened.
    {
        Pool pool{};
        Bus bus(pool,Good,LongSession);
        bus.otherTest=1;bus.otherLit=true;
        bus.displayAt(0x94020000,false);
        Trial<Bus,Pool> t(bus,pool,images());
        t.route=2;
        const auto log=std::make_unique<PresentationLog::Data>();
        *log={};
        bus.bridge.trace.data=log.get();
        Broker::store(bus.bridge.dpu.enabled,2);
        turnip::openCode=0xe00002bd;
        assert(!t.run(M7_REQUIRED) && t.showing==t.Tried && t.showCode==0xe00002bd && bus.otherShows==1 && Broker::read(bus.bridge.state)==Broker::Cold);
        turnip::openCode=0;
        fixture::caller={};
    }
    printf("PASS the desktop on the other route: the copy's commands, two pictures in turn, a frame that waits, the CPU's way and back, a lost GPU\n");
}
static void otherRoute() {
    // 1: with CP_APRIV_CNTL, until the system ends it. 2: without, and the rings fail. 3: a program's page fault on the way.
    for (unsigned test:{1u,2u,3u}) {
        Pool pool{};
        Bus bus(pool,Good,LongSession);
        bus.otherTest=test;
        bus.displayAt(0x94020000,false);
        Trial<Bus,Pool> t(bus,pool,images());
        t.route=test==2 ? 2:1;
        turnip::failAt=test==2 ? 7:0;
        // The governor may ask for any row the firmware's table has, and for none beside them.
        bus.vote=test==1 ? 2:test==3 ? 99:0;
        assert(!t.run(M7_REQUIRED));
        assert(bus.otherVoted==(test==1 ? 0u:test==3 ? 1u:~0u) && bus.otherTunes && bus.otherCooled==(test==2));
        const auto &s=turnip::given;
        // What was handed over: the SMMU as surveyed, the GPU's bank, the slots of streams 0 and 1, the microcode without its
        // first word, the GPU as Turnip has been told of it.
        assert(s.id0==0x7c017e19 && s.id1==0x40000019 && s.id2==0x5522 && s.contexts==0x20000 && !s.bank && s.asid==1);
        assert(turnip::match[0]==0x80000000 && turnip::match[1]==0x80000001 && !turnip::bank[0] && !turnip::bank[1] && s.slot!=s.lpacSlot);
        assert(s.sqeBytes==119828-4 && s.aqeBytes==31940-4 && s.sqe==mainSQ.data()+1 && s.aqe==auxAQ.data()+1);
        assert(s.privileged==(test!=2) && s.chip==0x44070031 && s.gmemBytes==3*5376*1024 && s.gmemBase==0x4000000 && s.cores==6);
        assert(s.highestBankBit==16 && !s.swizzle && s.ubwc==5 && s.macrotile==1 && s.budget==(24ull<<30) && s.service==&bus);
        // Before the CP started: the bus released, the GMEM's place, the caches, then the groups of GpuNative.h in their order,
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
        // CP_APRIV_CNTL for BR and BV only where it was asked for, behind BV's group; never the protected ranges, never stage 11.
        assert(has(0x100000|0x84d)==(test!=2) && has(0x200000|0x84d)==(test!=2) && !has(0x850) && !has(0x100000|0x84e) && !has(0x100000|0x8e07));
        if (test!=2) assert(at(0x200000|0x9741)<at(0x100000|0x84d) && at(0x200000|0x84d)<at(0x200000|0x8700));
        // What did not read as written: one register always, which ends nothing (27.3-0.0.16 stopped here); in test 3 every one of
        // the shader core's as well, but for the two that are 0 and what is read behind the CP's start.
        assert(t.unset[0]==(test==3 ? 27u:1u) && t.unset[1]==1 && t.unset[2]==1);
        assert(test==3 ? t.unsetAt>>16==0 && t.unsetAt>=0xae00 && !t.unsetRead:t.unsetAt==(1u<<16|0x8f00) && t.unsetRead==6);
        assert(s.compressor==0x20006 && bus.regs[0x8f00]==0x20006 && bus.regs[0xae02]==0x3026);
        // Neither the old ring's registers nor its interrupt mask.
        assert(!has(0x800) && !has(0x802) && !has(0x804) && !has(0x816) && !has(0x62) && !bus.regs[0x81c]);
        // Behind CP_ME_INIT: out of the mode it came up in, then the GMEM's end.
        assert(bus.transitions==1 && !bus.regs[0xf400] && bus.regs[0x8e09]==0xfc00000 && t.limit==0xfc00000);
        // The service: it ran until the system ended it, or the rings failed; the core heard of the program's fault and the
        // service went on; the old service never opened. At the end the core was stopped first; then the CP was halted, the
        // SMMU given back and the power taken, as after any start that fails behind the CP's start.
        assert(t.engine && turnip::stops==1 && !turnip::on && bus.halts==1 && Broker::read(bus.bridge.state)==Broker::Cold);
        assert(t.drain.path==2 && !t.drain.why && t.cpStopped && t.released && t.restored && pool.released && t.stopped==Engine);
        assert(t.otherEnd==(test==2 ? 2u:1u) && t.otherRounds==(test==2 ? 6u:40u) && bus.otherLast==turnip::Stopped);
        assert(bus.otherHeard==t.otherRounds);
        std::vector<std::pair<unsigned,unsigned>> gating={{0x10b,0x702},{0x23b09,0},{0x23b0a,0x110111},{0x23b0b,0x55555},{0x9a,1},{0x9b,1},{0x9c,1}};
        if (test!=3) gating.push_back({0x9a,0});
        assert(bus.gates23==gating && t.gated==(test==3 ? 0u:0x80000001u));
        assert(t.otherFaults==(test!=2) && turnip::faultAt==(test==1 ? 0x7123457000ull:test==3 ? 0x7123456000ull:0) && !t.mmuFault && bus.traps==(test!=2));
        assert(!(bus.mm[0x20058]&0x1fe));
        fixture::caller={};
    }
    // A start that fails: the core is stopped all the same before the power goes, and the service does not begin.
    {
        Pool pool{};
        Bus bus(pool,Good,LongSession);
        bus.otherTest=4;
        bus.displayAt(0x94020000,false);
        Trial<Bus,Pool> t(bus,pool,images());
        t.route=1;
        turnip::refuse=true;
        assert(!t.run(M7_REQUIRED) && turnip::stops==1 && !t.otherRounds && !t.otherEnd && bus.otherLast==turnip::Idle);
        assert(t.other.status==0xe00002bc && t.released && pool.released && Broker::read(bus.bridge.state)==Broker::Cold);
        turnip::refuse=false;
        fixture::caller={};
    }
    printf("PASS the other route: what the driver hands over, its registers before and after the CP's start, its service loop\n");
}
#endif
int main(int argc,char **argv) {
#ifdef SURFACE_TURNIP
    if (argc==2 && !strcmp(argv[1],"other")) {
        synthetic();
        assert(images().valid());
        otherRoute();
        otherShow();
        return 0;
    }
#endif
    if (argc==4) {
        micro=file(argv[1],117596); mainSQ=file(argv[2],119828);auxAQ=file(argv[3],31940);
    } else {assert(argc==1);synthetic();}
    assert(images().valid());
    votesCheck();
    for (bool late:{false,true}) for (unsigned direct:{1u,2u,3u,4u,5u,6u,7u,8u,9u,10u,11u,12u,13u,14u,15u}) {
        Pool pool{};
        Bus bus(pool,Good,LongSession);
        bus.directTest=direct;
        bus.displayAt(0x94020000,late);
        Trial<Bus,Pool> t(bus,pool,images());
        assert(t.run(M7_REQUIRED)==(direct!=2 && direct!=11 && direct!=14));
        if (direct>=4) {
            const auto &p=bus.bridge.p;
            // A missing timing witness alone is measured three times.
            assert(p.tests==(direct==5 || direct==9 || direct==10 ? 6u:2u) && p.proven==(bus.snooped() || direct==7));
            assert(p.cached==(bus.snooped() ? 3:0) && p.cached+p.cleaned==3);
            assert(p.verifiedWB==bus.snooped() && p.wbStale==(direct==6 ? 4096u:0u));
            assert(p.controlStale==(direct==5 || (direct>=8 && direct<11) ? 0u:4096u) && !p.unexpected);
            assert(p.method==(direct==8 ? 2u:bus.snooped() || direct==7 ? 1u:0u));
            assert(p.resident==((direct==5 || direct==9 || direct==10) ? 0u:3u));
        }
        if (direct==11 || direct==14) {
            // The pages came back only after the GPU was halted and detached.
            assert(!bus.pins && bus.halts==1 && t.restored && t.released && !fixture::caller.live && !fixture::caller.wired);
            fixture::caller={};
            continue;
        }
        assert(!fixture::caller.live && !fixture::caller.wired);
        fixture::caller={};
        assert(!bus.pins && t.released && t.restored && t.domain.synced==3);
    }
    // 27.3-0.0.3: the adaptive clock. Firmware that refuses it still gives a GPU;
    // firmware that does not answer gives none, and everything is put back.
    for (unsigned test:{1u,2u,3u,4u}) {
        Pool pool{};
        Bus bus(pool,Good,LongSession);
        bus.directTest=1;bus.acdTest=test;
        bus.displayAt(0x94020000,false);
        Trial<Bus,Pool> t(bus,pool,images());
        t.acd=AcdWanted;
        const bool ok=t.run(M7_REQUIRED);
        assert(ok==(test!=4) && t.acd==(test==1 ? AcdOn:AcdRefused) && t.acdAcks==(test==1 ? 2u:test>2 ? 1u:0u));
        assert(bus.acdSeen==(test==2 ? 1u:2u) && (test==4 || t.acks==6+t.acdAcks) && t.released && t.restored);
        fixture::caller={};
    }
    puts("PASS adaptive clock sent between the tables and the core, a refusal survived, no answer ends the start");
    // Reads after the fence that an interrupt lengthens once. The check runs
    // again, at most three times, and only if the controls matched in full.
    for (auto &c:std::initializer_list<std::array<unsigned,5>>{
            {8,1,4,2,3},{8,2,4,2,3},{8,3,6,2,3},{4,1,2,1,2},{6,1,2,0,2}}) {
        const bool late=c[1]==1;
        Pool pool{};
        Bus bus(pool,Good,LongSession);
        bus.directTest=c[0];bus.disturbed=c[1];
        bus.displayAt(0x94020000,late);
        Trial<Bus,Pool> t(bus,pool,images());
        assert(t.run(M7_REQUIRED));
        const auto &p=bus.bridge.p;
        assert(p.tests==c[2] && p.method==c[3] && p.proven==(c[3]!=0) && p.resident==c[4] && !p.unexpected);
        assert(p.cached==(c[3] ? 3u:0u) && p.cached+p.cleaned==3 && !p.error);
        // A round with stale controls is never repeated, whatever its timing.
        assert(c[0]==8 ? !p.controlStale && !p.wbStale && !bus.disturbed:bus.disturbed==0 && p.controlStale==4096);
        assert(!fixture::caller.live && !fixture::caller.wired);
        fixture::caller={};
        assert(!bus.pins && t.released && t.restored && t.domain.synced==3);
    }
    puts("PASS residency check repeated after 1, 2 and 3 interrupted reads, never after stale controls");
    // The native route: a client's buffers in the window and its command buffers
    // on the ring, between jobs of the display, and how it fails.
    for (bool late:{false,true}) for (unsigned mode=1;mode<=11;mode++) {
        Pool pool{};
        Bus bus(pool,Good,LongSession);
        static PresentationLog::Data statistics;
        statistics={};
        static Stalls stalls;
        stalls={};
        statistics.stalls=&stalls;
        bus.bridge.trace.data=&statistics;
        bus.displayAt(0x94020000,late);
        Trial<Bus,Pool> t(bus,pool,images());
        t.native.pool.origin=0xa00000000ull;
        bus.nativeTest=mode;bus.nativePool=&t.native.pool;
        for (unsigned i=0;i<NativeApps::most;i++) {bus.appPools[i]=&t.appSpaces[i].pool;t.appSpaces[i].pool.origin=0xa10000000ull+i*0x1000000ull;}
        // With the read through the caches proven, as on the Surface.
        if (mode>=8) bus.directTest=4;
        const bool ok=t.run(M7_REQUIRED);
        const auto &seen=statistics.native.v;
        const bool well=mode==1 || mode==5 || (mode>=7 && mode<11);
        assert(ok==well && bus.bridge.p.error==(mode==2 ? 34u:mode==3 || mode==11 ? 32u:mode==4 ? 33u:mode==6 ? 22u:0u));
        assert(seen[NativeStats::Fail]==bus.bridge.p.error && seen[NativeStats::State]==(mode==5 ? 2u:mode==6 ? 0u:1u));
        if (mode==3) assert(seen[NativeStats::Rptr]!=seen[NativeStats::Wptr] && seen[NativeStats::Status]==4);
        // The address of the fault is one of the client's two buffers.
        if (mode==4) assert(t.faults[0].valid && !t.faults[0].hi && t.faults[0].lo-(nativeUser+0x40000)<=page);
        // The window's pool goes back with the display's, after the GPU is detached.
        // On an uncertain stop both stay wired, as the display's pages always did.
        assert(mode==5 ? !t.native.held:t.native.held==!t.released && t.native.pool.released==t.released);
        if (well) assert(t.released && t.restored && !t.native.ready);
        for (unsigned i=0;i<NativeApps::most;i++) assert(t.appSpaces[i].held==(mode==11 && !t.released && (i==0 || i==23)));
        assert(bus.pipesRead==(seen[NativeStats::Fail] ? 12u:0u));
        if (mode==3) assert(!seen[NativeStats::LostWho] && seen[NativeStats::LostOf]==2);
        if (mode==7) assert(seen[NativeStats::Stages]==0xf7e && bus.nativeFrames==19);
        if (mode==1) assert(bus.nativeFrames==42 && bus.nativeWraps>=1 && seen[NativeStats::Completed]==42);
        // rc14: the stand-in's context has the write-back bank while the session runs, so the leaves were made.
        if (mode==1) assert(bus.nativeSnooped==1 && seen[NativeStats::Snooped]==2);
    }
    puts("PASS the display lit before the GPU starts, and after its check: the same frames, tables and ends");
    puts("PASS native route: window, foreign pages, 42 frames between display jobs, wrap, timeout, stuck CP, fault, no memory");
    puts("PASS native route ahead of the GPU: eight submissions, frames queued behind them, one waiting for the panel, wraps, votes around the queue, drain at the end");
    puts("PASS applications beside WindowServer: parts of their own, two in the ring each and three in all, leaving at once, 900 frames of three in turn, wrong addresses that end nobody's work, a hang and whose it is");
    puts("PASS native stages: tables without the GPU, link, frames part by part, register groups one at a time, privileged access skipped, layout and colour cache with their earlier values");
    puts("PASS paired WB witnesses, stale reads, inconclusive control and tiled fallback");
    puts("PASS images of the caller in place: loads, sampling, store, wrap, yield, denial, lost store and wrong pixels");
    puts("PASS indexed WS screen package, two fenced scanout slots, corrupted private frame rejected");
    for (unsigned mode=0;mode<9;mode++) {
        Pool pool{};
        Bus bus(pool,Good,Echo);
        Trial<Bus,Pool> t(bus,pool,images());
        bus.regs[0x1f800]=mode!=2;
        bus.regs[0x1f81c]=mode==3 ? 257:256;
        bus.regs[0x1f980]=mode==4 ? 2:1;
        bus.regs[0x1f7e8]=mode==5 ? 0:3;
        bus.regs[0x23b0c]=mode==6 ? 1u<<30:0;
        if (mode==7) bus.regs[0x1f985]=hfi;
        if (mode==8) bus.regs[0x23b05]=0x29;
        t.resume=mode!=1;
        bool ok=t.run(M7_REQUIRED);
        if (!mode && !ok) fprintf(stderr,"restart stop=%u sub=%u accepted=%u held=%u off=%u quiet=%u req=%u fw=%x hfi=%x reset=%u error=%u\n",t.stopped,t.sub,t.accepted,t.held,t.off,t.quiet,bus.requests,t.oldFw,t.oldHfi,t.drain.reset,t.drain.why);
        if (!mode) assert(ok && t.retained && t.acks==6 && t.drain.reset==1 && t.restored);
        else assert(!ok && !t.accepted && t.stopped==Ownership && !t.firmware && !bus.requests);
    }
    for (unsigned i=0;i<Last;i++) check(Fault(i));
    assert(M7Platform(0x100ff,2)==M7_SURFACE_EL2 && !M7Platform(0x100ff,1));
    for (unsigned i=0;i<32;i++) assert(!M7Platform(0x100ff^(1u<<i),2));
    for (auto m:{SurfaceR1,NoCOn,ExistingPll,SurfaceR2,SurfaceR4,AlreadyNormal,SlowStop,Ifpc,AckAfterDrop,RearmAck,Primed,IdleHigh,Hidden,Moving,NoLayer,Unconsumed,SurfaceR7,Undeclared,LongSession}) check(Good,M7_REQUIRED,m);
    for (unsigned tag:{0x2700231fu,0x2701231fu,0x2702231fu,0x2703231fu,0x2704235fu,0x2705235fu,0x2706235fu,0x2707235fu,0x2708235fu,0x2709235fu,0x270a235fu,0x270b235fu,0x270c235fu,0x270d235fu,0x270e235fu,0x270f235fu,0x2710235fu,0x2711235fu,0x2712235fu,0x2713235fu,0x2714235fu,0x2715235fu,0x2716235fu,0x2717235fu,0x2718235fu,0x2719235fu,0x271a235fu,0x271b235fu,0x271c235fu,0x271d235fu,0x271e235fu,0x271f235fu,0x2720235fu,0x2721235fu,0x2722235fu,0x2723235fu,0x2724235fu,0x2725235fu,0x2726235fu,0x2727235fu,0x2728235fu,0x2729235fu,0x272a235fu,0x272b235fu,0x272c235fu,0x272d235fu,0x272e235fu,0x272f235fu,0x2730235fu,0x2731235fu}) check(Good,tag);
    for (unsigned i=0;i<32;i++) check(Good,M7_REQUIRED^(1u<<i));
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
    printf("PASS simulated Gen8 with r4 replies, CP init, 2D, SnapMetal submission, cursor, %u failure paths, 32 evidence mismatches\n",Last-1);
}

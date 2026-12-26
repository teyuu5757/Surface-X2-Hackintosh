// SPDX-License-Identifier: MIT
// Host-only bus with independent hardware mailboxes. Never map physical memory.
#define SURFACE_M7 1
#define M6_TABLET 1
#include "../../surface-m5/SurfaceScanout.h"
#if defined(M7_LOCAL_IMAGES)
#include "GpuImages.h"
#else
// Only for the host state-machine tests without local shader assets. No
// rasterizer or shader is emulated. The release tests use the signed-off IB.
namespace m7 {
static unsigned snapTriangle[1371]{},snapWindow[3977]{},snapLayer[6348]{};
struct HostTemplate {
    HostTemplate() {
        auto *r=snapTriangle+1080;
        r[4]=0x70bf8003;r[5]=0x1002c000;r[7]=1080;
        r[18]=r[25]=0x1003b0c0;r[30]=0x1003b040;
        r[20]=r[27]=r[32]=0x5ab11ead;
        for (unsigned i=0;i<4;i++) {
            auto *pass=snapLayer+1235*i+1200;
            memcpy(pass,r,35*4);pass[5]=0x10064000+i*32768;pass[7]=994;
        }
        for (unsigned i=0;i<3;i++) {
            auto *win=snapWindow+1219*i+1184;
            memcpy(win,r,35*4);win[5]=0x1004c000+i*32768;win[7]=1084;
        }
    }
} hostTemplate;
}
#endif
#include "../GpuTrial.h"
#include "client_mock.h"
#include <cassert>
#include <cstdio>
#include <fstream>
#include <map>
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

static std::vector<uint8_t> database() {
    std::vector<uint8_t> data(0x20000);
    auto w=[&](unsigned j,unsigned v) {
        for (int k=0;k<4;k++) data.at(j+k)=v>>(k*8);
    };
    w(4,0x0c0330db); w(8,1); w(12,(9<<16)|512);
    const char *names[]={"gfx.lvl","cx.lvl","mx.lvl","gmxc.lvl","gbx.lvl","SH0","MC0","ACV","CN0"};
    for (unsigned j=0;j<9;j++) {
        unsigned r=144+j*24, a=144+512+16*j;
        memcpy(data.data()+r,names[j],strlen(names[j]));
        w(r+16,0x40000+4*j);w(r+20,8|(16*j<<16));
        if (j<5) {w(a,56<<16);w(a+4,64|(128<<16));}
        else {w(a,1000000);w(a+4,4|(j<<16));}
    }
    return data;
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
    Words data;
    Fault fault;
    bool released=false, allocated=false;
    bool allocate(unsigned n) {
        if (fault==NoMemory) return false;
        data.resize(n/4); allocated=true; return true;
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
    void delay(unsigned n) {us+=n;polls+=n;assert(polls<900000);}
    unsigned ticks() {return us;}
    unsigned level() {return fault==WrongLevel ? 1:2;}
    void clean(void *,unsigned) {}
    bool canWitness() {return directTest>=4;}
    unsigned sampleNs=0;
    unsigned witnessTime(unsigned phase) {
        return sampleNs+=phase==0 ? 65000:phase==2 && (directTest==5 || directTest==9) ?
            53000:phase==1 && directTest==10 ? 28000:6500;
    }
    void sourceBarrier() {}
    void cleanSource(const uint8_t *,unsigned) {}
    void invalidate(void *ptr,unsigned size) {
        if (fault==FenceChanged && regs[0x807]==277 && size==2*page &&
            ptr==pool.translate(0,pixels)) *pool.translate(0,fence)^=1;
    }
    bool recordRaster(const Trial<Bus,Pool> &t,unsigned done) {
        assert(t.stage==Readback && t.acks==5 && t.engine && !drops && !pool.released);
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
        assert(!(traps&(1<<bank)));
        traps|=1<<bank;
        return true;
    }
    bool recordCp(const Trial<Bus,Pool> &t,unsigned event) {
        ++samples;
        assert(!pool.released && t.ready && t.acks==5 && t.el==2);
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
        assert(replies<6 && order[replies++]==id && !pool.released);
        const auto &q=t.q;
        assert(q.captured<=Queue::maxReply);
        if (q.captured) assert(q.reply[0]==q.ack);
        if (!q.reason) {
            assert(q.captured>=3 && q.reply[1]==t.request && !q.reply[2]);
            if (mode==SurfaceR2 && id==15) {
                // r3 recorded the request, outer header and queue indices.
                // The inner header and result in this fixture are synthetic.
                assert(t.request==0x10110f && q.ack==0x1030f);
                assert(t.txRead==20 && t.txWrite==20 && !t.rxRead && t.rxWrite==4);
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
        mm[cb+0x58]=fsr; mm[cb+0x60]=unsigned(va); mm[cb+0x64]=unsigned(va>>32);
        mm[cb+0x68]=syn; mm[0x1400+4*bank]=bank ? 5:1;
    }
    void mmu(unsigned reg,unsigned value) {
        assert(reg<0x40000);writes++;
        if (reg==0x20610 || reg==0x21610) assert(value==1+(reg-0x20610)/page);
        if (fault==RestoreLost && reg==0x20038 && !value) return;
        if (fault==RouteLost && reg==0x804 && !value) return;
        if (fault==SyncLost && reg==0x21000 && !value && drops) mm[0x217f4]=1;
        mm[reg]=value;
    }
    unsigned rd(unsigned dw) {
        if (drops) assert(dw>=0x1b400 || (dw>=0x3c00 && dw<=0x3c46));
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
            assert(fault!=ApertureBusy && (v==0 || v==0x1000));
            if (fault==ApertureLost && v) return;
        }
        if (dw==0x8e09) {
            assert(!regs[0xf400] && !drops && regs[0x81c]==0x1000 && v==0xfc00000 && regs[0x806]==277);
            if (fault==LimitAndFault) {regs[0x8b3]=1;return;}
            if (fault==LostLimit) return;
        }
        if (dw==0xf02 && fault==CacheLost) return;
        if (dw==0x8702 || dw==0x8600 || dw==0x8f01 || dw==0x8f02)
            assert(regs[0x81c]==0x1000 && !regs[0x807]);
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
        if (dw==0x815 && v==3) {assert((fault!=Good || (directTest==2 && bridge.p.error==17)) && !drops);++halts;}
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
        if (dw==0x807 && fault!=QueueStall && fault!=CpStuck && !(fault==FillStall && v>10)) consume(v);
        if (dw==0x807 && v==277 && fault==SqeStopLost) regs[0x815]=0;
        if (dw==0x807 && v==277 && fault==LostReadback) regs[0xf400]=~0u;
    }
    void reply() {
        auto *base=pool.translate(1,regs[0x1f985]);
        assert(base[1]==168 && base[4]==3 && base[5]==3);
        auto *send=base+6,*recv=base+18;
        auto *req=pool.translate(1,send[1])+send[10];
        unsigned ids[]={15,3,14,10,30,33};
        assert(requests<6 && (*req&255)==ids[requests]);
        requests++;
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
            constexpr unsigned sent[]={0x10110f,0x20a003,0x30020e,0x40010a,0x50041e,0x600321};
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
    unsigned streamRecords=0;
    Broker *liveBroker() {return mode==Undeclared || mode==LongSession || mode==NoLayer || (fault>=StreamWrong && fault<=StreamLog) ? &bridge:nullptr;}
    bool recordStream(const Trial<Bus,Pool> &t,const Broker &b,unsigned event) {
        assert(t.stage==Readback && t.render.pass==MetalTriangle && &b==&bridge);
        assert(streamRecords++==event);
        return fault!=StreamLog || event!=0;
    }
    unsigned directTest=0,pins=0;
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
    }
    void serve(Broker &b) {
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
            assert(b.claim() && !b.detach());
            b.release();
            assert(!b.claim());
        }
    }
    void privateCopy(unsigned *r,unsigned tail) {
        unsigned pos=regs[0x806],writes=0;
        std::map<unsigned,unsigned> state;
        if (tail<=pos) {
            assert(tail==90 && pos>7954 && pos<=8044);
            assert((r[pos]>>28)==7 && ((r[pos]>>16)&127)==0x10 && (r[pos]&16383)==8191-pos);
            for (++pos;pos<8192;pos++) assert(!r[pos]);
            pos=0;
        }
        if (r[pos]==packet(0x10,42)) {
            assert(mode==LongSession && tail-pos==90);
            for (unsigned i=1;i<43;i++) assert(!r[pos+i]);
            regs[0x806]=pos+43;
            if (r[pos+54]==994) {
                // Check all four relocated IBs, data and code page permissions.
                // Model the result fence, never claim this emulates IR3.
                auto *ib=r+pos+47;
                unsigned i=bridge.p.layerIssued;
                unsigned base=layerVA+i*windowStride;
                assert(i<4 && ib[5]==base+0x4000 && ib[20] && ib[20]==ib[27] && ib[20]==ib[32]);
                for (unsigned j=0;j<windowStride;j+=page)
                    assert((pool.pte(Gfx,base+j)&4095)==metalReadOnly);
                assert((pool.pte(Gfx,uniformVA)&4095)==metalReadOnly);
                for (unsigned j=0;j<windowStride/4;j++)
                    assert(*pool.translate(Gfx,base+4*j)==layerWord(i,j));
                assert(*pool.translate(Gfx,uniformVA+22*4)==layerFloat(panelWidth));
                *pool.translate(Gfx,resultVA)=*pool.translate(Gfx,sourceVA);
                *pool.translate(Gfx,fence+192)=*pool.translate(Gfx,fence+64)=ib[20];
                *pool.translate(Gfx,fence+128)=3;
                regs[0x806]=tail;
                return;
            }
            if (canWitness() && bridge.p.tests<2) {
                using T=Trial<Bus,Pool>;
                unsigned *ib=r+pos+47;
                unsigned k=bridge.p.tests;
                assert(ib[5]==windowVA+0x4000 && ib[7]==1084 && !pins);
                for (unsigned off=0;off<panelBytes;off+=page) {
                    bool wb=Tables<Pool>::witnessWB(off/page,k);
                    assert((pool.pte(Gfx,importVA+off)&4095)==(wb ? snoopReadOnly:metalReadOnly));
                    assert(pool.translate(Gfx,importVA+off)==pool.translate(Gfx,sourceVA+off));
                    auto *dst=pool.translate(Gfx,resultVA+off);
                    memcpy(dst,pool.translate(Gfx,sourceVA+off),page);
                    if (off<T::witnessBytes && directTest!=5 && directTest<8 && (!wb || directTest==6))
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
                    assert(pool.pte(Gfx,importVA+off)==(expected|((directTest==4 || directTest==8) ? snoopReadOnly:metalReadOnly)|panelXN));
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
                if (state[0xb2c2]==importVA) {
                    assert(directTest && pins==1 && w==panelWidth && ht==panelHeight);
                    unsigned va=state[0x8c18];
                    assert(va==resultVA || va==flipVA || va==flipVA+flipStep);
                    for (unsigned off=0;off<panelBytes;off+=page) {
                        uint64_t expected=0x200000000ULL+2*(off&~16383u)+(off&16383u);
                        assert(pool.pte(Gfx,importVA+off)==(expected|metalReadOnly|panelXN));
                        assert(!pool.pte(Micro,importVA+off));
                        if (va!=resultVA) assert(pool.pte(Gfx,va+off)==
                            ((bridge.dpu.base+(va==flipVA ? 0:panelBytes)+off)|panelXN|sharedPage));
                        void *dst=va==resultVA ? static_cast<void *>(pool.translate(Gfx,resultVA+off)):panelOut+off;
                        memcpy(dst,prepared+off,page);
                    }
                    if (directTest==2) pool.translate(Gfx,resultVA)[32]^=1;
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
                if (fault!=StreamFence) *pool.translate(0,v[1])=v[3];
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
    void consume(unsigned tail) {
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
    if (f==RouteLost) assert(t.domain.routesBack==5 && !t.domain.banksBack && bus.mm[0x20000]==0x1027);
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
        t.faults[1].raw==0x400 && t.mem.privileged==1031 && t.mem.shared==10936);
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
        assert(t.render.layers==layers && bus.triangles==(mode==LongSession ? 2u:1u) && t.wptr==(mode==LongSession ? 3150u:711+90*layers+(mode==Undeclared ? 990:mode==NoLayer ? 90:0)+(mode==SurfaceR7 ? 123:0)) &&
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
int main(int argc,char **argv) {
    if (argc==4) {
        micro=file(argv[1],117596); mainSQ=file(argv[2],119828);auxAQ=file(argv[3],31940);
    } else {assert(argc==1);synthetic();}
    assert(images().valid());
    for (unsigned direct:{1u,2u,3u,4u,5u,6u,7u,8u,9u,10u}) {
        Pool pool{};
        Bus bus(pool,Good,LongSession);
        bus.directTest=direct;
        bus.bridge.dpu.base=0x94020000;
        bus.bridge.dpu.enabled=2;
        Trial<Bus,Pool> t(bus,pool,images());
        assert(t.run(M7_REQUIRED)==(direct!=2));
        if (direct>=4) {
            const auto &p=bus.bridge.p;
            assert(p.tests==2 && p.proven==(direct==4 || direct==7 || direct==8));
            assert(p.cached==((direct==4 || direct==8) ? 3:0) && p.cached+p.cleaned==3);
            assert(p.verifiedWB==(direct==4 || direct==8) && p.wbStale==(direct==6 ? 4096u:0u));
            assert(p.controlStale==(direct==5 || direct>=8 ? 0u:4096u) && !p.unexpected);
            assert(p.method==(direct==8 ? 2u:direct==4 || direct==7 ? 1u:0u));
            assert(p.resident==((direct==5 || direct==9 || direct==10) ? 0u:3u));
        }
        assert(!bus.pins && t.released && t.restored && t.domain.synced==3);
    }
    puts("PASS paired WB witnesses, stale reads, inconclusive control and tiled fallback");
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
    for (unsigned tag:{0x2700231fu,0x2701231fu,0x2702231fu,0x2703231fu,0x2704235fu,0x2705235fu,0x2706235fu,0x2707235fu,0x2708235fu,0x2709235fu,0x270a235fu,0x270b235fu,0x270c235fu,0x270d235fu,0x270e235fu,0x270f235fu,0x2710235fu,0x2711235fu,0x2712235fu,0x2713235fu,0x2714235fu,0x2715235fu,0x2716235fu,0x2717235fu,0x2718235fu,0x2719235fu,0x271a235fu,0x271b235fu,0x271c235fu}) check(Good,tag);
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

// SPDX-License-Identifier: MIT
// Host-only bus with independent hardware mailboxes. Never map physical memory.
#include "../GpuTrial.h"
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
            SyncLost,ReleaseLost,ClockUndoLost,DrainLogLost,Last};
enum ClockMode {Echo,SurfaceR1,NoCOn,ExistingPll,SurfaceR2,SurfaceR4,AlreadyNormal,SlowStop,Ifpc};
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
        uint64_t desc=0;
        memcpy(&desc,ptr(leaf(bank,va)),8);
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
    unsigned drops=0, drains=0, halts=0, gbifStep=0, offReads=0, pending=0;
    ClockMode mode;
    Bus(Pool &p,Fault f,ClockMode m=Echo):pool(p),fault(f),mode(m) {
        mm[0x20]=0x7c017e19; mm[0x24]=0x40000019; mm[0x28]=0x5522;
        regs[0x9e000/4+0x87]=7;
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
    void delay(unsigned n) {us+=n;assert(us<900000);}
    unsigned ticks() {return us;}
    unsigned level() {return fault==WrongLevel ? 1:2;}
    void clean(void *,unsigned) {}
    void invalidate(void *ptr,unsigned size) {
        if (fault==FenceChanged && regs[0x807]==277 && size==2*page &&
            ptr==pool.translate(0,pixels)) *pool.translate(0,fence)^=1;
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
        if (t.engine) {
            assert(drops==unsigned(event>=2));
            if (t.drain.path==1) assert(!halts && t.seen==t.cookie);
            if (event>=2) assert(!regs[0x3c45]);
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
        if (drops) assert(dw>=0x1b400 || (dw>=0x3c00 && dw<=0x3c46));
        if (dw==0x1f994 && v==(1u<<31)) {
            assert(!drops++);
            if (fault==IdleStuck) regs[0x1f7e9]=3;
            if (fault==StaleHalt) regs[0x3c46]=3;
            if (mode==Ifpc) {regs[0x1f7e9]=3;regs[0x1f7e8]=3;}
        }
        if (dw==0x3c45 && drops) {
            assert((!v && (gbifStep==1 || gbifStep==2)) || v==gbifStep+1);
            gbifStep=v ? v:3;
            if (mode==SlowStop) pending=8;
            else if (!((v==1 && fault==ClientTimeout) || (v==2 && fault==ArbTimeout) ||
                       (!v && fault==ClearTimeout))) regs[0x3c46]=v;
        }
        if (dw==0x815 && v==3) {assert(fault!=Good && !drops);++halts;}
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
        if (dw==0x815 && v==3 && fault==CpStuck) regs[dw]=1;
        if (dw==0x815 && v==1 && fault==NoSqe) regs[dw]=0;
        if (dw==0x801 && fault==HighBase) regs[dw]=1;
        if (dw==0xa && fault==BusStall) regs[dw]=1;
        if (dw==0x1f986 && fault!=HfiInitStall) regs[0x1f980]=v;
        if (dw==0x1f994 && v==1) reply();
        if (dw==0x1f994 && v==(1u<<30) && fault!=NoGx) regs[0x1f992]=1u<<31;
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
            if (regs[0x807]==277) assert(gbifStep==3 && !regs[0x1fc10]);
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
    void consume(unsigned tail) {
        auto *r=pool.translate(0,regs[0x800]);
        assert(tail<8192 && regs[0x815]==1);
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
        (f>=IdleStuck && f<=TransientOff) || f==RouteLost || f==SyncLost || f==ReleaseLost;
    assert(pool.released==!retain && t.released==pool.released && bus.drains==5);
    if (retain) assert(!t.restored);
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
        t.faults[1].raw==0x400 && t.mem.privileged==1031 && t.mem.shared==72);
    if (!retain)
        for (unsigned i=0;i<4;i++) assert(bus.regs[0x3c03+i]==0x12300+i);
    if (mode==SurfaceR1) assert(pass && t.power.after[1]==0x08000000 && (t.power.indirect&4));
    if (f==ExtendedId || f==StaleBank || f==UnknownStream) assert(t.stopped==Mapping && !t.mapped);
    if (pass) assert(t.drain.path==1 && !bus.halts && bus.drops==1 && bus.gbifStep==3 &&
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
    for (unsigned i=0;i<Last;i++) check(Fault(i));
    assert(M7Platform(0x100ff,2)==M7_SURFACE_EL2 && !M7Platform(0x100ff,1));
    for (unsigned i=0;i<32;i++) assert(!M7Platform(0x100ff^(1u<<i),2));
    for (auto m:{SurfaceR1,NoCOn,ExistingPll,SurfaceR2,SurfaceR4,AlreadyNormal,SlowStop,Ifpc}) check(Good,M7_REQUIRED,m);
    for (unsigned tag:{0x2700231fu,0x2701231fu,0x2702231fu,0x2703231fu,0x2704235fu}) check(Good,tag);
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
    printf("PASS simulated Gen8 with r4 replies, CP init and guarded fill, %u failure paths, 32 evidence mismatches\n",Last-1);
}

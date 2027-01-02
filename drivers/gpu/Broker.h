// SPDX-License-Identifier: MIT
// What the display and the GPU share: the desktop's frames on their way to the panel, the display engine's record, the pointer
// beside the flips, and what the journal says of all that. One of it, made before either starts (SurfaceGPU.h).
//
// Until 27.3-0.0.23 this was MetalBridge.h, and the commands of the two older routes went through it too (deprecated/gpu).
#pragma once
#include <stdint.h>
#include <string.h>
#include "../display/PanelShift.h"
#include "../display/CursorLayer.h"
#include "../display/PanelClock.h"
#include "../../diagnostics/StackGauge.h"

// Constructs an object in memory from the kernel heap. Kernel threads have
// 16 KB of stack, so nothing large is a local variable in this driver.
namespace m7 { struct Emplace { void *at; }; }
inline void *operator new(size_t,m7::Emplace p) noexcept {return p.at;}
inline void operator delete(void *,m7::Emplace) noexcept {}

namespace m7 {
constexpr unsigned panelWidth=2880, panelHeight=1920, packedRow=4*panelWidth;
constexpr unsigned panelBytes=packedRow*panelHeight;
// The surface of one swap, given by the display alone. A prepare reference of
// its own outlives the swap while the frame waits for its turn.
struct FrameSource {
    void *memory=nullptr;
    uint64_t offset=0;
    bool (*hold)(void *)=nullptr;
    void (*drop)(void *)=nullptr;
    uint64_t (*segment)(void *,uint64_t,unsigned &)=nullptr;
    unsigned layout=0; // display-validated BGRA, &BGA linear or &BGA tile accounting
    // 27.3-1.1.4: a picture of another size than the panel's, where on it it goes, and how large it is there (drivers/display/FramePlace.h). No width: it is the panel's.
    unsigned width=0,height=0,row=0,left=0,top=0,shownWidth=0,shownHeight=0;
};
// One immutable acquisition record per display route. No glyphs, surface IDs,
// desktop pixels or absolute buffer addresses in the journal.
struct Beam {
    unsigned prior=0,after=0,attempt=0,status=0,total=0,lines=0,wraps=0,frames=0;
    unsigned stride=0,unpack=0,left=0,right=0,mixer=0,mixerR=0,offset=0;
};
// What the GPU does for the display (GpuTrial.h, turnipShow), under the lease and on the display's thread. 0: done. 1: a wrong
// argument, nothing changed. 2: not now. 3: the GPU is in doubt and the service is closing. 4: no room, wait for a copy to end.
struct FrameGate {
    // Notes what has ended since, and never waits. Waits until nothing is left.
    unsigned (*poll)(void *);
    unsigned (*drain)(void *);
    // The copy of a surface to scan buffer 1 or 2, behind what is submitted
    // already, and the release of the surface once that copy has ended
    // (FrameView::scanned).
    unsigned (*scan)(void *,const FrameSource &,unsigned slot);
    unsigned (*unscan)(void *);
};
// For the journal.
struct Stats {
    enum : unsigned {
        Completed,                      // jobs of the GPU that have ended
        // Frames handed to the GPU, those of them that waited for the display first, the time in the display's thread, its waits
        // for a scan buffer (all, the longest), and moves of the pointer that went with a flip. Times in microseconds.
        Queued, Deferred, SwapUs, QueueUs, QueueMost, Rode,
        // GpuScale.h: the row now, how often it changed and failed to, the temperature of the hottest sensor (tenths of a degree,
        // last and highest), readings that were not valid, and milliseconds spent in each of the nine rows.
        Level, Votes, VoteFails, Heat, MostHeat, HeatBad, LevelMs, Count=LevelMs+9 };
    unsigned v[Count]{};
};
struct Crossbar {
    unsigned active=0, bg[2]{}, used[2]{}, src[2]{}, mode=0, stage=0, pipes=0;
};
struct DisplayPath {
    unsigned second=0, attr=0, fmt=0, ctrl=0, fault=0, config=0, upstream=0;
    unsigned walked=0, bytes=0, why=0, denied=0, depth=0;

    unsigned hits=0,slot=0,smr=0,route=0,cbar=0,cba2r=0,ctl=0,fsr=0,leaves=0,error=0;
};
struct DisplayLink {
    unsigned control=0,id0=0,id1=0,id2=0;
    DisplayPath paths[2]{};
    Beam beam{};
    Crossbar mux{};
    void *board=nullptr;
    void (*prepare)(void *,unsigned)=nullptr;
    bool (*flip)(void *,unsigned)=nullptr;
    bool (*post)(void *,unsigned)=nullptr;
    int (*retire)(void *,bool)=nullptr;
    unsigned phase=0,polls=0;
    bool (*pointer)(void *,const uint8_t *,int,int,unsigned,unsigned,bool)=nullptr;
    int (*poll)(void *)=nullptr;
    bool (*restore)(void *)=nullptr;
    void (*recover)(void *,unsigned,uint8_t *)=nullptr;
    unsigned base=0,tag=0,proof=0,room=0,sids=0,walk=0,layout=0,fmt=0,mode=0;
    unsigned copy=0,low=0,cover=0,clockMask=0,counter=0,checks=0,tries=0;
    unsigned enabled=0,fail=0,slot=0,moves=0,hidden=0,restored=0,lost=0;
    unsigned leaving=0;                     // somebody is giving the hardware back (Broker::unused)
    // 27.3-0.9.16: what a later look found otherwise, by SplitDisplay::inspect and by strange(); how often mend() cured it; and restore()'s own notes.
    unsigned found=0,strange=0,mended=0,gave[4]{};
};
// rc26. The tick of the panel, and what the journal says of it and of the
// pointer. Allocated by itself: PresentationLog::Data has no room left.
struct PointerPace {
    PanelClock clock;
    // For the record. ALONE: sent without a flip. JOINED: flips that took a pending
    // pointer along. AGE: from a move to the panel, in microseconds. SLOW: 40 ms
    // or more of it. EARLY, TAKEN: DisplayEngine.h, with the smallest line.
    unsigned alone,joined,aged,ageUs,ageMost,slow,early,earlyLine,taken,takenLine;
    // How late the timers came: the tick, and the one of flips and pointer.
    unsigned tickAt,turnAt,tickLate,turnLate,tickMost,turnMost;
    // The timing that the firmware left in the interface of the display engine,
    // only read, for a later change to 120 Hz, as Guoguang did 60 to 90
    // (X1EDpuTiming.h). rc27: the DisplayPort link is not read. rc26 did at the
    // start of the display, with X1E's offset, and the machine reset (DisplayMap.h).
    static constexpr unsigned intfRegs[]={0x04,0x08,0x0c,0x14,0x1c,0x24,0x2c,0x34,0x3c,0x40,0x60,0x64,0x90,0x170};
    unsigned intf[14],told;
    void saw(unsigned what,unsigned line) {
        if (!what) {++joined;return;}
        auto &n=what==1 ? early:taken;
        auto &least=what==1 ? earlyLine:takenLine;
        if (!n++ || line<least) least=line;
    }
    void arrived(unsigned us) {
        ++aged;ageUs+=us;
        if (us>ageMost) ageMost=us;
        if (us>=40000) ++slow;
    }
    // A timer meant for DUE came at NOW. Later by a millisecond counts.
    static void came(unsigned now,unsigned &due,unsigned &late,unsigned &most) {
        const int us=due ? int(now-due):0;
        due=0;
        if (us<=0) return;
        if (us>=1000) ++late;
        if (unsigned(us)>most) most=unsigned(us);
    }
};
// rc25, the pointer beside the flips (SurfaceScanout.h). LOAD puts it into the
// flip that is about to be written, EDGE tells the time left until the panel
// takes a flush. WHO is the display's own state: CARRY is called for every
// flip, IDLE while the display's thread waits for something.
struct PointerLink {
    bool (*load)(void *,const uint8_t *,int,int,unsigned,unsigned,bool);
    unsigned (*edge)(void *);
    void (*carry)(void *);
    void (*idle)(void *);
    void *who;
    unsigned riding;    // the flip under way has the pointer: 1 shown, 2 hidden
    // rc26. DUE: until a pointer sent alone may have landed. TICK: PanelClock.h.
    unsigned (*due)(void *);
    unsigned (*tick)(void *);
    int (*tint)(void *,const unsigned *,bool);  // the colours of the finished picture (DisplayEngine.h)
    unsigned landed;        // when the last flip was seen on the panel, 0 none
    unsigned since;         // when the oldest move in the pointer under way came
    PointerPace *pace;      // may be null
    void (*soon)(void *,unsigned us);           // a long refresh is to be ended then (PanelFollow.h); WHO2: the display
    void *who2;
    void arrived(unsigned now) {
        if (since && pace) pace->arrived(now-since);
        since=0;
    }
};
// rc25. What took 20 ms or more, by the clock of the flips (trace.stamp), so that a pause in SurfaceDrag's record can be looked up.
// The journal writes what is new since its last record.
struct Stalls {
    // As the journals have counted them since rc25. QUEUE: the display's thread for a scan buffer. PANEL: a flip.
    enum : unsigned { Queue=3, Panel=4 };
    static constexpr unsigned capacity=64;
    struct Entry {unsigned at,kind,us,submits;} entry[capacity];
    unsigned count,told;    // TOLD: up to where the journal has them
};
// rc22. A frame on its way: the GPU copies the surface to the picture that is not on the panel, behind the commands that draw it,
// and the display engine flips. A frame that comes while the last flip is not on the panel yet waits here (NEXT) until a picture
// is free. SCANNED is written by whoever polls, under the lease; the rest belongs to the display's own thread.
struct FrameView {
    unsigned busyUs;            // the copies' time, with the drawing before them
    unsigned since;             // when the copy under way was asked for, 0: none
    unsigned scan, scanned;     // the picture being copied to; the copy has ended
    unsigned scanAt, nextAt, postAt;
    FrameSource next;
};
// X1EGopDisplay eaa3489 separates programming from confirmed scanout.
// The X2 display gate is the sole producer. Export a bounded read-only
// timing history, never IOSurface IDs, pixels, addresses or cursor details.
// Each slot is published only after all fields are complete. Reads do not
// take the GPU lease or extend its lifetime.
struct PresentationLog {
    static constexpr unsigned capacity=128;
    struct Entry { unsigned sequence,submit,confirm,route,jobs,epoch; };
    // SurfaceDisplay must stay inside the 16 KiB kalloc type limit.
    // Optional, owned for the same lifetime as the display and its broker.
    struct Data {
        Entry slots[capacity];
        const FrameGate *gate;          // null until the display's pictures are the GPU's
        Stats stats;
        FrameView view;
        PointerLink pointer;
        Stalls *stalls;
    };
    static_assert(sizeof(Data)<=16384);
    Data *data=nullptr;
    unsigned latest=0,start=0,jobs=0;
    static constexpr unsigned copied=64;    // the way of every frame here, by the number it has had since rc24
    unsigned (*stamp)()=nullptr;
    void latch(unsigned us) {
        if (!data) return;
        unsigned seq=__atomic_load_n(&latest,__ATOMIC_RELAXED)+1;
        if (!seq) return;
        auto &slot=data->slots[seq%capacity];
        __atomic_store_n(&slot.sequence,0,__ATOMIC_SEQ_CST);
        __atomic_store_n(&slot.submit,start,__ATOMIC_RELEASE);
        __atomic_store_n(&slot.confirm,us,__ATOMIC_RELEASE);
        __atomic_store_n(&slot.route,copied,__ATOMIC_RELEASE);
        __atomic_store_n(&slot.jobs,jobs,__ATOMIC_RELEASE);
        __atomic_store_n(&slot.epoch,0,__ATOMIC_RELEASE);
        __atomic_store_n(&slot.sequence,seq,__ATOMIC_RELEASE);
        __atomic_store_n(&latest,seq,__ATOMIC_RELEASE);
    }
    // The caller requests a specific sequence, or zero to get the head.
    // Returning sequence zero reports a gap without exposing a torn slot.
    void sample(unsigned want,uint64_t *out) const {
        unsigned head=__atomic_load_n(&latest,__ATOMIC_ACQUIRE);
        out[0]=head;
        out[1]=out[2]=out[3]=out[4]=0;
        if (!data || !want || want>head || head-want>=capacity) return;
        auto &s=data->slots[want%capacity];
        if (__atomic_load_n(&s.sequence,__ATOMIC_ACQUIRE)!=want) return;
        unsigned a=__atomic_load_n(&s.submit,__ATOMIC_ACQUIRE);
        unsigned z=__atomic_load_n(&s.confirm,__ATOMIC_ACQUIRE);
        unsigned r=__atomic_load_n(&s.route,__ATOMIC_ACQUIRE);
        unsigned n=__atomic_load_n(&s.jobs,__ATOMIC_ACQUIRE);
        unsigned e=__atomic_load_n(&s.epoch,__ATOMIC_ACQUIRE);
        if (__atomic_load_n(&s.sequence,__ATOMIC_ACQUIRE)!=want) return;
        out[1]=want;out[2]=(uint64_t(a)<<32)|z;out[3]=(uint64_t(n)<<32)|r;out[4]=e;
    }
};
// rc29. A GPU that starts by itself runs while the display's power has yet to
// settle, and nothing says how often the system's word goes on and off in that
// time. Before the display has been lit once, a suspension is that and no sleep:
// it is counted, and the service goes on.
struct FirstLight {
    bool seen;
    unsigned held;
    bool ends(bool dark,bool suspended) {
        seen|=!dark;
        if (seen) return suspended;
        held+=suspended;
        return false;
    }
};
struct Broker {
    PresentationLog trace{};
    DisplayLink dpu{};
    // Of this start's frames. WAITING: a flip is on its way. FALLBACK: a frame the GPU had taken and did not deliver.
    struct Progress {
        unsigned waiting=0,submitted=0,confirmed=0,cancelled=0,fallback=0,postUs=0,cursorFrames=0;
        unsigned error=0;           // 60: the GPU is lost (GpuTrial.h, otherLost)
    } p{};
    enum : unsigned { InFlight=1, Latched=2, Cancelled=3 };
    // Only the display gate touches the DPU. The worker may sample a
    // completion under its lease, including during GPU shutdown. It never
    // polls hardware or releases a slot based on a submission count.
    int advanceDisplay(bool wait) {
        if (read(dpu.phase)!=InFlight) return 1;
        int done=read(dpu.enabled) && dpu.retire ? dpu.retire(dpu.board,wait):-1;
        if (!done && !wait && ++dpu.polls<4) return 0;
        if (done>0 && trace.stamp) trace.latch(trace.stamp());
        landed(done>0);
        store(dpu.phase,done>0 ? Latched:Cancelled);
        return done>0 ? 1:-1;
    }
    void landed(bool shown) {
        if (!trace.data) return;
        auto &riding=trace.data->pointer.riding;
        if (shown && trace.stamp) {
            const unsigned now=trace.stamp();
            trace.data->pointer.landed=now ? now:1;
            if (riding) trace.data->pointer.arrived(now);
        }
        if (shown && riding) {
            add(riding==1 ? dpu.moves:dpu.hidden);
            count(Stats::Rode);
        }
        riding=0;
    }
    // rc25. A wait of KIND that began at BEGIN is over.
    void waited(unsigned kind,unsigned begin,unsigned end,unsigned sum=Stats::Count,unsigned most=Stats::Count) {
        if (!trace.data) return;
        const unsigned us=end-begin;
        auto &k=trace.data->stats.v;
        if (sum<Stats::Count) count(sum,us);
        if (most<Stats::Count && us>read(k[most])) store(k[most],us);
        auto *s=trace.data->stalls;
        if (!s || us<20000) return;
        const unsigned n=__atomic_fetch_add(&s->count,1u,__ATOMIC_ACQ_REL);
        s->entry[n%Stalls::capacity]={end,kind,us,read(k[Stats::Completed])};
    }
    void idle() {
        if (trace.data && trace.data->pointer.idle) trace.data->pointer.idle(trace.data->pointer.who);
    }
    void harvest() {
        if (!p.waiting) return;
        unsigned phase=read(dpu.phase);
        if (phase==InFlight) return;
        if (phase==Latched) ++p.confirmed;
        else ++p.cancelled;
        p.waiting=0;
    }
    // 27.3-0.9.2. ENABLED goes to 0 first, and then it takes up to 25 ms until the display's hardware is as it was. Meanwhile the GPU's service saw it
    // free, looked at the hardware anew and unmapped its registers under whoever was still waiting here: the kernel crashed (measured, 15 s after
    // the start). So who gives it back says so before and until it is done, and unused() is asked, not ENABLED.
    void resetDisplay(unsigned why) {
        __atomic_add_fetch(&dpu.leaving,1u,__ATOMIC_ACQ_REL);
        if (__atomic_exchange_n(&dpu.enabled,0u,__ATOMIC_ACQ_REL)) {
            if (read(dpu.phase)==InFlight) store(dpu.phase,Cancelled);
            if (why) store(dpu.fail,why);
            if (dpu.restore && dpu.restore(dpu.board)) add(dpu.restored);
            else add(dpu.lost);
            dpu.slot=0;
            shift.posted=0;
            if (trace.data) trace.data->pointer.riding=0;
        }
        __atomic_sub_fetch(&dpu.leaving,1u,__ATOMIC_ACQ_REL);
    }
    // In this order: whoever sees ENABLED at 0 because of a reset sees LEAVING until that has ended.
    bool unused() const {return !read(dpu.enabled) && !read(dpu.leaving);}
    enum : unsigned { Cold, Open, Leased, Failed, Closed };
    uint64_t console=0; // Set once, by whichever of the two services starts first.
    // rc29: the place of the display's two pictures (ScanStore.h). dpu.base has the same once the display's hardware has been
    // checked.
    unsigned slots=0;
    struct CursorLayer *layer=nullptr;     // the display's, 0 until it has started
    PanelShift shift{};                    // 27.3-1.0.21: how far beside its place the picture stands on the panel
    unsigned state=Cold, missed=0, cpuFrames=0, closing=0, failed=0;
    unsigned suspended=0, terminating=0;
    // 1: the kernel core of turnip/ starts or runs. 2: it has ended, or did not get there, and does not come back in this session.
    unsigned core=0;
    // 27.3-0.0.20: WindowServer hands a frame over when its commands are submitted. Waits until the GPU has written the IOSurface,
    // at most NS; false: it has not (turnip::drawn).
    bool (*drawn)(const void *surface,uint64_t ns)=nullptr;
    // rc17. SUSPENDED ends the GPU's service; that the display's client has not lit the display is a state of its own (dark()): the
    // client is WindowServer, which needs the GPU before it lights anything. So a real sleep alone suspends, that is system power
    // off after it has been on: the first notice comes with it not on yet (rc17 on the Surface). dark() keeps what belongs to the
    // display, its pictures and the pointer's plane.
    // The display driver's notices in one place, so that a Mac can run them in the orders a boot has. POWER, also for the journal:
    // 1 system power is on, 2 the client's power is on, 4 system power has been on, 16 the family has stopped the hardware, 32 the
    // display is not lit.
    unsigned power=32;
    bool dark() const {return read(power)&32;}
    void powered(bool system,bool client,bool stopped=false) {
        const bool ending=read(terminating),lit=system && client && !stopped && !ending;
        const unsigned word=(read(power)&4)|(system ? 1u|4u:0u)|(client ? 2u:0u)|(stopped ? 16u:0u)|(lit ? 0u:32u);
        store(power,word);
        store(suspended,ending || ((word&4) && !system) ? 1:0);
    }
    unsigned (*now)(void *)=nullptr;
    void *context=nullptr;                  // the service's, while the display may ask it (FrameGate)
    void (*rest)(unsigned)=nullptr;
    unsigned urgent=0;                      // the display's thread waits for the lease
    static unsigned read(const unsigned &v) {return __atomic_load_n(&v,__ATOMIC_ACQUIRE);}
    static void store(unsigned &dst,unsigned v) {__atomic_store_n(&dst,v,__ATOMIC_RELEASE);}
    static void add(unsigned &v) {__atomic_fetch_add(&v,1u,__ATOMIC_RELAXED);}
    bool take(unsigned want,unsigned value) {
        return __atomic_compare_exchange_n(&state,&want,value,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
    }
    bool claim() {
        if (read(closing) || read(suspended)) return false;
        if (take(Open,Leased)) return true;
        if (read(state)==Leased) add(missed);
        return false;
    }
    bool enter(unsigned limit) {
        if (claim()) return true;
        if (!trace.stamp || !rest || read(state)!=Leased) return false;
        add(urgent);
        const unsigned begin=trace.stamp();
        bool ok=false;
        for (unsigned used=0;!ok && used<limit;used=trace.stamp()-begin) {
            const unsigned s=read(state);
            if ((s!=Leased && s!=Open) || read(closing) || read(suspended)) break;
            if (s==Open) ok=claim();
            if (!ok) rest(20);
        }
        __atomic_fetch_sub(&urgent,1u,__ATOMIC_RELAXED);
        return ok;
    }
    void release() {store(state,p.error ? Failed:Open);}
    // Only the worker detaches, once the display's thread has given the lease back.
    bool detach() {
        store(closing,1);
        if (read(state)==Leased || (!take(Open,Closed) && read(state)!=Closed && read(state)!=Failed))
            return false;
        if (trace.data && trace.data->gate && context) {
            // No flip from here: the display engine belongs to the display's thread.
            dropNext();
            if (!trace.data->gate->drain(context) && trace.data->view.scan) (void)trace.data->gate->unscan(context);
            trace.data->view.scan=0;
        }
        harvest();
        context=nullptr;now=nullptr;
        return true;
    }
    unsigned time() const {return now ? now(context):0;}
    // rc22. See FrameView. All of these under the lease and on the display's thread. The names are of the route they were made
    // for (deprecated/gpu/vulkan).
    bool onNative() const {return trace.data && trace.data->gate && context;}
    bool nativeReady() const {
        return onNative() && !p.error && console && read(dpu.enabled)==2 && dpu.base &&
            dpu.post && dpu.retire && dpu.recover && !dark();
    }
    void count(unsigned what,unsigned n=1) {if (trace.data) __atomic_add_fetch(&trace.data->stats.v[what],n,__ATOMIC_RELAXED);}
    void dropNext() {
        auto &s=trace.data->view.next;
        if (s.memory) s.drop(s.memory);
        s={};
    }
    unsigned startNative(const FrameSource &s,unsigned at) {
        auto &v=trace.data->view;
        const unsigned slot=dpu.slot==1 ? 2:1,code=trace.data->gate->scan(context,s,slot);
        if (code) return code;
        v.scan=slot;v.scanAt=at;
        return 0;
    }
    void pumpNative() {
        auto &v=trace.data->view;
        const auto *g=trace.data->gate;
        if (!g || !context || p.error) return;
        if (g->poll(context)) return;
        if (v.scan && read(v.scanned)) {
            const unsigned slot=v.scan;
            v.scan=0;
            if (g->unscan(context)) return;
            const unsigned sent=time();
            shift.posted=slot;
            if (read(dpu.enabled) && dpu.post(dpu.board,slot)) {
                p.postUs+=time()-sent;
                dpu.slot=slot;
                trace.start=v.scanAt;
                trace.jobs=read(trace.data->stats.v[Stats::Completed]);
                p.waiting=1;
                ++p.submitted;
                dpu.polls=0;
                v.postAt=time();
                store(dpu.phase,InFlight);
            } else {resetDisplay(12);++p.fallback;add(failed);}
        }
        if (read(dpu.phase)==InFlight) {
            // Not advanceDisplay(): that one gives up after a few looks, and
            // this one looks several times in a frame.
            const int now=read(dpu.enabled) && dpu.retire ? dpu.retire(dpu.board,false):-1;
            if (now>0) {
                if (trace.stamp) {
                    const unsigned at=trace.stamp();
                    trace.latch(at);
                    waited(Stalls::Panel,v.postAt,at);
                }
                landed(true);
                store(dpu.phase,Latched);
            } else if (now<0 || time()-v.postAt>200000) {
                store(dpu.phase,Cancelled);
                resetDisplay(12);
            }
        }
        harvest();
        if (v.next.memory && !v.scan && read(dpu.phase)!=InFlight) {
            const unsigned code=nativeReady() ? startNative(v.next,v.nextAt):1;
            if (code==4) return;
            if (code) {++p.fallback;add(failed);}
            dropNext();
        }
    }
    bool nativePending() const {
        const auto *d=trace.data;
        return d && d->gate && (d->view.scan || d->view.next.memory || read(dpu.phase)==InFlight);
    }
    // From the display's timer. Says whether to come again.
    bool turnNative() {
        if (!nativePending()) return false;
        if (read(closing) || read(suspended)) return false;
        const unsigned s=read(state);
        if (s!=Open && s!=Leased) return false;
        if (take(Open,Leased)) {pumpNative();release();}
        return nativePending();
    }
    // Everything handed to the GPU has ended, and a copy that was under way is posted.
    bool quietNative() {
        if (!onNative()) return true;
        dropNext();
        if (trace.data->gate->drain(context)) return false;
        if (trace.data->view.scan) pumpNative();
        return !p.error;
    }
    // Before the CPU copies a surface itself (any frame the GPU did not take): no copy of the GPU's comes
    // behind it.
    void finishNative() {
        if (!onNative() || !enter(16000)) return;
        (void)quietNative();
        release();
    }
    bool presentNative(const FrameSource *s,bool cursor) {
        if (!onNative() || !s || !s->memory || !s->hold || !s->drop || (s->layout!=1 && s->layout!=2) || !trace.stamp) return false;
        const unsigned begin=trace.stamp();
        unsigned rested=0,panel=begin;      // PANEL: since when it is the panel alone that this waits for
        if (!enter(4000)) return false;
        auto &v=trace.data->view;
        bool ok=false;
        for (;;) {
            pumpNative();
            if (!nativeReady()) break;
            if (!v.next.memory) {
                unsigned code=4;
                if (!v.scan && read(dpu.phase)!=InFlight) code=startNative(*s,begin);
                if (code==4 && s->hold(s->memory)) {
                    v.next=*s;v.nextAt=begin;
                    count(Stats::Deferred);
                    code=0;
                }
                ok=!code;
                break;
            }
            // Two frames ahead of the panel already: this is the pace of the display. A program may also have the GPU for seconds, with
            // the copy behind it in the line. That is no fault, and the CPU could not show the frame sooner: it is not drawn yet. Whether
            // the GPU hangs is for its own driver to say (turnip::round), and then the display is no longer nativeReady().
            if (v.scan) panel=trace.stamp();
            else if (trace.stamp()-panel>100000) break;
            release();
            if (!rested) rested=trace.stamp();
            idle();
            if (rest) rest(1000);
            if (!enter(4000)) return false;
        }
        if (rested) waited(Stalls::Queue,rested,trace.stamp(),Stats::QueueUs,Stats::QueueMost);
        if (ok) {
            count(Stats::Queued);
            if (cursor) ++p.cursorFrames;
        }
        count(Stats::SwapUs,trace.stamp()-begin);
        release();
        return ok;
    }
};
// It has an allocation of its own. Statistics go to PresentationLog::Data.
static_assert(sizeof(Broker)<=4096);
} // namespace m7

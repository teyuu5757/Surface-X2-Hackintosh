// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-1.1.12, off after every start. The graphics part of the GPU (GX) switches itself off when it has had nothing to do for a while, between two pictures, and comes back with the next job: what Linux
// calls IFPC, and what a Mac's GPU does for nine tenths of the time at a light desktop. The GMU's firmware does all of it. It is asked to when it starts (feature 9 of its messages, with the time in
// ticks of 19.2 MHz), and as long as this driver does not ask for power (OOB, GpuTrial.h). The CP saves its registers by the lists in turnip/X285Lists.h. Read as specifications: Linux a6xx_gmu.c,
// a6xx_hfi.c and a8xx_gpu.c; the keep-alive vote in the interrupt is upstream's (onepluspad-2pro-macos, A830Irq.cpp, MIT).
//
// Linux has the lists for this chip and does not switch it on; why is not said. So it is switched on by hand only, and tried first (GpuTrial.h, offLook).
//
// THE DANGER. Who reads or writes a register of GX while it is off may stop the whole machine, and nothing here can help then. So every access goes through this gate, at the one place where registers are
// touched (GpuDriver.h, rd and wr). It lets one through only with a vote that the GMU has confirmed, and otherwise does not touch the hardware: a read gives ~0, and both are counted. One that was
// refused is a mistake in this driver, and ends the whole thing for this start.
//   A thread votes with the GMU's OOB request and waits until GX is on (GpuTrial.h, offHold).
//   The interrupt's handler cannot wait. It holds what is on with KEEPALIVE, and goes on only if the GMU's fence is open and GX is on (offAlive).
//   Three kinds of access need none. The write pointer and the registers for changing rings are behind the GMU's fence: a write that finds GX off is dropped, wakes it, and is given again
//   (NativeAdrenoRing::writeFenced). While rings are being changed the core has a keep-alive of its own, which is seen here. And what is not of GX is always on.
//
// debug.surface_gpu_off: 0, as ever; 100 to 20000, GX may go off after so many microseconds; 1, the rehearsal: everybody votes and the gate counts, but the GMU is told nothing, and GX stays on. An access
// that has no vote goes through then, and is only counted. Of what the real thing does it does this: the handler's KEEPALIVE with the look at the fence, and every second in a pause, sixteen times, the
// comparison of the registers, which has to find them as they were. What it does not show is the GMU's answer to a vote of a thread, for that one is held all the time here, as ever.
// 2, another way to the same end, which all of Linux's drivers for these GPUs have: the whole GPU is taken down and started anew (slumber). Linux does it 66 ms after the last job. Here coming back takes some
// 30 to 40 ms (inferred: 28 ms of them are the GMU's answer to its first vote, measured at a start), so it is for a dark display alone, when there has been no job for two seconds (GpuTrial.h, napLook).
#pragma once
#include <stdint.h>
#ifdef KERNEL
#include <libkern/libkern.h>
#else
#include <stdio.h>
#endif

namespace m7 {
struct OffGate {
    enum : uint32_t {Open,Guarded,Rehearsed};
    uint32_t on=Open, votes=0, moves=0;     // GUARDED: GX may be off at any moment; who holds it, confirmed; the core holds it while it changes rings
    uint32_t refused=0, refusedAt=0;        // accesses without a vote, and the last of them, with bit 31 for a write
    // What has come through while it is not OPEN, by why: a thread's vote, the interrupt's handler's, a write behind the fence, a look while rings are being changed, a register that is not of GX. Without
    // these "nobody was refused" says nothing: perhaps nobody came.
    enum Kind : uint32_t {Thread,Handler,Fence,Moving,Always,Kinds};
    uint32_t handlers=0, passed[Kinds]={};
    enum : uint32_t {WritePointer=0x807, SwitchFirst=0x8c0, SwitchLast=0x8c0+0x32-1, SwitchKeep=0x1f7e5};
    // In words, as everywhere here. GBIF's are of the part around it; from 0x14000 on come the power sequencer, the GMU and its memory.
    static constexpr bool graphics(unsigned reg) {return reg<0x14000 && !(reg>=0x3c00 && reg<=0x3c46);}
    static constexpr bool fenced(unsigned reg) {return reg==WritePointer || (reg>=SwitchFirst && reg<=SwitchLast);}
    static uint32_t read(const uint32_t &v) {return __atomic_load_n(&v,__ATOMIC_SEQ_CST);}
    static void store(uint32_t &v,uint32_t to) {__atomic_store_n(&v,to,__ATOMIC_SEQ_CST);}
    bool may(unsigned reg,bool write) {
        const uint32_t how=read(on);
        if (!how) return true;
        if (!graphics(reg)) return pass(Always);
        if (write && fenced(reg)) return pass(Fence);
        if (read(votes)) return pass(read(handlers) ? Handler:Thread);
        if (!write && reg==SwitchFirst && read(moves)) return pass(Moving);
        __atomic_add_fetch(&refused,1u,__ATOMIC_RELAXED);
        store(refusedAt,reg|(write ? 1u<<31:0));
        return how==Rehearsed;
    }
    bool pass(Kind kind) {__atomic_add_fetch(&passed[kind],1u,__ATOMIC_RELAXED);return true;}
    void wrote(unsigned reg,unsigned value) {if (reg==SwitchKeep) store(moves,value&1);}
    void vote(bool up) {if (up) __atomic_add_fetch(&votes,1u,__ATOMIC_SEQ_CST);else __atomic_sub_fetch(&votes,1u,__ATOMIC_SEQ_CST);}
    // Of the handler.
    void hand(bool up) {if (up) __atomic_add_fetch(&handlers,1u,__ATOMIC_SEQ_CST);vote(up);if (!up) __atomic_sub_fetch(&handlers,1u,__ATOMIC_SEQ_CST);}
};
// Whether it does anything. On 27.3-1.1.19 every state said that it was on, and the GPU went off five times a second instead of 220 times beside a film (measured): the firmware had been told at its first start,
// and only another start of it made it do so. So what it does is looked at, and not what it says. Of the time between the jobs in WINDOW it has to rest for all but HYST in each pause; where a pause is
// 500 microseconds on average that is two fifths at the least, however they are spread. Less than a fifth twice in a row is no effect. Nothing is said of a window with few jobs or short pauses.
struct OffEffect {
    enum Said : unsigned {Unknown,Works,None};
    static constexpr unsigned window=10000000, least=100, pause=500, rows=2;
    unsigned said=Unknown, nones=0, row=0, percent=0, each=0;      // PERCENT: for how much of the last ten seconds it was off, EACH: wakes a second in them
    unsigned from=0, busy=0, jobs=0, wakes=0;
    uint64_t rested=0;
    bool runs=false;
    // Since 27.3-1.1.22 PERCENT and EACH go on by themselves, also while it is held on. Until then they were of the last ten seconds without a break in which it was allowed to, and one such row may be long ago.
    // How long it was off is known when a job wakes it, so they end at a look that finds a new one, and without a job they become longer.
    unsigned liveFrom=0, liveSeen=0, liveWakes=0;
    uint64_t liveRested=0;
    bool lives=false;
    void live(unsigned now,unsigned jobsNow,unsigned wakesNow,uint64_t restedUs) {
        const unsigned wall=now-liveFrom;
        const bool came=jobsNow!=liveSeen;
        liveSeen=jobsNow;
        if (lives && (wall<window || !came)) return;
        if (lives) {
            const uint64_t part=(restedUs-liveRested)*100/wall;
            percent=part<100 ? unsigned(part):100;each=unsigned(uint64_t(wakesNow-liveWakes)*1000000/wall);
        }
        lives=true;liveFrom=now;liveWakes=wakesNow;liveRested=restedUs;
    }
    // COUNTS: whether it may go off at the moment. True when it has just been found to have none.
    bool look(bool counts,unsigned now,unsigned busyUs,unsigned jobsNow,unsigned wakesNow,uint64_t restedUs) {
        const unsigned wall=now-from;
        if (runs && counts && wall<window) return false;
        const bool whole=runs && counts;
        const unsigned worked=busyUs-busy,done=jobsNow-jobs,woke=wakesNow-wakes;
        const uint64_t off=restedUs-rested;
        runs=counts;from=now;busy=busyUs;jobs=jobsNow;wakes=wakesNow;rested=restedUs;
        if (!whole) return false;
        const unsigned idle=worked<wall ? wall-worked:0;
        if (done<least || idle/done<pause) return false;
        if (off*5>=idle) {said=Works;row=0;return false;}
        if (++row<rows) return false;
        said=None;row=0;++nones;
        percent=unsigned(off*100/wall);each=unsigned(uint64_t(woke)*1000000/wall);      // for the line in the journal
        return true;
    }
};
// The word on the disk while GX may go off (surface-gpuoff-<version>.txt): a mark, how many starts in a row before that one ended without a word while it was on, and how many crashes of the kernel the disk's
// driver had kept until then (LastWords.h).
//   ?  it is on     =  held on for now     +  in order     -  something was wrong, and this start goes on without it     x  it stays on with this version
// If a start ends without a word, the next one asks why. The kernel has crashed since, and a processor was at a register of a part that may be without power (Shared::gpuAt): that was this. It has crashed, and
// nobody was: it was something else, and counts for nothing. No crash was kept: somebody held the power button, the battery was empty, or the machine stood still without a word, which a dark register can do as
// well, and nothing tells these from each other. So that takes three starts in a row, for a fault of this would come again; one end in order between them, and it begins anew.
struct OffWord {
    enum Kind : unsigned {NoCrash,Crash,GpuCrash};          // LastWords::Head::kind
    static constexpr unsigned most=3, room=9;
    unsigned earlier=0, crashes=0;
    bool read=false, guilty=false, kept=false;              // KEPT: an earlier start has said so already
    void look(const char *word,unsigned crashesNow,unsigned kind) {
        if (read) return;
        read=true;
        crashes=crashesNow%1000;
        const char mark=word[0];
        const bool whole=mark && word[1]>='0' && word[1]<='9';
        const unsigned before=whole ? unsigned(word[1]-'0'):0;
        unsigned then=0;
        for (unsigned i=2;whole && i<5 && word[i]>='0' && word[i]<='9';i++) then=then*10+unsigned(word[i]-'0');
        kept=mark=='x';
        if (mark=='=' || kept) earlier=before;
        if (mark!='?') return;
        if (then==crashes) earlier=before<9 ? before+1:9;
        else if (kind==GpuCrash) guilty=true;
        else earlier=before;
    }
    bool barred() const {return kept || guilty || earlier>=most;}
    // LEAVES: the desktop has gone, or the service ends, and the machine will follow in order.
    char shuts(bool leaves) const {return leaves || !earlier ? '+':'=';}
    void print(char (&to)[room],char mark) const {
        const char text[]={mark,char('0'+(mark=='+' || mark=='-' ? 0:earlier)),char('0'+crashes/100),char('0'+crashes/10%10),char('0'+crashes%10)};
        for (unsigned i=0;i<room;i++) to[i]=i<sizeof(text) ? text[i]:0;
    }
};
// What has come of it, for the journal and debug.surface_gpu_offstate.
struct OffState {
    enum State : unsigned {Not,Trying,On,Ended,Rehearsal};  // TRYING until GX has been off and everything was there again; ENDED: not again in this start
    // NONOTE: no word on the disk, no trial; DIED: it has crashed the kernel, or three starts in a row ended without a word while it was on (OffWord); REFUSED, NOANSWER: the GMU's firmware; DIFFERS: registers were not as before; HUNG: the GPU
    // had to be started anew; NOVOTE: somebody came to a register without one; UNPROVEN: in a minute there was no pause in which the registers could be compared, and that is not taken for a good sign.
    // GONE: the GPU did not come back at all, and no program has one any more in this start.
    enum Why : unsigned {None,NoNote,Died,Refused,NoAnswer,Differs,Hung,NoVote,Unproven,Gone};
    static constexpr unsigned rehearse=1, slumber=2, least=100, most=20000;
    // debug.surface_gpu_off_nap: for how long nobody asks for a GPU that is coming on (turnip::naps).
    static constexpr unsigned napLeast=50, napMost=250;
    static constexpr bool napAllowed(int us) {return !us || (us>=int(napLeast) && us<=int(napMost));}
    static constexpr bool allowed(int us) {return !us || us==int(rehearse) || us==int(slumber) || (us>=int(least) && us<=int(most));}
    unsigned state=Not, why=None;
    unsigned us=0;                                  // what is in force, as in the switch
    unsigned looks=0, entries=0;                    // how often the service's thread looked; how often GX was off and had been on at the look before
    uint64_t seen=0, dark=0;                        // microseconds between looks, and of those with GX off at both ends
    unsigned holds=0, held=0, longest=0;            // votes of threads; of those that found it off; microseconds until it was on, at the most
    unsigned closed=0;                              // the interrupt's handler found GX off, or going
    unsigned unlike=0, unlikeAt=0, was=0, is=0;     // registers that were another after the first time, and the first of them, with its pipe above bit 16
    unsigned which[3]={};                           // all of them: a bit for each that is compared, in the order of offCompare()
    // In a rehearsal GX is never off, so what changes there changes by itself. OPEN: registers that are another and have not come back yet; OWN: those that did, whose bits say nothing from then on; LASTING: one
    // stays another, and behind a real rest nobody could tell that from a loss.
    unsigned open=0, own=0;
    bool lasting=false;
    unsigned compares=0, unequal=0, spoilt=0;       // comparisons, those that found a difference, and those that a job came into, which are in neither
    // When the GPU had to be started anew (HUNG): what US was, and the GMU's own words before anything was done: whether GX is on (0x1f7e8, its low bits 0) and what the GMU is at (0x1f7e9, 3 is the rest of
    // GX). With both a GPU that woke too late is told from one that did not wake.
    unsigned hungUs=0, hungPower=0, hungState=0;
    // Page faults of the GPU while GX may go off, and where the last one was; rounds of the service that found one, however many it was. 27.3-1.1.14 to 1.1.17 had them at 0x10140, in the read-only zeros
    // at the beginning: one half of the CP wrote time stamps to a record that it had never heard of (turnip/hardware/0011).
    unsigned faults=0, faultAt=0;
    unsigned steady=0;                              // how often it was left on because pictures were tight (GpuEase.h, Pictures::tight), and for how long in all
    uint64_t steadyUs=0;
    unsigned relit=0;                               // those that were the first after the display had been dark, as it is in a sleep of the machine
    // How long a job found the GPU waking: so many up to each of wakeTo, and the last beyond all. TALKED: of those of half a millisecond and more, before how many its firmware had been told
    // something since the last job's end, a row of the clock for the most part; LATERESTED: how long there had been no job before them, in all. RESTED: how long it was off, in microseconds: from the end of the last job to the next one, less the time after which it goes.
    static constexpr unsigned wakeSteps=8, wakeTo[wakeSteps-1]={150,200,250,300,500,1000,2000};
    unsigned wakeIn[wakeSteps]={}, talked=0;
    uint64_t rested=0, lateRested=0;
    // Where the time of a wake goes. PARTS, in microseconds, the quick ones and those of half a millisecond and more apart: until the GMU had left its rest of GX; from there until GX had power; from there until
    // the job's word was taken. And in SLOWGAP how long after the last slow one a slow one came, up to each of gapTo in milliseconds: what comes at a fixed distance has a cause that does. On 27.3-1.1.16 and
    // 1.1.17 one wake in a hundred took 1.0 to 1.83 ms and hardly any between 0.5 and 1, two or three a second beside a film, however long the GPU had been off.
    static constexpr unsigned slow=500, gapSteps=8, gapTo[gapSteps-1]={20,50,100,200,300,400,1000};
    uint64_t parts[2][3]={};
    unsigned slowGap[gapSteps]={}, slowAt=0;
    void woke(unsigned us,unsigned left,unsigned lit,unsigned now) {
        const auto add=[](auto &to,unsigned n) {__atomic_add_fetch(&to,n,__ATOMIC_RELAXED);};
        if (left>us) left=us;
        if (lit>us) lit=us;
        if (lit<left) lit=left;                     // both had happened when somebody looked first
        auto &p=parts[us>=slow];
        add(p[0],left);add(p[1],lit-left);add(p[2],us-lit);
        if (us<slow) return;
        if (slowAt) {
            unsigned n=0;
            while (n<gapSteps-1 && now-slowAt>=gapTo[n]*1000) ++n;
            add(slowGap[n],1);
        }
        slowAt=now ? now:1;
    }
    bool waiting=false;                             // for a pause, to begin or to end
    // 27.3-1.1.19. By itself, as long as nobody has written debug.surface_gpu_off: first a rehearsal, once the desktop has been there for a while, and only if that is clean it goes off in earnest. CLEAN: so many
    // comparisons without a difference behind the first, nobody without a vote, and somebody let through at each of the three gates, for otherwise it says nothing.
    enum Self : unsigned {Nothing,Waits,Rehearses,Clean,Unclean};
    static constexpr unsigned ownMost=4, doubtMost=20;      // so many registers may change by themselves; so many comparisons, each with work before it, one has to come back
    static constexpr unsigned usual=300, selfCompares=5, selfPictures=60, selfSettled=15000000;
    unsigned self=Nothing;
    OffEffect effect{};
    unsigned again=0;                               // starts of the GMU because it had no effect
    unsigned changes=0;                             // how often it was let go off again without a new start of the GMU
    // Starts of the GMU and the GPU, behind the first, that failed: how many, and of the last one what it was for (Trial::Revival), how far it came, and what was waited for: the stage and its part, the register
    // and what it read; then the step of the core and its code.
    struct {unsigned count=0,why=0,step=0,stage=0,sub=0,reg=0,raw=0,core=0,code=0;} bad;
    void failed(unsigned for_,unsigned step,unsigned stage,unsigned sub,unsigned reg,unsigned raw,unsigned core,unsigned code) {bad={bad.count+1,for_,step,stage,sub,reg,raw,core,code};}
    unsigned compared=0, tries=0;                   // ENTRIES at the last comparison; comparisons in a row that found a difference
    unsigned naps=0, napMs=0, napDown=0, napUp=0;   // the whole GPU: how often, how long in all, and microseconds for the way down and the way up, each at the most
    unsigned napWhy=0;                              // what went wrong: DrainState's reason, bit 8 once GX had been let go, from bit 12 on the recovery's last step, from bit 16 on that of the GMU's start
    bool wasDark=false;
    unsigned at=0;
    // Returns how long it is since the last look, a second at the most: between two looks the machine may have slept, and whatever the clock has done then is no time in which anything was tried.
    unsigned look(bool dark_,unsigned now) {
        const unsigned since=looks++ ? now-at:0,passed=since<1000000 ? since:1000000;
        seen+=passed;
        if (dark_ && wasDark) dark+=passed;
        entries+=dark_ && !wasDark;
        wasDark=dark_;at=now;
        return passed;
    }
};
// The same for everybody else: a copy from the service's last look, for the driver's own may go.
struct OffNote {
    static constexpr size_t room=960;
    static inline OffState last;
    static inline uint32_t refused, refusedAt, wakes, wakeSum, wakeMost, waits, passed[OffGate::Kinds];
    // WAITS: why what was asked for is not in force, in bits: the clock is not set yet, or has failed, or its rows are on trial, or the change of rings, or the interrupt; 32: no pause yet.
    template<class W> static void say(const OffState &s,const OffGate &g,const W &w,unsigned why) {
        last=s;waits=why|(s.waiting ? 32u:0u);
        for (unsigned i=0;i<OffGate::Kinds;i++) passed[i]=OffGate::read(g.passed[i]);
        refused=OffGate::read(g.refused);refusedAt=OffGate::read(g.refusedAt);
        wakes=w.count;wakeSum=w.sum;wakeMost=w.most;
    }
    // The same for the journal, whose lines are short (diagnostics/Journal.h): on average, by OffState::parts.
    static int printWakes(char *text,size_t size) {
        const OffState &s=last;
        unsigned quick=0,slow=0;
        for (unsigned i=0;i<OffState::wakeSteps;i++) (i && OffState::wakeTo[i-1]>=OffState::slow ? slow:quick)+=s.wakeIn[i];
        const auto mean=[&](unsigned which,unsigned part) {const unsigned n=which ? slow:quick;return n ? unsigned(s.parts[which][part]/n):0u;};
        return snprintf(text,size,"quickus=%u,%u,%u slowus=%u,%u,%u slowgap=%u,%u,%u,%u,%u,%u,%u,%u steady=%u steadyms=%u",mean(0,0),mean(0,1),mean(0,2),mean(1,0),mean(1,1),mean(1,2),
            s.slowGap[0],s.slowGap[1],s.slowGap[2],s.slowGap[3],s.slowGap[4],s.slowGap[5],s.slowGap[6],s.slowGap[7],s.steady,unsigned(s.steadyUs/1000));
    }
    static int printStarts(char *text,size_t size) {
        const auto &b=last.bad;
        return snprintf(text,size,"self=%u effect=%u offpercent=%u offs=%u noeffect=%u again=%u changes=%u failed=%u failwhy=%u failstep=%u failstage=%u failsub=%u failreg=%x failraw=%x failcore=%u failcode=%x gone=%u",last.self,last.effect.said,last.effect.percent,last.effect.each,last.effect.nones,last.again,last.changes,b.count,b.why,b.step,b.stage,b.sub,b.reg,b.raw,
            b.core,b.code,unsigned(last.why==OffState::Gone));
    }
    static int print(char (&text)[room]) {
        const OffState &s=last;
        return snprintf(text,room,"v=1 state=%u why=%u us=%u looks=%u entries=%u seenms=%u offms=%u holds=%u held=%u longest=%u closed=%u refused=%u refusedat=%x unlike=%u unlikeat=%x was=%x is=%x wakes=%u wakeus=%u "
            "wakemost=%u naps=%u napms=%u napdown=%u napup=%u napwhy=%x "
            "passed=%u,%u,%u,%u,%u compares=%u unequal=%u waits=%x which=%x,%x,%x spoilt=%u restms=%u wakein=%u,%u,%u,%u,%u,%u,%u,%u talked=%u relit=%u lateus=%u hungus=%u hungpower=%x hungstate=%x faults=%u faultat=%x",s.state,s.why,s.us,s.looks,s.entries,unsigned(s.seen/1000),unsigned(s.dark/1000),s.holds,s.held,s.longest,s.closed,refused,refusedAt,s.unlike,s.unlikeAt,s.was,s.is,wakes,wakeSum,wakeMost,s.naps,s.napMs,s.napDown,s.napUp,s.napWhy,
            passed[0],passed[1],passed[2],passed[3],passed[4],s.compares,s.unequal,waits,s.which[0],s.which[1],s.which[2],s.spoilt,
            unsigned(s.rested/1000),s.wakeIn[0],s.wakeIn[1],s.wakeIn[2],s.wakeIn[3],s.wakeIn[4],s.wakeIn[5],s.wakeIn[6],s.wakeIn[7],s.talked,s.relit,unsigned(s.lateRested),s.hungUs,s.hungPower,s.hungState,s.faults,s.faultAt);
    }
};
} // namespace m7

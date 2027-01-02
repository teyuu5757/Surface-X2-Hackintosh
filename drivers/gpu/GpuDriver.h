// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 26C60, Surface 2076. The GPU's worker, independent of display matching and
// the SAM polling loop. A journal that keeps every line gates each step; since
// rc29 it may still be in memory when the GPU starts.
#pragma once
#include <IOKit/IOBufferMemoryDescriptor.h>
#include "GpuImages.h"
#include "GpuTrial.h"
#include "GpuScale.h"
#include "GpuNote.h"
#include "GpuLadder.h"
#include "FarMemory.h"
#include "RingTrial.h"
#include "LineTrial.h"
#include "../../diagnostics/Beat.h"
#include "../../platform/Aoss.h"
#include "../../platform/DataNote.h"
#include "../../platform/Platform.h"
#include "../../platform/SecureCall.h"
#include "../../platform/Shared.h"
#include "../../platform/Timeline.h"
#include "ScanStore.h"
#include "../display/DisplayStats.h"

// The kernel's part for the interrupt controller (ArmCpu.cpp): takes a line of the GIC, once, and calls HANDLER on the boot processor. READBACK: bit 0
// group 1, 1 enabled, 2 edge. It has nothing to give a line back.
extern "C" IOReturn armcpu_spi_attach(uint32_t line,bool edge,void (*handler)(void *),void *context,uint32_t *readback,uint64_t *router);

namespace m7 {
// debug.surface_gpu_interrupt (SurfaceGPU.cpp): what was asked for, and how it is: -1 not to be had, 0 by looking, 1 by the interrupt, 2 it is being
// listened to first.
inline unsigned lineWish=1;
inline int lineNow=-1;
// debug.surface_gpu_most: the highest row of the clock that may be used, 1 to 9 (310 410 572 760 820 915 1070 1185 1350 MHz). To find out what a row costs and is
// worth; 9, which is no limit, unless root writes something else. What the temperature and the ladder allow still counts.
inline unsigned mostWish=9;
// debug.surface_gpu_ease (GpuEase.h): in the balanced mode the highest clock only while something needs it. 50 to 150, how many percent of their time the pictures may take; 0: the rule of GpuScale.h alone. On since 27.3-1.1.12.
inline unsigned easeWish=100;
// debug.surface_gpu_off (GpuOff.h): the GPU may switch itself off when it has had nothing to do for so many microseconds, 100 to 20000; 1: the rehearsal, in which it stays on; 2: while the display is dark it
// is taken down as a whole; 0: it never does.
inline unsigned offWished=OffState::usual;
inline unsigned offHand=0;              // somebody has written it
inline unsigned offZero=0;              // somebody has written 0, and the driver has not seen it yet (GpuTrial.h, offReopen)
inline int offSteadyWished=1;           // debug.surface_gpu_off_steady
inline unsigned offNapWished=150;       // debug.surface_gpu_off_nap
inline int offDarkWished=1;             // debug.surface_gpu_off_dark
struct Wired {
    IOBufferMemoryDescriptor *md=nullptr;
    uint8_t *data=nullptr;
    bool prepared=false;
    bool allocate(unsigned size) {
        md=IOBufferMemoryDescriptor::withOptions(
            static_cast<IOOptionBits>(kIOMemoryKernelUserShared)|kIODirectionInOut,size,page);
        if (!md || md->getLength()!=size) return false;
        prepared=md->prepare(kIODirectionInOut)==kIOReturnSuccess;
        if (!prepared) return false;
        data=static_cast<uint8_t *>(md->getBytesNoCopy());
        return data && !(reinterpret_cast<uintptr_t>(data)&4095);
    }
    void *ptr(unsigned off) {return data+off;}
    uint64_t phys(unsigned off) {
        IOByteCount length=0;
        auto addr=md->getPhysicalSegment(off,&length,kIOMemoryMapperNone);
        return length>=page ? uint64_t(addr):0;
    }
    bool release() {
        if (prepared && md->complete(kIODirectionInOut)!=kIOReturnSuccess) return false;
        OSSafeReleaseNULL(md);
        data=nullptr; prepared=false;
        return true;
    }
};

// rc29. The GPU now starts while the SAM's UART, Bluetooth and touch take their
// clocks: its own vote is in the same page, and has to be another word.
static_assert(surface6::ClockVotes::offset[0]!=0x38 && surface6::ClockVotes::offset[1]!=0x38 &&
              surface6::ClockVotes::offset[2]!=0x38 && surface6::ClockVotes::words==3);
struct Device {
    surface6::Window regs, iommu, gate, vote, cc, db, heat, heatRom;
    sam::Journal journal{};
    unsigned facts=0,session=0,scm=0,first=0,step=0;
    unsigned scmStatus=0,available=0,fuses=0;
    bool display=false;
    CursorLayer *layer=nullptr;
    Broker *broker=nullptr;
    Broker *liveBroker() {return broker;}
    unsigned began=0;           // rc30: when the GPU's service started, in milliseconds of uptime
    void *owner=nullptr;        // 27.3-0.0.16: the IOService whose worker this is (SurfaceGPU.cpp)
    // rc29. The display's own scanout, looked at once the display is lit; a try that fails is repeated after a second, four times.
    unsigned attached=0,tries=0,tryAt=0;
    FirstLight light={};
    // Of the worker thread. Its deepest calls are the synchronous journal writes.
    StackGauge gauge{};
    // 27.3-1.1.10: the clock by need (GpuEase.h). CALLS, LIFTS: how often the highest row was asked for, by pictures and work, and by a program's job after a rest; RAISED, LOWERED: how often the row for
    // the pictures changed; LOWMS: how long they had less than the highest; VOTE: microseconds for the last change of the clock, and at the most. Then how much of a refresh each picture took of the GPU,
    // under 25, 40, 55, 70, 85, 100 and 120 percent and more, and how long before the panel's next step it ended, in eighths of a refresh: at the highest row, at a lower one, and both while
    // programs have the GPU work, too.
    // Not inlined: it would be on the stack of everything that the service's thread calls.
    __attribute__((noinline)) void pictured(const Pictures &p) {
        journal.line("M7 turnip need wish=%u why=%u row=%u base=%u beat=%u hold=%u calls=%u lifts=%u raised=%u lowered=%u streams=%u lowms=%u vote=%u votemost=%u\n",
            __atomic_load_n(&easeWish,__ATOMIC_RELAXED),ease.why,governor.level,ease.on ? ease.base:0,p.beat,ease.hold/1000,ease.calls,ease.lifts,ease.raised,ease.lowered,ease.streams,
            unsigned(ease.low/1000),voteUs,voteMost);
        for (unsigned k=0;k<Pictures::Kinds;k++) {
            const auto &n=p.in[k],&e=p.ends[k];
            journal.line("M7 turnip pictures kind=%u took=%u,%u,%u,%u,%u,%u,%u,%u ends=%u,%u,%u,%u,%u,%u,%u,%u\n",k,n[0],n[1],n[2],n[3],n[4],n[5],n[6],n[7],e[0],e[1],e[2],e[3],e[4],e[5],e[6],e[7]);
        }
    }
    // rc26: the tick, the pointer from the move to the panel, and once the
    // timing of the panel. The display's thread goes on meanwhile, so what was
    // counted later is read first, and the decoder allows for the rest.
    __attribute__((noinline)) void paced(PointerPace &p) {
        auto *a=cursor();
        const auto &c=p.clock;
        const unsigned slow=Broker::read(p.slow),longest=Broker::read(p.ageMost),age=Broker::read(p.ageUs),aged=Broker::read(p.aged);
        journal.line("M7 pace locked=%u rebased=%u period=%u total=%u start=%u motions=%u gap2=%u gap6=%u gap12=%u gap20=%u gap50=%u alone=%u joined=%u aged=%u ageus=%u agemost=%u slow=%u early=%u earlyline=%u taken=%u takenline=%u ticklate=%u tickmost=%u turnlate=%u turnmost=%u\n",
            Broker::read(c.locked),c.rebased,c.period,c.total,c.start,a ? CursorLayer::read(a->motions):0u,
            a ? CursorLayer::read(a->gaps[0]):0u,a ? CursorLayer::read(a->gaps[1]):0u,a ? CursorLayer::read(a->gaps[2]):0u,
            a ? CursorLayer::read(a->gaps[3]):0u,a ? CursorLayer::read(a->gaps[4]):0u,
            Broker::read(p.alone),Broker::read(p.joined),aged,age,longest,slow,
            Broker::read(p.early),Broker::read(p.earlyLine),Broker::read(p.taken),Broker::read(p.takenLine),
            Broker::read(p.tickLate),Broker::read(p.tickMost),Broker::read(p.turnLate),Broker::read(p.turnMost));
        if (p.told || !p.intf[1]) return;
        p.told=1;
        const unsigned *n=p.intf;
        journal.line("M7 timing cfg=%u hsync=%u vperiod=%u vpulse=%u vstart=%u vend=%u avstart=%u avend=%u hctl=%u ahctl=%u cfg2=%u dhctl=%u format=%u fetch=%u\n",
            n[0],n[1],n[2],n[3],n[4],n[5],n[6],n[7],n[8],n[9],n[10],n[11],n[12],n[13]);
    }
    __attribute__((noinline)) void stalled(Stalls &s) {
        const unsigned count=Broker::read(s.count),end=count ? count-1:0;
        if (end-s.told>Stalls::capacity-8) s.told=end-(Stalls::capacity-8);
        for (;s.told!=end;++s.told) {
            const auto &e=s.entry[s.told%Stalls::capacity];
            journal.line("M7 stall n=%u at=%u kind=%u who=%u us=%u submits=%u\n",
                s.told,Broker::read(e.at),Broker::read(e.kind)&15,Broker::read(e.kind)>>4,Broker::read(e.us),Broker::read(e.submits));
        }
    }
    // 27.3-0.0.3. The rows of the frequency table that this start may use
    // (GpuLadder.h), and the note of them on the volume. GUARDED: the note can be
    // read and written, and the adaptive clock is on.
    static_assert(Ladder::base==Governor::safe && Ladder::rows==Governor::rows && Votes::mostLevels==Ladder::rows &&
                  Votes::startLevel==Ladder::base);
    static constexpr const char *note="surface-clock-" SURFACE_VERSION ".txt";
    // The version before, and whether its rows were proven by the GPU's work, as since 27.3-0.0.23 (GpuLadder.h).
    static constexpr const char *before="surface-clock-27.3-0.1.7.txt";
    static constexpr bool loadedBefore=true;
    enum : unsigned { Began, Climbed, Rested, Hung, NoVote, NoAnswer, Unproven };
    Governor governor{};
    Ease ease{};
    Ladder ladder{};
    bool guarded=false,seated=false;    // SEATED: WindowServer is the GPU's client
    const unsigned *acd=nullptr,*acdAcks=nullptr,*levels=nullptr;   // of the trial that runs
    unsigned counted=0;
    // 27.3-0.0.4: on the battery at most 915 MHz, 760 MHz when it is nearly empty,
    // and a row less for each step of the budget. Off since 27.3-0.0.5 (platform/Shared.h).
    surface6::PowerLimit power{};
    static unsigned powered(const surface6::PowerLimit &p) {
        if (p.mode==p.Mains) return Governor::rows;
        const unsigned most=p.mode==p.Low ? 4:6;
        return most-p.steps/2>Governor::safe ? most-p.steps/2:Governor::safe;
    }
    unsigned top() const {
        const unsigned most=guarded ? ladder.most():Governor::trusted,may=powered(power),asked=__atomic_load_n(&mostWish,__ATOMIC_RELAXED);
        const unsigned least=most<may ? most:may,mode=Governor::most(governor.mode);
        return least<asked ? least<mode ? least:mode:asked<mode ? asked:mode;
    }
    __attribute__((noinline)) int save(const Ladder &to,unsigned why) {
        char word[surface6::DataNote::size+1];
        to.print(word);
        const int err=surface6::DataNote::write(note,word);
        journal.line("M7 ladder why=%u adaptive=%u proven=%u trying=%u ceiling=%u level=%u error=%u at=%u\n",why,unsigned(to.adaptive),
            to.proven,to.trying,to.ceiling,governor.level,unsigned(err),surface6::uptimeMs());
        journal.flush();
        return err;
    }
    // In its turn with the sound and the NPU, whose messages go into the same box (27.3-0.9.54).
    static surface6::Shared *others() {return __atomic_load_n(&surface6::shared,__ATOMIC_ACQUIRE);}
    static unsigned tellAlways(surface6::Aoss &aoss,const char *text) {
        static unsigned own;
        auto *const all=others();
        return aoss.send(text,all ? all->always:own);
    }
    // Before the GPU starts. The note says that the adaptive clock is being
    // tried before the always-on processor or the GPU's firmware hears of it; a start
    // without a volume for the note does without, as until 27.3-0.0.2.
    __attribute__((noinline)) bool prepareClock() {
        unsigned waited=0;
        for (;!surface6::DataVolume::mounted(true) && waited<200;waited++) IOSleep(100);
        char word[surface6::DataNote::size+1];
        const int err=surface6::DataNote::read(note,word);
        bool use=ladder.begin(err==ENOENT ? nullptr:err ? "":word);
        if (err==ENOENT && !surface6::DataNote::read(before,word) && ladder.inherit(word,loadedBefore)) use=true;
        if (save(ladder,Began)) use=false;
        unsigned why=0;
        surface6::Aoss aoss;
        const unsigned begin=ticks();
        if (use) {
            why=tellAlways(aoss,"{class: gpu, res: acd, val: 1}");
            if (why) {use=false;ladder.plain();save(ladder,NoAnswer);}
        }
        journal.line("M7 acd use=%u why=%u reached=%u steps=%u waited=%u read=%u us=%u turns=%u\n",unsigned(use),why,
            unsigned(aoss.reached)&15,aoss.steps,waited*100,unsigned(err),ticks()-begin,unsigned(others()!=nullptr));
        journal.flush();
        return guarded=use;
    }
    // Whether rings may be switched in this start, and the note of it (RingTrial.h). Like the clock's: without a volume for the note, no trial.
    static constexpr const char *ringNote="surface-rings-" SURFACE_VERSION ".txt";
    RingTrial rings{};
    unsigned ringsFrom=0;
    __attribute__((noinline)) int saveRings(unsigned why) {
        char word[surface6::DataNote::size+1];
        rings.print(word);
        const int err=surface6::DataNote::write(ringNote,word);
        journal.line("M7 rings why=%u state=%u ends=%u switches=%u error=%u at=%u\n",why,unsigned(rings.state),rings.ends,turnip::switched(),
            unsigned(err),surface6::uptimeMs());
        journal.flush();
        return err;
    }
    __attribute__((noinline)) bool prepareRings() {
        char word[surface6::DataNote::size+1];
        const int err=surface6::DataNote::read(ringNote,word);
        const bool use=rings.begin(err==ENOENT ? nullptr:err ? "":word);
        if (!saveRings(Began)) return use;
        rings.state='-';                                // nothing would tell the next start of this one
        return false;
    }
    // The start has ended, at STEP with STATUS; ALONE: its checks have left one ring. A failure before the CP was started, or before all of
    // this (STEP is Idle then), has other causes, and the next start tries again.
    void judgeRings(unsigned status,unsigned step,bool alone) {
        if (status && step<turnip::Engine) {if (rings.rest()) saveRings(Rested);}
        else if (status || alone) {if (rings.failed()) saveRings(Unproven);}
        else if (rings.started()) saveRings(Climbed);
    }
    // The GPU's interrupt (LineTrial.h): GIC_SPI 300 in glymur.dtsi, 332 in the published DSDT of a Surface Pro 12th edition, and the live table is compared before the GPU is started
    // (GpuBoot.h). The distributor's place is that of its MADT (kernel/surface_adt.py). To switch a line off takes one word there, ICENABLER.
    static constexpr const char *lineNote="surface-gpuline-" SURFACE_VERSION ".txt";
    static constexpr uint64_t distributor=0x17000000;
    static constexpr unsigned lineId=332, lineWord=4*(lineId/32), lineBit=1u<<(lineId%32);
    surface6::Window gic;
    LineTrial line{};
    unsigned lineCode=0, lineRead=0;
    bool lineServed=false, lineTaken=false;
    // The kernel takes a line once and keeps it, with the core's one handler: after a recovery (GpuTrial.h, turnipRevive) it is only let through again.
    bool lineOn(void (*handler)(void *),void *context) {
        if (lineTaken) {
            gic.set(0x100+lineWord,lineBit);
            __asm__ volatile("dsb sy" ::: "memory");
            return (gic.get(0x100+lineWord)&lineBit)!=0;
        }
        if (!gic.open(distributor,page,true)) {lineCode=1;return false;}
        const unsigned lines=((gic.get(4)&31)+1)*32;
        if (lines<=lineId) {lineCode=2;return false;}
        uint64_t router=0;
        lineCode=unsigned(armcpu_spi_attach(lineId,false,handler,context,&lineRead,&router));
        // It must be on (1) and a level (2). The group (0) always reads 0 here, for this machine has a secure world, and to everybody else the group is
        // none of their business (Arm IHI 0069, GICD_IGROUPR); a line of the secure world's would not read as on either. 27.3-0.4.0 asked for the group
        // as well, which only a virtual machine shows, and gave the line up (measured: a002).
        if (!lineCode && (lineRead&6)!=2) {lineOff();lineCode=3;}
        return lineTaken=!lineCode;
    }
    // From any context.
    void lineOff() {
        if (!gic.data) return;
        gic.set(0x180+lineWord,lineBit);
        __asm__ volatile("dsb sy" ::: "memory");
    }
    __attribute__((noinline)) int saveLine(unsigned why) {
        char word[surface6::DataNote::size+1]={};
        line.note.print(word);
        const int err=surface6::DataNote::write(lineNote,word);
        recordLine(why,err);
        return err;
    }
    void recordLine(unsigned why,int err) {
        const auto h=turnip::heard();
        journal.line("M7 line why=%u state=%u ends=%u phase=%u heed=%u fault=%u code=%x read=%x calls=%u told=%u moves=%u empty=%u lost=%u error=%u at=%u\n",why,
                     unsigned(line.note.state),line.note.ends,line.phase,h.heed,h.fault,lineCode,lineRead,h.calls,h.ends,h.moves,h.empty,h.lost,
                     unsigned(err),surface6::uptimeMs());
        for (unsigned i=0;i<2;i++) {
            const auto &l=h.late[i];
            journal.line("M7 late how=%u count=%u mean=%u most=%u in=%u,%u,%u,%u,%u,%u,%u\n",i+1,l.count,l.count ? l.sum/l.count:0,l.most,
                         l.in[0],l.in[1],l.in[2],l.in[3],l.in[4],l.in[5],l.in[6]);
        }
        journal.flush();
    }
    // Before the line is touched. False: not in this start.
    bool prepareLine() {
        unsigned wanted=1;
        if (PE_parse_boot_argn("surface-gpuline",&wanted,sizeof(wanted)) && !wanted) return false;
        char word[surface6::DataNote::size+1]={};
        const int err=surface6::DataNote::read(lineNote,word);
        const bool use=line.begin(err==ENOENT ? nullptr:err ? "":word);
        if (!saveLine(Began)) return use;
        line.note.state='-';                            // nothing would tell the next start of this one
        return false;
    }
    // From the service's loop, as watchRings. SERVED: WindowServer has the GPU open.
    void watchLine(bool served,unsigned jobs) {
        const auto h=turnip::heard();
        const LineTrial::Seen seen={served,!rings.trying(),__atomic_load_n(&lineWish,__ATOMIC_ACQUIRE)!=0,h.heed==turnip::Rely,h.fault,h.ends,jobs,
                                    surface6::uptimeMs()};
        // At a shutdown, and back from one that did not come.
        if (lineServed && !served && line.note.rest()) saveLine(Rested);
        else if (!lineServed && served && line.phase!=LineTrial::Waits && line.phase!=LineTrial::Over && line.note.resume()) saveLine(Climbed);
        lineServed=served;
        bool bad=false;
        switch (line.look(seen)) {
            case LineTrial::Listen:
                if (h.heed!=turnip::Rely && !prepareLine()) {line.phase=LineTrial::Over;break;}
                bad=turnip::heed(turnip::Listen)!=0;
                break;
            case LineTrial::Rely:
                recordLine(Climbed,0);                  // how late the looks were
                bad=turnip::heed(turnip::Rely)!=0;
                if (!bad && line.note.started()) saveLine(Climbed);
                break;
            case LineTrial::GiveUp: bad=true;break;
            case LineTrial::Nothing: if (line.proven(seen)) saveLine(Climbed);break;
        }
        if (bad) {
            (void)turnip::heed(turnip::HeedNot);
            line.phase=LineTrial::Over;
            if (line.note.failed()) saveLine(Unproven);
        }
        const auto now=turnip::heard().heed;
        __atomic_store_n(&lineNow,line.phase==LineTrial::Over ? -1:now==turnip::Rely ? 1:line.phase==LineTrial::Relies ? 0:2,__ATOMIC_RELEASE);
    }
    void watchRings(bool served,unsigned now) {
        if (seated && !served && rings.rest()) saveRings(Rested);
        else if (!seated && served && rings.resume()) {if (saveRings(Climbed)) rings.state='.';ringsFrom=now;}
        else if (served && rings.trying() && rings.used((now-ringsFrom)/1000,turnip::switched())) saveRings(Climbed);
    }
    // What the GPU's firmware said to it, once the GPU runs.
    __attribute__((noinline)) void answered() {
        if (!acd) return;
        journal.line("M7 adaptive state=%u acks=%u levels=%u\n",*acd,*acdAcks,*levels);
        journal.flush();
        if (guarded && *acd!=AcdOn) {
            guarded=false;ladder.plain();save(ladder,NoAnswer);
            surface6::Aoss aoss;
            (void)tellAlways(aoss,"{class: gpu, res: acd, val: 0}");
        }
        ladder.limit(*levels);
    }
    // Called by the service's worker, never with the lease held.
    void climb(Broker &b,unsigned ms,unsigned busy) {
        auto *d=b.trace.data;
        const unsigned done=Broker::read(d->stats.v[Stats::Completed]),count=done-counted;
        counted=done;
        if (!guarded || !seated || !ladder.used(governor.level,ms,busy,count)) return;
        const Ladder next=ladder.next();
        if (save(next,Climbed)) ladder.busyMs=0;
        else ladder=next;
    }
    // The GPU runs, and now the display is lit: look at the display's hardware and
    // let it show frames by itself. Until then they go through the GPU's copy to
    // the console. Without the lease: the look takes some frames of the panel, and
    // a submission waits 16 ms for the lease at most. It reads and maps, and
    // changes nothing that a frame uses until ENABLED is set, as its last step.
    __attribute__((noinline)) void attach(Broker &b) {
        auto &d=b.dpu;
        if (attached || !d.prepare || b.dark() || Broker::read(d.lost) || Broker::read(b.suspended)) return;
        const unsigned begin=ticks();
        // Five times a second apart, then every ten seconds: until 27.3-0.9.15 not at all, and the CPU copied every picture until the next start.
        if (tries && begin-tryAt<(tries<5 ? 1000000u:10000000u)) return;
        d.prepare(d.board,session);
        ++tries;tryAt=ticks();
        attached=Broker::read(d.enabled);
        if (attached) surface6::milestone("SurfaceAtScanout");
        if (tries>5 && !attached && tries%30) return;
        if (relit) journal.line("M7 again n=%u found=%x strange=%x mended=%u flush=%x base=%x fetch=%x state=%x restored=%u\n",relit,d.found,d.strange,d.mended,
            d.gave[0],d.gave[1],d.gave[2],d.gave[3],Broker::read(d.restored));
        journal.line("M7 attach try=%u route=%u reason=%u same=%u us=%u at=%u unsettled=%u\n",tries,attached,Broker::read(d.fail),
            unsigned(attached && d.base==b.slots),tryAt-begin,surface6::uptimeMs(),light.held*20);
        journal.flush();
    }
    // The GPU may also end before there is a volume: its record waits for one, two minutes at most.
    void finish() {
        for (unsigned i=0;journal.early && journal.used && i<480;i++) {
            IOSleep(250);
            journal.flush();
        }
        journal.leave();
    }
    // The hottest of the GPU's sensors, in tenths of a degree (GpuScale.h).
    int temperature() {return Heat::hottest(heat,heatRom,Heat::first,Heat::last);}
    unsigned tuned=0,tunedBusy=0,tuneFailed=0;
    bool lower=false;               // the row is lower than it may be (GpuEase.h)
    unsigned lifted=0;              // turnip::lifts() at the last look
    unsigned voteUs=0,voteMost=0;   // how long the GPU's firmware took to answer for a row, the last time and at the most
    unsigned felt=0;                // the last temperature in tenths of a degree, and one more; 0: not known. For turnipNote(), and the Device begins as zeros
    // A window of WALL us is over, and the GPU has worked BUSY us in all. The row it should be at, or 0 at the first call.
    unsigned weigh(Broker &b,const Pictures &p,unsigned busy,unsigned now,unsigned wall,const Ease::Seen &s) {
        auto &v=b.trace.data->stats.v;
        if (!tuned) {
            // The address is that of the chip's sibling (GpuScale.h) and has
            // not been read on the Surface before rc22. If the machine does
            // not survive it, the journal ends with the first of two lines.
            journal.line("M7 heat step=1 version=0 control=0 now=0 us=%u\n",now-first);
            journal.flush();
            const bool open=heat.open(Heat::tm,page) && heatRom.open(Heat::srot,page);
            const int t=temperature();
            journal.line("M7 heat step=2 version=%u control=%u now=%u us=%u\n",open ? heatRom.get(Heat::version):0u,
                         open ? heatRom.get(Heat::control):0u,unsigned(t<0 ? 0:t),ticks()-first);
            journal.flush();
            tuned=now ? now:1;tunedBusy=busy;
            v[Stats::Level]=governor.level;
            return 0;
        }
        const int t=temperature();
        felt=t==Heat::none ? 0:unsigned(t<0 ? 0:t)+1;
        if (t==Heat::none) ++v[Stats::HeatBad];
        else {
            v[Stats::Heat]=unsigned(t<0 ? 0:t);
            if (v[Stats::MostHeat]<v[Stats::Heat]) v[Stats::MostHeat]=v[Stats::Heat];
        }
        v[Stats::LevelMs+governor.level-1]+=wall/1000;
        const unsigned worked=int(busy-tunedBusy)>0 ? busy-tunedBusy:0;
        climb(b,wall/1000,worked/1000);
        static constexpr unsigned khz[Governor::rows+1]={0,Votes::points[0].khz,Votes::points[1].khz,Votes::points[2].khz,
            Votes::points[3].khz,Votes::points[4].khz,Votes::points[5].khz,
            Votes::points[6].khz,Votes::points[7].khz,Votes::points[8].khz};
        power.look(__atomic_load_n(&surface6::shared,__ATOMIC_ACQUIRE));
        // The old rule goes on beside it, and has what the temperature allows.
        const unsigned ruled=governor.next(worked,wall,now,t,top(),khz,s.rouse && !s.wish,s.lift),most=governor.cap<top() ? governor.cap:top(),want=ease.look(s,p,most,ruled,governor.level,khz);
        lower=want<most;
        tuned=now ? now:1;tunedBusy=busy;
        return want;
    }
    void voted(unsigned *v,unsigned code,unsigned want) {
        if (code) {
            ++v[Stats::VoteFails];tuneFailed=1;
            if (guarded && want>Governor::safe) {ladder.lock(want);save(ladder,NoVote);}
            return;
        }
        ++v[Stats::Votes];
        v[Stats::Level]=governor.level=want;
    }
    // 27.3-0.0.22. The core says how long the GPU has worked (turnip::load). The messages to the GPU's firmware are this thread's alone.
    // Not inlined: what it needs would be on the stack of the service's whole round, beside the journal.
    template<class T> __attribute__((noinline)) void turnipTune(T &t) {
        auto *b=broker;
        if (!b || !b->trace.data) return;
        const unsigned now=ticks(),wall=now-tuned;
        const auto load=turnip::load();
        // debug.surface_mode, asked for at every look: it counts from the window that is running.
        static_assert(unsigned(surface6::Shared::Balanced)==Governor::Balanced && unsigned(surface6::Shared::Saver)==Governor::Saver &&
            unsigned(surface6::Shared::Performance)==Governor::Performance);
        const unsigned mode=surface6::Shared::mode(__atomic_load_n(&surface6::shared,__ATOMIC_ACQUIRE));
        governor.set(mode);
        // The clock by need, GpuEase.h: in the balanced mode only, and not while a row is being proven, which takes work at that row.
        auto &p=t.pictures;
        const auto *const pace=b->trace.data->pointer.pace;
        const unsigned refresh=pace ? pace->clock.ns()/1000:0,worked=int(load.busyUs-tunedBusy)>0 ? load.busyUs-tunedBusy:0;
        Ease::Seen s{mode!=Governor::Balanced || ladder.trying ? 0:__atomic_load_n(&easeWish,__ATOMIC_ACQUIRE),refresh<16700 ? refresh:16700,now,wall,worked,false,false,false,false};
        const bool goes=tuned && !tuneFailed,woken=turnip::lifted();
        // Who has woken this thread: a program's job after a rest, which is counted, or the display's thread for a picture.
        const unsigned programs=turnip::lifts(),most=governor.cap<top() ? governor.cap:top();
        s.over=!tuned || wall>=Governor::window;
        s.rouse=!s.over && goes && (s.wish ? ease.rouses(worked,wall,governor.level<most):governor.roused(worked,top()));
        const unsigned called=woken ? turnip::sinceLift():0;
        s.lift=woken && goes && (s.wish ? programs!=lifted && governor.level<most:governor.lifts(top()));
        lifted=programs;
        s.alarm=__atomic_exchange_n(&p.alarm,0u,__ATOMIC_ACQ_REL) && goes && s.wish;
        if (!s.over && !s.rouse && !s.lift && !s.alarm) return;
        if (!tuned) {
            governor={};governor.set(mode);ease.clear();lower=false;voteUs=voteMost=0;tuneFailed=counted=0;seated=false;power={};
            ringsFrom=now;
            answered();
        }
        Broker::store(b->trace.data->stats.v[Stats::Completed],load.jobs);
        watchRings(load.served,now);
        watchLine(load.served,load.jobs);
        // WindowServer goes first at a shutdown, while there is a volume for the note.
        if (guarded && seated && !load.served && ladder.rest()) save(ladder,Rested);
        // One that has come back: the mark first, then the row.
        if (guarded && !seated && load.served && ladder.open() && save(ladder,Climbed)) ladder.trying=0;
        seated=load.served;
        const unsigned want=weigh(*b,p,load.busyUs,now,wall,s);
        if (want && want!=governor.level && !tuneFailed) {
            const unsigned begin=ticks(),code=t.otherVote(want);
            voteUs=ticks()-begin;
            if (s.lift && !code) PictureNote::lift(called,turnip::sinceLift());
            if (voteMost<voteUs) voteMost=voteUs;
            voted(b->trace.data->stats.v,code,want);
        }
        const bool less=s.wish && lower && !tuneFailed,shared=turnip::alone()<1500000;
        p.told(governor.level,Votes::points[governor.level-1].khz,turnip::load().busyUs,s.beat,less ? shared ? Pictures::LowShared:Pictures::Low:shared ? Pictures::FullShared:Pictures::Full,
            ease.longest(),ease.seldom(s.beat));
        PictureNote::say(ease,p,governor.level,Broker::read(b->trace.data->stats.v[Stats::Votes]),voteUs,voteMost);
    }
    // What everybody may read (GpuNote.h), at each round of the service.
    void turnipNote() {
        if (tuned) GpuNote::say(Votes::points[governor.level-1].khz/1000,top() ? Votes::points[top()-1].khz/1000:0,turnip::load().busyUs,int(felt)-1);
    }
    // The route ends; LOST: because the GPU or its firmware did not go on. A row that was still being tried is not used again then. One that has worked
    // before is not blamed: 27.3-0.0.12 locked 1350 MHz for what a shader had done.
    template<class T> void turnipCool(T &t,bool lost) {
        GpuNote::say(0,0,0,-1);
        if (guarded && lost && ladder.trying && governor.level==ladder.trying) {ladder.lock(governor.level);save(ladder,Hung);}
        else if (guarded && !lost && ladder.rest()) save(ladder,Rested);
        // If it was lost while rings were being tried, the note stays as it is, and the next start counts that.
        if (!lost && rings.rest()) saveRings(Rested);
        if (!lost && line.note.rest()) saveLine(Rested);
        if (tuned && !lost && !tuneFailed && governor.level!=Governor::safe && !t.otherVote(Governor::safe)) governor.level=Governor::safe;
    }
    // After a recovery the GPU runs at the row that every start begins with (Votes::start). One that was still being tried is not used again: it may
    // be what the GPU stood still for.
    void turnipAnew() {
        if (guarded && ladder.trying && governor.level==ladder.trying) {
            ladder.lock(governor.level);save(ladder,Hung);
            seated=false;                   // turnipTune() opens the row below
        }
        governor.level=Governor::safe;tuneFailed=0;
        if (broker && broker->trace.data) broker->trace.data->stats.v[Stats::Level]=governor.level;
    }
    // debug.surface_gpu_off, GpuOff.h: what was asked for. NOW: what is in force. It begins only when nothing else is being tried with the GPU, for a start that ends then would be laid at the other's door.
    static bool offBySelf() {return !__atomic_load_n(&offHand,__ATOMIC_RELAXED);}
    static bool offAnew() {return __atomic_exchange_n(&offZero,0u,__ATOMIC_ACQ_REL);}
    unsigned offLines=0;                    // of offUnlike()
    void offReopened(const OffState &s) {
        offLines=0;
        journal.line("M7 turnip off begins anew by hand: it had ended with why=%u self=%u refused=%u, and is rehearsed again at=%u\n",s.why,s.self,OffGate::read(guard.refused),surface6::uptimeMs());
        journal.flush();
    }
    void offOwn(unsigned at,unsigned bits,unsigned kept) {
        journal.line("M7 turnip off changes by itself: %u:%x bits=%x of %x, it came back while the GPU was on all the time at=%u\n",at>>16,at&0xffff,bits,kept,surface6::uptimeMs());
    }
    void offJudged(const OffState &s) {
        journal.line("M7 turnip off rehearsal %s: compares=%u unequal=%u open=%u own=%u refused=%u at=%x gates=%u,%u,%u at=%u\n",s.self==OffState::Clean ? "clean":"not clean, it stays on",s.compares,s.unequal,s.open,s.own,
            OffGate::read(guard.refused),OffGate::read(guard.refusedAt),OffGate::read(guard.passed[0]),OffGate::read(guard.passed[1]),OffGate::read(guard.passed[2]),surface6::uptimeMs());
        journal.flush();
    }
    static bool offDarks() {return __atomic_load_n(&offDarkWished,__ATOMIC_RELAXED);}
    static unsigned offNap() {return __atomic_load_n(&offNapWished,__ATOMIC_RELAXED);}
    static bool offSteadies() {return __atomic_load_n(&offSteadyWished,__ATOMIC_RELAXED);}
    unsigned offWish(unsigned now) const {
        unsigned wish=__atomic_load_n(&offWished,__ATOMIC_ACQUIRE);
        // Each wake costs a quarter of a millisecond, and who has chosen the performance mode does not want to pay it.
        if (wish>=OffState::least && surface6::Shared::mode(__atomic_load_n(&surface6::shared,__ATOMIC_ACQUIRE))==surface6::Shared::Performance) wish=0;
        return now || !offWaits() ? wish:now;
    }
    // As OffNote::say has it. On the first start of a version the interrupt is on trial for some four minutes (LineTrial.h).
    unsigned offWaits() const {return unsigned(!tuned)|unsigned(tuneFailed!=0)<<1|unsigned(ladder.trying!=0)<<2|unsigned(rings.trying())<<3|unsigned(line.note.trying())<<4;}
    static constexpr const char *offFile="surface-gpuoff-" SURFACE_VERSION ".txt";
    // MARK: '?' before it begins, '+' when it is held on for now, '.' when the desktop or the service goes, '-' when something was wrong; the word itself is OffWord's. 0, or OffState::Why: then it must not begin,
    // for as long as this version is there, unless somebody removes the file.
    OffWord offWord{};
    char offMark=0;                         // the mark of what has been written in this start
    __attribute__((noinline)) unsigned offNote(char mark,unsigned us) {
        if (mark=='.' && offMark!='?' && offMark!='=') return OffState::None;       // there is nothing to take back
        char word[surface6::DataNote::size+1]={};
        unsigned why=OffState::None;
        int err=0;
        if (mark=='?') {
            if (!offWord.read) {
                // The crashes that the disk's driver has kept, and of what kind the last one was (SurfaceNVMe.cpp). Without such a disk it is always none.
                const auto *const s=__atomic_load_n(&surface6::shared,__ATOMIC_ACQUIRE);
                const unsigned last=s ? surface6::Shared::read(s->crashes):0;
                if (surface6::DataNote::read(offFile,word)) word[0]=0;
                offWord.look(word,last>>8,last&255);
                journal.line("M7 turnip off last word=%.8s crashes=%u kind=%u earlier=%u guilty=%u kept=%u: %s\n",word[0] ? word:"none",last>>8,last&255,offWord.earlier,unsigned(offWord.guilty),unsigned(offWord.kept),
                    offWord.guilty ? "the GPU's rest has crashed the kernel, it stays on":offWord.barred() ? "it stays on with this version":offWord.earlier ? "the last start ended without a word, nobody knows why":"nothing against it");
            }
            if (offWord.barred()) why=OffState::Died;
        }
        if (!why || !offWord.kept) {
            offWord.kept|=why!=0;
            const char first=why ? 'x':mark=='?' || mark=='-' ? mark:offWord.shuts(mark=='.');
            offWord.print(word,first);
            if ((err=surface6::DataNote::write(offFile,word))) {if (!why) why=OffState::NoNote;}
            else offMark=first;
        }
        journal.line("M7 turnip off note=%c us=%u why=%u error=%u earlier=%u at=%u\n",mark,us,why,unsigned(err),offWord.earlier,surface6::uptimeMs());
        journal.flush();
        return why;
    }
    void offFacts(unsigned when,const unsigned (&is)[10],unsigned us) {
        journal.line("M7 turnip off facts when=%u us=%u switch=%x state=%x fence=%x,%x keep=%x,%x power=%x gmu=%x cx=%x,%x at=%u\n",when,us,is[0],is[1],is[2],is[3],is[4],is[5],is[6],is[7],is[8],is[9],surface6::uptimeMs());
        journal.flush();
    }
    void offNight(const OffState &s,bool back,unsigned keep,unsigned late) {
        journal.line("M7 turnip off in the dark: the whole GPU did not %s, napwhy=%x naps=%u keep=%x late=%x us=%u at=%u\n",back ? "go down in order, not again in this start":"come back",s.napWhy,s.naps,keep,late,s.us,surface6::uptimeMs());
        journal.flush();
    }
    void offIdle(const OffState &s,bool again) {
        journal.line("M7 turnip off NO EFFECT: it was off for %u%% of ten seconds, %u times a second; %s (%u of 3) at=%u\n",s.effect.percent,s.effect.each,again ? "the GMU is started again":"nothing more is tried",s.again,
            surface6::uptimeMs());
        journal.flush();
    }
    // Every register that was not as before, with its pipe, what it was and what it is. Not for ever: the first lines tell it all.
    template<class T> __attribute__((noinline)) void offUnlike(const T &t) {
        char text[200];
        int n=0;
        unsigned in=0;
        for (unsigned i=0;i<t.offCount && i<t.offMost && offLines<60;i++) {
            if (t.offDiffers(i)) {n+=snprintf(text+n,sizeof(text)-size_t(n)," %u:%x %x>%x",t.offAt[i]>>16,t.offAt[i]&0xffff,t.offKept[i],t.offIs[i]);++in;}
            if (!in || (in<6 && i+1<t.offCount)) continue;
            journal.line("M7 turnip off unlike number=%u state=%u:%s\n",t.off.compares,t.off.state,text);
            ++offLines;n=0;in=0;
        }
    }
    // Into the journal when it changes, and every minute while it is on; for debug.surface_gpu_offstate at every look.
    unsigned offSaid=0, offSaidAt=0;
    __attribute__((noinline)) void offSay(const OffState &s) {
        OffNote::say(s,guard,turnip::wakes(),__atomic_load_n(&offWished,__ATOMIC_ACQUIRE) && !s.us && s.state!=OffState::Ended ? offWaits():0);
        // The desktop leaves first at a shutdown, while there is a volume for the word; at the GPU's own end there may be none any more.
        if (!seated) (void)offNote('.',s.us);
        else if (s.us>=OffState::slumber && offMark=='+') (void)offNote('?',s.us);
        const unsigned at=surface6::uptimeMs(),what=s.state<<24|s.why<<16|s.us;
        if (what==offSaid && (!s.us || at-offSaidAt<(later() ? 600000u:60000u))) return;
        offSaid=what;offSaidAt=at;
        char text[OffNote::room];
        OffNote::print(text);
        journal.line("M7 turnip off %s at=%u\n",text,at);
        OffNote::printWakes(text,sizeof text);
        journal.line("M7 turnip wakes %s at=%u\n",text,at);
        OffNote::printStarts(text,sizeof text);
        journal.line("M7 turnip starts %s at=%u\n",text,at);
    }
    // rc29: the display may start after the GPU.
    CursorLayer *cursor() {
        if (!layer && broker) layer=__atomic_load_n(&broker->layer,__ATOMIC_ACQUIRE);
        return layer;
    }
    static void pauseLayer() {IOSleep(2);}
    static unsigned level() {
        uint64_t el;
        __asm__ volatile("mrs %0, CurrentEL":"=r"(el));
        return unsigned(el>>2);
    }
    // Of the clock on the wall.
    static uint64_t seconds() {
        clock_sec_t s;
        clock_usec_t us;
        clock_get_calendar_microtime(&s,&us);
        return s;
    }
    static unsigned ticks() {
        uint64_t t,ns;
        clock_get_uptime(&t);
        absolutetime_to_nanoseconds(t,&ns);
        return unsigned(ns/1000);
    }
    // 27.3-0.10.23. IODelay() puts the thread to sleep here, however short the wait (drivers/storage/DiskLanes.h). The core asked the SMMU once more after
    // "a microsecond", with the lock of the GPU's address space held: each piece of memory that was given back kept everybody from making a new one for 50.
    static void delay(unsigned us) {
        if (us>50) {IODelay(us);return;}
        for (const uint64_t from=surface6::uptimeUs();surface6::uptimeUs()-from<us;) __asm__ volatile("yield");
    }
    static void clean(void *ptr,unsigned bytes) {
        for (uintptr_t i=uintptr_t(ptr)&~63ull;i<uintptr_t(ptr)+bytes;i+=64)
            __asm__ volatile("dc civac, %0"::"r"(i):"memory");
        __asm__ volatile("dsb sy":::"memory");
    }
    static void invalidate(void *ptr,unsigned bytes) {
        __asm__ volatile("dsb sy":::"memory");
        for (uintptr_t i=uintptr_t(ptr)&~63ull;i<uintptr_t(ptr)+bytes;i+=64)
            __asm__ volatile("dc ivac, %0"::"r"(i):"memory");
        __asm__ volatile("dsb sy":::"memory");
    }
    bool readVotes(Votes &v) {
        if (!db.open(0x81c60000,0x20000)) return false;
        return v.make(const_cast<const uint8_t *>(db.data),0x20000);
    }
    bool open() {
        return gate.open(0x171000,page,true) && vote.open(0x162000,page,true) &&
            cc.open(0x3d90000,0x10000,true) && iommu.open(0x3da0000,0x40000,true) &&
            regs.open(0x3d00000,0x90000,true);
    }
    void close() {
        heat.close(); heatRom.close();
        regs.close(); iommu.close(); cc.close(); vote.close(); gate.close(); db.close();
    }
    unsigned clk(unsigned reg) {
        if (reg>=0x200000) return vote.get(reg-0x200000);
        if (reg>=0x100000) return gate.get(reg-0x100000);
        return cc.get(reg);
    }
    void clk(unsigned reg,unsigned v) {
        if (reg>=0x200000) vote.set(reg-0x200000,v);
        else if (reg>=0x100000) gate.set(reg-0x100000,v);
        else cc.set(reg,v);
    }
    // The one place where a register of the GPU is touched, and so the one place for the gate (GpuOff.h).
    OffGate guard;
    // While somebody is at a register of a part that may be without power, for the kernel's last words (Shared::gpuAt): a processor that gets no answer stays there.
    struct Touch {
        unsigned *at=nullptr;
        Touch(const OffGate &g,unsigned dw,bool write) {
            if (OffGate::read(g.on)!=OffGate::Guarded || !OffGate::graphics(dw) || (write && OffGate::fenced(dw))) return;
            if (auto *const s=__atomic_load_n(&surface6::shared,__ATOMIC_ACQUIRE)) __atomic_add_fetch(at=&s->gpuAt,1u,__ATOMIC_SEQ_CST);
        }
        ~Touch() {if (at) __atomic_sub_fetch(at,1u,__ATOMIC_SEQ_CST);}
    };
    unsigned rd(unsigned dw) {
        if (!guard.may(dw,false)) return ~0u;
        if (dw>=0x9e000/4 && dw<0xa0000/4) return cc.get(dw*4-0x90000);
        const Touch here(guard,dw,false);
        return dw<0x90000/4 ? regs.get(dw*4):~0u;
    }
    void wr(unsigned dw,unsigned v) {
        if (!guard.may(dw,true)) return;
        if (dw<0x90000/4) {
            const Touch here(guard,dw,true);
            regs.set(dw*4,v);
        }
        guard.wrote(dw,v);
    }
    unsigned mmu(unsigned off) {return iommu.get(off);}
    void mmu(unsigned off,unsigned val) {iommu.set(off,val);}
    uint64_t mmuFar(unsigned off) {
        if (!iommu.data || off>0x40000-8 || (off&4095)!=0x60) return ~uint64_t(0);
        return *reinterpret_cast<volatile uint64_t *>(iommu.data+off);
    }
    // 27.3-0.0.16, for the core (GpuTrial.h, turnipRun). One store of 64 bits: a page of the GPU's context leaves the TLB.
    void mmuWide(unsigned off,uint64_t value) {
        if (!iommu.data || off>0x40000-8 || (off&4095)!=0x620) return;
        *reinterpret_cast<volatile uint64_t *>(iommu.data+off)=value;
    }
    void *service() {return owner;}
    static uint64_t memoryBytes() {return max_mem;}
    // The display's driver is stopped, or the system goes down: then the core ends before the GPU's power may go, and does not come back in this start.
    // The display's power says "suspended" in sleep, too, but there the GPU keeps its power (suspend-to-idle) and has to be there afterwards. On
    // 27.3-0.9.40 this thread looked in the few milliseconds between that word and the processors' stop, and the desktop woke without a GPU.
    bool ends() {return light.ends(broker->dark(),Broker::read(broker->suspended) && IOPMRootDomainGetWillShutdown());}
    bool leaving() {
        if (!broker || Broker::read(broker->terminating)) return true;
        return ends();
    }
    static void pause(unsigned ms) {IOSleep(ms);}
    static void restDark(unsigned ms) {IOSleep(ms);}        // with the GMU in reset and GX without power
    bool later() const {return journal.turn;}
    // 27.3-0.0.21: the display is lit and shows pictures by itself. It gives that up when it goes dark, or when a flip fails
    // (resetDisplay); lit again, its hardware is looked at anew, as at the first light. Not without an end where it keeps failing.
    // LOST: how often in a row without the display having been dark in between; that is somebody's wish, every time that the machine sleeps.
    unsigned relit=0,unlitAt=0,lostInRow=0;
    bool lit(Broker &b) {
        // Not at once: somebody else of the display's may still be in the middle of something that he began before it was given up.
        if (b.dark()) lostInRow=0;
        if (!attached || lostInRow>=20 || !b.unused() || b.dark() || Broker::read(b.dpu.lost) || ticks()-tryAt<1000000) unlitAt=0;
        else if (!unlitAt) unlitAt=ticks()|1;
        else if (ticks()-unlitAt>=100000) {attached=false;tries=0;++relit;++lostInRow;unlitAt=0;}
        attach(b);
        return Broker::read(b.dpu.enabled)==2 && b.dpu.base;
    }
    template<class T> void recordShow(const T &t) {
        journal.line("M7 turnip show open=%u code=%x base=%x at=%u\n",t.showing,t.showCode,broker->dpu.base,surface6::uptimeMs());
        journal.flush();
    }
    // A step of the start, on the disk before the step touches anything; with step Running, what the core says of itself; and
    // the end of each. A reset leaves the last step begun as the journal's last line.
    static bool together() {return sam::Beat::together(surface6::uptimeMs());}
    // The display is dark, and the clock's rows are not on trial.
    bool resting() const {return broker && broker->dark() && !ladder.trying;}
    // While the GPU goes down and comes back for a dark display nothing of it is written (GpuTrial.h, nap): what was wrong is said afterwards, by offFail() and the recovery.
    bool mute=false;
    void silent(bool on) {mute=on;}
    template<class T> bool recordTurnip(const T &t,unsigned step,uint64_t value) {
        if (mute) return true;
        const auto &r=t.other;
        turnipHeard();
        // On the screen too, for a photograph of a start that does not come back: a step before it begins, and how it ended.
        static const char *const names[]={"","tables","microcode","registers","rings","ring 0","engine","init","normal mode","register list",
            "switching","clock","core","running","stopped","check","discard"};
        if (step==turnip::Idle) journal.show(r.status ? "Surface GPU: failed in step %u, %x\n":"Surface GPU: started\n",r.step,r.status);
        else if (step==turnip::Checks) journal.show("Surface GPU: %u %s %u\n",step,names[step],unsigned(value));
        else if (step!=turnip::Running && step<sizeof(names)/sizeof(names[0])) journal.show("Surface GPU: %u %s\n",step,names[step]);
        // The end of a recovery that failed can find the graphics part without power, and then a look at it would end the machine.
        // And where it may go off by itself, this line is not worth waking it for.
        const bool on=!OffGate::read(guard.on) && !(rd(0x1f7e8)&3);
        const auto seen=[&](unsigned word) {return on ? rd(word):~0u;};
        journal.line("M7 turnip step=%u value=%llx at=%u route=%u now=%u status=%x detail=%x read=%x tables=%u streams=%u bits=%u mismatch=%x "
            "ttbr0=%llx list=%u pairs=%u triplets=%u clock=%llx phase=%u mode=%x rptr=%u wptr=%u busy=%x fault=%x early=%u late=%u unset=%u first=%x got=%x sync=%x\n",
            step,static_cast<unsigned long long>(value),surface6::uptimeMs(),t.route,r.step,r.status,r.detail,r.value,r.tablesStep,
            r.streams,r.outputBits,r.mismatch,static_cast<unsigned long long>(r.ttbr0),r.listBytes,r.pairs,r.triplets,
            static_cast<unsigned long long>(r.gpuClock),t.phase,seen(0xf400),seen(0x806),seen(0x807),seen(0x12),seen(0x8b5),
            t.unset[0],t.unset[1],t.unset[2],t.unsetAt,t.unsetRead,unsigned(journal.hardError));
        // 27.3-0.0.18: what the checks found (turnip/RingChecks.h), each before the next one begins; and at the end what they led to.
        for (;checksSaid<r.checked;checksSaid++) {
            const auto &c=r.checks[checksSaid];
            journal.line("M7 turnip check=%u status=%x fill=%x low=%x copy=%x wrong=%u\n",c.which,c.status,c.fill,c.low,c.copy,c.wrong);
        }
        // 27.3-0.0.19: every register of the list that a switch of rings left with another value.
        for (;lostSaid<r.lost && lostSaid<sizeof(r.losses)/sizeof(r.losses[0]);lostSaid++) {
            const auto &l=r.losses[lostSaid];
            journal.line("M7 turnip lost at=%x from=%x to=%x\n",l.at,l.from,l.to);
        }
        if (step==turnip::Idle) {
            if (!r.status) surface6::milestone("SurfaceAtGPUReady");
            journal.line("M7 turnip left list=%u blind=%u differs=%u lost=%u alone=%u loses=%u lock=%x,%x,%x,%x privilege=%u level=%x kept=%x,%x,%x\n",
                r.listBytes,r.blind,r.differs,r.lost,r.alone,r.loses,r.lock[0],r.lock[1],r.lock[2],r.lock[3],unsigned(t.privilege()),r.level,
                r.kept[0],r.kept[1],r.kept[2]);
            if (t.route==3) judgeRings(r.status,r.step,r.alone);
            unsigned wrong=0;
            for (unsigned i=0;i<r.checked;i++) wrong+=!r.checks[i].good();
            journal.show(r.alone ? "Surface GPU: %u of %u checks right, one ring\n":"Surface GPU: %u of %u checks right\n",r.checked-wrong,r.checked);
        }
        if (step==turnip::Running && turnip::running()) {
            static char text[2048];
            size_t n=turnip::describe(text,sizeof(text)-1);
            if (n>sizeof(text)-1) n=sizeof(text)-1;
            text[n]=0;
            journal.line("M7 turnip rounds=%llu faults=%u pending=%u\n",static_cast<unsigned long long>(value),t.otherFaults,turnip::pending());
            if (line.phase!=LineTrial::Waits) recordLine(0,0);
            // 27.3-0.0.20: the desktop's frames, each copied to the screen by the CPU, and the waits for the GPU before that.
            const auto &d=surface6::displayStats;
            using S=surface6::DisplayStats;
            journal.line("M7 turnip desk frames=%u mean=%u peak=%u slow=%u compressed=%u waits=%u wait=%u waitpeak=%u late=%u empty=%u\n",
                S::read(d.frames),d.mean(),S::read(d.peak),S::read(d.slow),S::read(d.compressed),S::read(d.waits),d.meanWait(),
                S::read(d.waitPeak),S::read(d.late),S::read(d.empty));
            // 27.3-1.1.4: pictures of another size than the panel's. None, no line.
            if (S::read(d.centred) || S::read(d.scaled) || S::read(d.refused))
                journal.line("M7 turnip other centred=%u scaled=%u refused=%u size=%x format=%x told=%x\n",S::read(d.centred),S::read(d.scaled),S::read(d.refused),S::read(d.size),S::read(d.format),S::read(d.told));
            // 27.3-0.0.21: and those the GPU copies. TAKEN: handed to it; SHOWN: on the panel; COPY: from asking to the end of the
            // copy, with what was still being drawn; HELD: the display's thread waited for the panel; LOST: the CPU has copied since.
            if (auto *b=broker) if (b->trace.data) {
                const auto &v=b->trace.data->stats.v;
                const unsigned taken=Broker::read(v[Stats::Queued]),shown=b->p.confirmed;
                journal.line("M7 turnip flip open=%u taken=%u shown=%u copy=%u swap=%u held=%u heldmost=%u deferred=%u fallback=%u unqueued=%u moves=%u off=%u again=%u lost=%u error=%u\n",
                    t.showing,taken,shown,shown ? b->trace.data->view.busyUs/shown:0,taken ? Broker::read(v[Stats::SwapUs])/taken:0,
                    Broker::read(v[Stats::QueueUs]),Broker::read(v[Stats::QueueMost]),Broker::read(v[Stats::Deferred]),
                    b->p.fallback,S::read(d.unqueued),Broker::read(b->dpu.moves),Broker::read(b->dpu.fail),relit,t.showLost,b->p.error);
                // 27.3-0.0.22: the clock, with the milliseconds at each row; and frames that took more than 50 ms from the swap to the
                // end of their copy, with who had the GPU when that was noticed.
                journal.line("M7 turnip clock level=%u most=%u trying=%u proven=%u heat=%u hottest=%u votes=%u fails=%u busy=%u ms=%u,%u,%u,%u,%u,%u,%u,%u,%u proof=%u full=%u gate=%x lifts=%u mode=%u\n",
                    governor.level,top(),ladder.trying,ladder.proven,Broker::read(v[Stats::Heat]),Broker::read(v[Stats::MostHeat]),
                    Broker::read(v[Stats::Votes]),Broker::read(v[Stats::VoteFails]),tunedBusy/1000,
                    v[Stats::LevelMs],v[Stats::LevelMs+1],v[Stats::LevelMs+2],v[Stats::LevelMs+3],v[Stats::LevelMs+4],
                    v[Stats::LevelMs+5],v[Stats::LevelMs+6],v[Stats::LevelMs+7],v[Stats::LevelMs+8],ladder.busyMs,ladder.fullMs,t.gated,turnip::lifts(),governor.mode);
                pictured(t.pictures);
                const unsigned all=__atomic_load_n(&t.longCount,__ATOMIC_ACQUIRE);
                for (unsigned i=longTold+T::longKept<all ? all-T::longKept:longTold;i!=all;i++) {
                    const auto &l=t.longs[i%T::longKept];
                    journal.line("M7 turnip long n=%u at=%u us=%u %s\n",i+1,l.at,l.us,l.who);
                }
                longTold=all;
                if (b->trace.data->stalls) stalled(*b->trace.data->stalls);
                if (b->trace.data->pointer.pace) paced(*b->trace.data->pointer.pace);
            }
            // Line by line: the journal drops a line of 768 characters or more.
            for (size_t at=0;at<n;) {
                size_t end=at;
                while (end<n && text[end]!='\n' && end-at<600) end++;
                journal.line("M7 turnip core %.*s\n",int(end-at),text+at);
                at=end<n && text[end]=='\n' ? end+1:end;
            }
        }
        journal.flush();
        return journal.kept();
    }
    template<class T> bool recordRevival(const T &t) {
        const auto &r=t.revival;
        const auto &c=r.report;
        turnipHeard();
        if (const auto &f=r.trouble;f.by) journal.line("M7 revive failed by=%u ring=%u reg=%x value=%x us=%u gx=%x gmu=%x offus=%u\n",f.by,f.ring,f.reg,f.value,f.us,t.off.hungPower,t.off.hungState,t.off.hungUs);
        journal.line("M7 revive n=%u why=%u step=%u us=%u at=%u powered=%u busy=%x rptr=%u wptr=%u fault=%x irq=%x late=%x votes=%x reset=%x rail=%x asleep=%x awake=%x "
            "sub=%u skipped=%u again=%u core=%u status=%x detail=%x read=%x\n",t.revivals,r.why,r.step,r.us,surface6::uptimeMs(),r.powered,r.busy,r.read,r.written,
            r.fault,r.irq,r.late,r.votes,r.reset,r.rail,r.asleep,r.awake,t.sub,r.given.skipped,r.given.again,c.step,c.status,c.detail,c.value);
        // Into the system's log as well: this one may be full, or the disk may not take it, and behind the last one of them there is no desktop any more.
        if (r.step!=r.Done) {
            char text[200];
            snprintf(text,sizeof(text),"start failed: try %u of %u, why=%u step=%u stage=%u sub=%u reg=%x raw=%x core=%u code=%x at=%u",r.tries,T::starts,r.why,r.step,t.stage,t.sub,t.reg,t.raw,c.step,c.status,surface6::uptimeMs());
            journal.line("M7 revive %s\n",text);
            IOLog("Surface GPU: %s\n",text);
        }
        journal.flush();
        return journal.kept();
    }
    // The system cache and the SMMU's prefetch, as root asks (FarMemory.h). The cache's tables are the platform's: found with the first wish.
    FarMemory<Device> far_;
    surface6::PlatformClient keeper;
    bool cache(surface6::CacheAsk::What what,unsigned number,surface6::CacheAsk &a) {
        if (!keeper.find(0)) return false;
        return what==surface6::CacheAsk::Look ? keeper.lookCache(number,a):keeper.changeCache(what,number,a);
    }
    // What is about to be touched, on the disk before it is: a machine that restarts leaves this line as its last. flush() waits for the volume and for the
    // drive's cache (Journal::hard, run()). False when that did not happen: the journal is full, still in memory only, or the disk did not take it.
    bool next(const char *what,unsigned number) {
        journal.line("M7 far next %s (%x)\n",what,number);
        journal.flush();
        return onDisk();
    }
    bool onDisk() const {return journal.hard && !journal.early && journal.kept() && journal.offset<journal.limit && !journal.hardError;}
    // From the service thread in each of its rounds. BANK: the GPU's context bank in its SMMU.
    void turnipFar(unsigned bank,bool revived=false) {
        if (revived) far_.revived();
        const unsigned cache=__atomic_load_n(&cacheWish,__ATOMIC_ACQUIRE),ahead=__atomic_load_n(&prefetchWish,__ATOMIC_ACQUIRE),
            look=__atomic_load_n(&farLook,__ATOMIC_ACQUIRE);
        if (cache==far_.triedCache && ahead==far_.triedPrefetch && look==far_.lookedFor) return;
        if (turnip::pending()) return;
        // By itself at the start: not before the journal can say what is done. What root looks at does not wait, and hears why it cannot be.
        if (!far_.begun && look==far_.lookedFor && !onDisk()) return;
        far_.bank=bank;
        if (!far_.serve(*this,cache,ahead,look)) return;
        __atomic_store_n(&cacheNow,far_.cache(),__ATOMIC_RELEASE);
        __atomic_store_n(&prefetchNow,far_.prefetch(),__ATOMIC_RELEASE);
        // Only what serve() has read: nothing is touched for this line.
        const auto &f=far_;
        const bool read=f.step && !f.stepWhy;
        snprintf(farText,sizeof(farText),"step=%u of %u: %s = %x state=%x why=%u read=%x cache=%d why=%u numbered=%u prefetch=%d why=%u actlr=%x was=%x",f.step,f.count,
            read ? f.steps[f.step-1].name:"nothing",read ? f.value[f.step-1]:0,read ? f.state[f.step-1]:0,f.stepWhy,f.seen,f.cache(),f.why,unsigned(f.numbered),f.prefetch(),f.mmuWhy,
            f.actlr,f.actlrBefore);
        journal.line("M7 far %s\n",farText);
        journal.flush();
    }
    // The core speaks from any thread, and the journal is the worker's: a line waits here for the worker, and one that comes
    // before the worker took it is counted only.
    char heard[100]={};
    unsigned hearing=0, unheard=0, checksSaid=0, lostSaid=0, longTold=0;
    void turnipLine(const char *text) {
        unsigned none=0;
        if (!__atomic_compare_exchange_n(&hearing,&none,1u,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) {
            __atomic_add_fetch(&unheard,1u,__ATOMIC_RELAXED);
            return;
        }
        strlcpy(heard,text,sizeof(heard));
        __atomic_store_n(&hearing,2u,__ATOMIC_RELEASE);
    }
    void turnipHeard() {
        if (__atomic_load_n(&hearing,__ATOMIC_ACQUIRE)!=2) return;
        journal.line("M7 turnip says %s (%u more unrecorded)\n",heard,__atomic_exchange_n(&unheard,0u,__ATOMIC_RELAXED));
        journal.flush();
        __atomic_store_n(&hearing,0u,__ATOMIC_RELEASE);
    }
    // Ask the platform for the documented GPU_INIT_REGS service. No writes
    // to fuse registers, trusted memory or security policy on error.
    bool initPlatform() {
        // In its turn with the other drivers that ask the secure world (27.3-0.3.2).
        static unsigned alone;
        auto call=[](uint64_t fn,uint64_t arg,uint64_t &value) {
            auto *const shared=__atomic_load_n(&surface6::shared,__ATOMIC_ACQUIRE);
            const auto r=surface6::SecureCall::make(shared ? shared->secure:alone,
                [](uint64_t f,uint32_t kinds,uint64_t a,uint64_t b,uint64_t c,uint64_t d,uint64_t session) {
                register uint64_t a0 __asm__("x0")=f;
                register uint64_t a1 __asm__("x1")=kinds;
                register uint64_t a2 __asm__("x2")=a;
                register uint64_t a3 __asm__("x3")=b;
                register uint64_t a4 __asm__("x4")=c;
                register uint64_t a5 __asm__("x5")=d;
                register uint64_t a6 __asm__("x6")=session;
                register uint64_t a7 __asm__("x7")=0;
                __asm__ volatile("smc #0" : "+r"(a0),"+r"(a1),"+r"(a2),"+r"(a3),
                    "+r"(a4),"+r"(a5),"+r"(a6),"+r"(a7) : :
                    "x8","x9","x10","x11","x12","x13","x14","x15","x16","x17","cc","memory");
                return surface6::SecureCall::Answer{int64_t(a0),a1,a2,a3,a6};
            },[](unsigned ms) {IOSleep(ms);},uint32_t(fn),1,arg,0,0,0);
            value=r.x1;
            return uint64_t(r.x0);
        };
        uint64_t result=0;
        scmStatus=unsigned(call(0xc2000601,0x02002801,result));
        available=result==1;
        if (scmStatus || !available) {
            scm=1;
            // Require confirmed platform initialization on Surface 2076.
            return false;
        }
        scm=2;
        scmStatus=unsigned(call(0x42002801,9,result)); // ALWAYS_EN, TSENSE_EN
        if (scmStatus) return false;
        scm=3;
        return true;
    }
    bool trap(unsigned stage,unsigned bank,const FaultRecord &f) {
        journal.line("M7 trap stage=%u bank=%u fsr=%x syn=%x valid=%u far_hi=%x far_lo=%x sid=%x attrs=%x\n",
            stage,bank,f.raw,f.syndrome,f.valid,f.hi,f.lo,f.sid,f.attrs);
        journal.flush();
        return journal.kept();
    }
    template<class T> bool recordDrain(const T &t,unsigned event) {
        const auto &d=t.drain;
        journal.line("M7 drain stage=%u event=%u path=%u why=%u us=%u sqe0=%x sqe1=%x idle=%x client=%x arbiter=%x clear=%x counter=%x gx_off=%x rpmh=%x ao_busy=%x stable=%u reset=%x mismatch=%x routes=%x sync=%x banks=%x undo=%x req=%u initialack=%u redrive=%u beforedrop=%u afterack=%u heldus=%u gxreq=%x gxinit=%x gxack=%x gxclear=%x prime=%u latch=%u order=%u prepower=%u prereq=%u preack=%u postreq=%u postack=%u\n",
            t.stage,event,d.path,d.why,ticks()-d.start,d.first,d.last,d.idle,d.client,d.arbiter,
            d.clear,d.counter,d.power,d.rpmh,d.busy,d.stable,d.reset,d.mismatch,
            t.domain.routesBack,t.domain.synced,t.domain.banksBack,t.power.restoreError,
            d.request,d.initialAck,d.retry,d.beforeDrop,d.afterDrop,d.heldUs,
            d.gxRequest,d.gxInitial,d.gxAck,d.gxClear,d.prime,d.cxLatch,
            d.order,d.prePower,d.preReq,d.preAck,d.postReq,d.postAck);
        journal.flush();
        return journal.kept();
    }
    template<class T> bool recordCp(const T &t,unsigned event) {
        if (mute) return true;
        const auto &c=t.cp;
        journal.line("M7 engine stage=%u event=%u phase=%u el=%u mode=%x region=%x control=%x switch=%u sqe_ctl=%x rb_ctl=%x rptr=%u wptr=%u irq=%x fault=%x busy=%x\n",
            t.stage,event,t.phase,t.el,c.mode,c.region,c.control,t.transition,c.sqe,c.rb,c.rp,c.wp,
            c.irq,c.fault,c.busy);
        journal.flush();
        return journal.kept();
    }
    template<class T> bool arm(const T &t) {
        if (mute) return true;
        unsigned table=rd(0x1f985), reset=rd(0x1f800);
        if (table!=hfi || reset!=1) return false;
        journal.line("M7 armed fw=%x prior_ao=%x table=%x reset=%x\n",
                     t.version,t.priorAo,table,reset);
        journal.flush();
        return journal.kept();
    }
    template<class T> bool recordReply(const T &t,unsigned id) {
        if (mute) return true;
        // One bounded journal line per transaction. Preserve zero payload
        // words and distinguish a missing response from a zero header.
        char raw[Queue::maxReply*9+1]="-";
        if (t.q.captured>Queue::maxReply) return false;
        for (unsigned i=0;i<t.q.captured;i++) {
            unsigned offset=i*9;
            if (snprintf(raw+offset,sizeof(raw)-offset,"%08x%s",t.q.reply[i],
                         i+1==t.q.captured ? "" : ",")!=(i+1==t.q.captured ? 8:9)) return false;
        }
        journal.line("M7 reply stage=%u id=%u request=%x wait_us=%u txr=%u txw=%u rxr=%u rxw=%u reason=%u raw=%s\n",
            t.stage,id,t.request,t.elapsedAck,t.txRead,t.txWrite,t.rxRead,t.rxWrite,t.q.reason,raw);
        journal.flush();
        return journal.kept();
    }
    template<class T> bool checkpoint(const T &t) {
        if (mute) return true;
        journal.show("gpu:%u ",t.stage);
        journal.line("M7 step=%u stage=%u us=%u reg=%x value=%x idle=%x hfi=%x ack=%x error=%x\n",
            ++step,t.stage,ticks()-first,t.reg,t.raw,t.intr,t.request,t.q.ack,t.q.error);
        if (t.stage==Mapping || t.stage>=Cleanup) {
            journal.line("M7 wake oldfw=%u oldhfi=%u held=%u accepted=%u fresh=%u\n",t.oldFw,t.oldHfi,t.held,t.accepted,
                unsigned(t.bootResult==256 && (t.hfiResult&1) && t.acks>=5));
        }
        if (t.stage==Evidence || t.stage>=Cleanup) {
            journal.line("M7 desktop frames=%u mean_us=%u peak_us=%u over16=%u cpu=1\n",
                surface6::DisplayStats::read(surface6::displayStats.frames),surface6::displayStats.mean(),
                surface6::DisplayStats::read(surface6::displayStats.peak),surface6::DisplayStats::read(surface6::displayStats.slow));
        }
        if (t.stage==Clocks || t.stage==Ownership || t.stage>=Cleanup) {
            auto &p=t.power;
            journal.line("M7 clocks on=%x indirect=%x cb0=%x cb1=%x xo0=%x xo1=%x rs0=%x rs1=%x hub=%x lock=%x gmu_cfg=%x failed_value=%x undo=%x\n",
                p.on,p.indirect,p.before[0],p.after[0],p.before[1],p.after[1],p.before[2],p.after[2],
                p.hubCfg,p.locked,p.gmuCfg,p.failedValue,p.restoreError);
        }
        if (t.stage==Power || t.stage==Ownership || t.stage==Firmware || t.stage>=Cleanup) {
            // rc21: the rows of the table, the frequency voted for, and each row's votes.
            const auto &o=t.votes;
            journal.line("M7 votes phase=%u keys=%x gfx=%x cx=%x rows=%u khz=%u bw=%u g2=%x g3=%x g4=%x g5=%x g6=%x d1=%x d2=%x d3=%x d4=%x d5=%x d6=%x\n",
                o.phase,o.found,o.gx[1],o.cx,o.levels,o.levels ? Votes::points[o.start()-1].khz:0,o.levels ? o.bwOf[o.start()]:0,
                o.gx[2],o.gx[3],o.gx[4],o.gx[5],o.gx[6],o.dep[1],o.dep[2],o.dep[3],o.dep[4],o.dep[5],o.dep[6]);
            journal.line("M7 upper g7=%u g8=%u g9=%u d7=%u d8=%u d9=%u\n",o.gx[7],o.gx[8],o.gx[9],o.dep[7],o.dep[8],o.dep[9]);
            journal.line("M7 power initial=%x pll=%x fail=%x last=%x scm=%u slices=%x chip=%x gmem=%u fw=%x gx=%x rated=%x\n",
                t.power.initial,t.power.pll,t.power.fail,t.power.last,scm,t.mask,t.chip,t.gmem,t.version,t.gx,t.rated);
            journal.line("M7 iommu cr=%x id0=%x id1=%x id2=%x pages=%u tables=%u bind=%u reject=%u fsr=%x gfsr=%x\n",
                t.domain.cr,t.domain.id0,t.domain.id1,t.domain.id2,t.mem.mapped,t.mem.used,
                unsigned(t.mapped),t.domain.fail,t.mmuFault,t.global);
            journal.line("M7 route index=%u smr=%x s2cr=%x control=%x\n",
                t.domain.index,t.domain.matchWord,t.domain.routeWord,t.domain.control);
        }
        if (t.stage>=Mapping) {
            journal.line("M7 micro sub=%u available=%u scm_status=%x fuses=%x armed=%u boot_result=%x hfi_result=%x ao=%x index_log=%x ready=%u\n",
                t.sub,available,scmStatus,fuses,unsigned(t.armed),t.bootResult,t.hfiResult,
                t.ao,t.logIndex,unsigned(t.ready));
            journal.line("M7 queue count=%u reason=%u echo=%x wait_us=%u txr=%u txw=%u rxr=%u rxw=%u\n",
                t.acks,t.q.reason,t.q.echo,t.elapsedAck,t.txRead,t.txWrite,t.rxRead,t.rxWrite);
        }
        if (t.stage==Firmware || t.stage>=Cleanup) {
            auto &m=t.mem;
            journal.line("M7 pages privileged=%u shared=%u cache=%x dummy=%x debug=%x hfi_attrs=%x ring=%x\n",
                m.privileged,m.shared,m.cacheAttrs,m.dummyAttrs,m.debugAttrs,m.hfiAttrs,m.ringAttrs);
        }
        if (t.stage>=Engine) {
            journal.line("M7 render phase=%u pre_rptr=%u pre_wptr=%u mask=%x secure=%u sqe_state=%x busy=%x rptr=%u wptr=%u\n",
                t.phase,t.initialRead,t.initialWrite,t.irqMask,t.secure,t.sqeState,t.busy,t.rptr,t.wptr);
            journal.line("M7 cache8 uche=%x cche=%x ways=%x aperture=%x prior=%x limit=%x ccu=%x\n",
                t.uche,t.cche,t.ways,t.aperture,t.priorLimit,t.limit,cacheControl);
        }
        if (t.stage>=Cleanup) {
            auto *a=cursor();
            journal.line("M7 pointer plane=%u swaps=%u mapped=%u clears=%u failures=%u moves=%u cpu=%u\n",
                a?a->advertised:0,a?CursorLayer::read(a->swaps):0,a?CursorLayer::read(a->maps):0,
                a?CursorLayer::read(a->clears):0,a?CursorLayer::read(a->failures):0,a?CursorLayer::read(a->motions):0,
                a?CursorLayer::read(a->cpu):0);
            journal.line("M7 fault gfx_fsr=%x gmu_fsr=%x gfx_syn=%x gmu_syn=%x controls=%u\n",
                t.faults[0].raw,t.faults[1].raw,t.faults[0].syndrome,t.faults[1].syndrome,unsigned(t.controlRestored));
            journal.line("M7 shutdown cp=%u slumber=%u halt=%u released=%u\n",
                unsigned(t.cpStopped),unsigned(t.slumber),unsigned(t.halted),unsigned(t.released));
            journal.line("M7 result stop=%u restore=%u rptr=%u wptr=%u cm3=%x cp=%x irq=%x elapsed=%u pass=%u\n",
                t.stopped,t.restored,t.rptr,t.wptr,t.gmuFault,t.gpuFault,
                t.status,t.elapsed,unsigned(t.stage==Complete));
        }
        journal.flush();
        return journal.kept();
    }
    // Why the GPU does not start: 1 the system goes to sleep, 2 no memory, 4 it is switched off. With the display's raw power values
    // (Broker::power).
    void leave(unsigned why) {
        journal.show("Surface GPU not started, reason %u\n",why);
        journal.line("M7 leave why=%u power=%u\n",why,Broker::read(broker->power));
        journal.flush();
    }
    // Once in a session: the programs lose their device when the GPU ends, so it does not start again.
    void start() {
        // Before the first journal write. Without it the two fields are 0.
        armStack(gauge);
        bool args=PE_parse_boot_argn("m7-gpu",&facts,sizeof(facts));
        args &= PE_parse_boot_argn("m66-id",&session,sizeof(session));
        journal.clock=[]() -> unsigned {return ticks();};
        unsigned echo=0;
        journal.loud=PE_parse_boot_argn("surface-echo",&echo,sizeof(echo)) && echo==1;
        journal.gpuTrial=true;
        // rc29. The GPU starts by itself, before there is a lit display or a volume: rc28 showed that it waited 29 s for the one and
        // WindowServer then 12 s for it. What the display needs of it, the place of its pictures, is in the loader's map. The journal
        // keeps its text in memory until there is a volume.
        const bool held=journal.hold(256*1024);
        journal.line("M7 boot rev=%u session=%x evidence=%x display=%u args=%u gmu=%u sqe=%u aqe=%u\n",
                     unsigned(SURFACE_REVISION),session,facts,unsigned(display),unsigned(args),unsigned(sizeof(gmu)),
                     unsigned(sizeof(sqe)),unsigned(sizeof(aqe)));
        journal.flush();
        // ENTRY: stack left in start(). LOW: the least left so far.
        const bool ready=display && args && session && facts==M7_REQUIRED;
        journal.line("M7 gate enabled=%u entry=%u low=%u\n",unsigned(ready),gauge.entry,gauge.low());
        journal.flush();
        if (!held) {leave(2);return;}
        if (!ready || !journal.kept()) return;
        first=ticks();
        if (Broker::read(broker->terminating)) {leave(4);return;}
        // Where the loader put the display's pictures. Nothing of the display is touched.
        unsigned why=30,store=0;
        if (auto *proof=IONewZero(surface6::ProbeMemory,1)) {
            why=scanStore(*proof,*broker,session,store);
            if (!why && broker->dpu.room==2) broker->slots=store+M7_CURSOR_STORE;
            proof->releaseMaps();
            IODelete(proof,surface6::ProbeMemory,1);
        }
        journal.line("M7 order slots=%u reason=%u console=%u at=%u began=%u echo=%u\n",unsigned(!!broker->slots),why,
            unsigned(!!broker->console),surface6::uptimeMs(),began,unsigned(journal.loud));
        journal.flush();
        if (!journal.kept()) return;
        if (ends()) {leave(1);return;}
        // The trial and its page pool are on the heap: start() is above every
        // journal write. No memory: the CPU desktop stays, before any MMIO.
        struct Run {
            Wired pool;
            Trial<Device,Wired> trial;
            explicit Run(Device &d) : trial(d,pool,{gmu,sqe,aqe,sizeof(gmu),sizeof(sqe),sizeof(aqe)}) {}
        };
        struct Owner {
            Run *run;
            Owner(Device &d) : run(static_cast<Run *>(IOMallocZero(sizeof(Run)))) {if (run) new (Emplace{run}) Run(d);}
            ~Owner() {if (run) {run->~Run();IOFree(run,sizeof(Run));}}
        } owner(*this);
        if (!owner.run) {leave(2);return;}
        auto &trial=owner.run->trial;
        if (prepareClock()) trial.acd=AcdWanted;
        acd=&trial.acd;acdAcks=&trial.acdAcks;levels=&trial.votes.levels;
        // prepareClock() has waited for the volume. From here on what the journal says is on the disk before the next step begins.
        // ROUTE: how the CP is started (GpuTrial.h, route).
        journal.hard=true;
        // Until 27.3-1.1.18 it ended with its first file, and nobody learned why a GPU was lost after that.
        journal.rolls=true;
        trial.route=prepareRings() ? 3:2;
        journal.line("M7 other wanted=%u\n",trial.route);
        journal.flush();
        // Whoever opens the GPU meanwhile waits for it (SurfaceGPU.cpp); run() returns when it has ended.
        Broker::store(broker->core,1);
        surface6::milestone("SurfaceAtGPU");
        const bool passed=trial.run(facts);
        if (rings.state=='s') judgeRings(1,turnip::Idle,false);
        IOLog("Surface GPU ended: pass=%u stage=%u journal=%d\n",unsigned(passed),trial.stopped,journal.previousError);
    }
};

} // namespace m7

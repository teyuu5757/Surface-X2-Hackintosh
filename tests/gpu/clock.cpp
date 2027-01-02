// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The governor (drivers/gpu/GpuDriver.h, turnipTune and turnipCool) over a stand-in for the core, the GPU's sensors and
// the volume. The functions themselves are the driver's: test_gpu.py takes them out of GpuDriver.h and puts them into driver.inc.
#define SURFACE_M7 1
#define M6_TABLET 1
#include "../../drivers/display/SurfaceScanout.h"
#include "../../drivers/gpu/GpuTrial.h"
#include "../../drivers/gpu/GpuScale.h"
#include "../../drivers/gpu/GpuLadder.h"
#include "../../drivers/gpu/RingTrial.h"
#include "../../drivers/gpu/LineTrial.h"
#include "../../platform/Shared.h"
#include <cassert>
#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <map>
#include <memory>
#include <string>
#include <vector>
using namespace m7;
namespace turnip {
static Load now;
static uint32_t switches;
Load load() {return now;}
uint32_t switched() {return switches;}
// A program's job after a rest, as the core tells of it: once for each.
static bool wish;
static uint32_t lifted_;
Wakes wakes() {return {3,120,55};}
bool lifted() {const bool was=wish;wish=false;return was;}
uint32_t lifts() {return lifted_;}
static uint32_t since;
uint32_t sinceLift() {return since+=40;}
// Since when no program has given the GPU a job.
static uint32_t idleFor=~0u;
uint32_t alone() {return idleFor;}
// The interrupt as the core has it: it tells of every job that ends while it is heeded, or of none (DEAF).
static Heard line;
static bool deaf;
static uint32_t refused;
static unsigned heeds[3];
uint32_t heed(Heed how) {
    if (how!=HeedNot && refused) return refused;
    if (how!=line.heed) ++heeds[how];
    line.heed=how;
    return 0;
}
Heard heard() {return line;}
}
static std::map<std::string,std::string> disk;
static bool broken;
namespace surface6 {
Shared *shared;
static unsigned upMs;
static unsigned uptimeMs() {return upMs;}
// The interrupt controller's words, as they read.
struct Window {
    static std::map<unsigned,unsigned> words;
    static std::vector<std::pair<unsigned,unsigned>> written;
    static uint64_t where;
    static bool there;
    bool data;
    bool open(uint64_t at,unsigned size,bool write) {where=at;assert(size==4096 && write);return data=there;}
    unsigned get(unsigned at) const {return words[at];}
    void set(unsigned at,unsigned v) {written.push_back({at,v});}
};
std::map<unsigned,unsigned> Window::words;
std::vector<std::pair<unsigned,unsigned>> Window::written;
uint64_t Window::where;
bool Window::there=true;
struct DataVolume {static bool mounted(bool) {return true;}};
struct DataNote {
    static constexpr unsigned size=8;
    static int read(const char *name,char (&w)[size+1]) {
        if (!disk.count(name)) return ENOENT;
        memcpy(w,disk[name].c_str(),size+1);
        return 0;
    }
    static int write(const char *name,const char (&w)[size+1]) {if (broken) return EIO;disk[name]=w;return 0;}
};
struct Aoss {static unsigned refuse;unsigned reached=0,steps=0;unsigned send(const char *,unsigned &turn) {if (turn) abort();return refuse;}};
unsigned Aoss::refuse;
}
static void IOSleep(unsigned) {}
static unsigned argument=~0u;           // surface-gpuline=
static bool PE_parse_boot_argn(const char *name,unsigned *v,size_t n) {
    assert(!strcmp(name,"surface-gpuline") && n==4);
    if (argument!=~0u) *v=argument;
    return argument!=~0u;
}
using IOReturn=int;
static struct {unsigned line,times,readback;IOReturn answer;void (*handler)(void *);} attached;
static IOReturn armcpu_spi_attach(uint32_t line,bool edge,void (*handler)(void *),void *,uint32_t *readback,uint64_t *) {
    assert(!edge);
    attached.line=line;++attached.times;attached.handler=handler;*readback=attached.readback;
    return attached.answer;
}
static unsigned lineWish=1, mostWish=9, easeWish=0, offWished=0, offHand=0, offNapWished=0;
static int lineNow=-1, offSteadyWished=1;
// What everybody may read (GpuNote.h).
struct GpuNote {
    static inline unsigned mhz,top,busy;
    static inline int heat=-1;
    static void say(unsigned now,unsigned most,unsigned busyUs,int tenths) {mhz=now;top=most;busy=busyUs;heat=tenths;}
};
struct Driver {
    static constexpr unsigned page=4096;
    static unsigned clock;
    static int celsius;
    static unsigned ticks() {return clock;}
    static unsigned looks;
    static int temperature() {++looks;return celsius;}
    struct {unsigned lines=0;void line(const char *,...) {++lines;} void flush() {}} journal;
    bool isLater=false;
    bool later() const {return isLater;}
    OffGate guard;
    struct Sensors {bool open(unsigned,unsigned) {return true;} unsigned get(unsigned) {return 0;}} heat,heatRom;
    Broker *broker=nullptr;
    unsigned first=0;
#include "driver.inc"
};
unsigned Driver::clock=5000000;
int Driver::celsius=450;
unsigned Driver::looks;

// One start: the note is read, the clock's other part answers, and the route's thread comes by every millisecond.
struct Boot {
    std::unique_ptr<PresentationLog::Data> log=std::make_unique<PresentationLog::Data>();
    Broker broker{};
    Driver d;
    unsigned acd=AcdOn,acks=1,levels=9;
    unsigned level=3,votes=0,refuseFrom=~0u;
    Pictures pictures{};
    unsigned otherVote(unsigned n) {++votes;if (n>=refuseFrom) return 2;level=n;return 0;}
    explicit Boot(bool answers=true) {
        *log={};
        broker.trace.data=log.get();
        d.broker=&broker;
        turnip::now={};
        if (!answers) acd=AcdOn+1;
        d.guarded=d.prepareClock();
        d.acd=&acd;d.acdAcks=&acks;d.levels=&levels;
    }
    // MS milliseconds in which the GPU has work for SHARE percent of the time, in JOBS jobs a second.
    void run(unsigned ms,unsigned share,unsigned jobs=240) {
        for (unsigned i=0;i<ms;i++) {
            Driver::clock+=1000;
            surface6::upMs=Driver::clock/1000;
            turnip::now.busyUs+=share*10;
            if (jobs && i%(1000/jobs)==0) {++turnip::now.jobs;if (turnip::line.heed!=turnip::HeedNot && !turnip::deaf) ++turnip::line.ends;}
            d.turnipTune(*this);
            d.turnipNote();
        }
    }
    const std::string &note() {return disk[Driver::note];}
};
// Rings may be switched: what the note says from start to start (RingTrial.h).
static void rings() {
    const auto note=[]() -> std::string & {return disk[Driver::ringNote];};
    // Before the GPU starts, and when it runs with nothing lost.
    const auto start=[&](Boot &s,bool runs=true) {
        turnip::switches=0;
        const bool use=s.d.prepareRings();
        if (use && runs) {turnip::switches=2;s.d.judgeRings(0,turnip::Running,false);}
        return use;
    };
    disk.clear();
    {
        Boot s;
        // It is on the disk before the CP starts, and again when it has. A minute with the desktop and 200 switches prove it, neither alone does.
        assert(start(s,false) && note()=="rings 0s");
        s.d.judgeRings(0,turnip::Running,false);assert(note()=="rings 0r");
        turnip::now.served=true;
        s.run(70000,10);assert(note()=="rings 0r");
        turnip::switches=199;s.run(100,10);assert(note()=="rings 0r");
        turnip::switches=200;s.run(100,10);assert(note()=="rings 0+");
        // From then on it stays, whatever ends the start.
        s.d.turnipCool(s,true);assert(note()=="rings 0+");
        turnip::now.served=false;s.run(100,0,0);assert(note()=="rings 0+");
        for (unsigned i=0;i<2;i++) {Boot next;assert(start(next) && note()=="rings 0+");}
    }
    // The GPU does not start: the machine hangs or is reset in the middle of it, or the start says so. The very next start is as before.
    for (const unsigned how:{0u,1u,2u}) {
        disk.clear();
        {Boot s;assert(start(s,false));
         if (how==1) s.d.judgeRings(0xe00002d6,turnip::Init,false);
         if (how==2) s.d.judgeRings(0,turnip::Running,true);            // registers are lost all the same
         assert(note()==(how ? "rings 0-":"rings 0s"));}
        for (unsigned i=0;i<3;i++) {
            Boot s;assert(!start(s) && note()=="rings 0-");
            turnip::now.served=true;turnip::switches=900;s.run(70000,10);
            turnip::now.served=false;s.run(100,0,0);
            s.d.turnipCool(s,false);assert(note()=="rings 0-");
        }
    }
    // One that failed before the CP was started says nothing about it.
    disk.clear();
    for (const unsigned step:{turnip::Tables,turnip::Idle}) {
        Boot s;assert(start(s,false));s.d.judgeRings(0xe00002bc,step,false);assert(note()=="rings 0.");
        Boot next;assert(start(next) && note()=="rings 0r");
    }
    // It has started, and then the machine is reset or the GPU hangs: once more, and then never again.
    disk.clear();
    {
        {Boot s;assert(start(s));turnip::now.served=true;turnip::switches=5000;s.run(30000,10);s.d.turnipCool(s,true);assert(note()=="rings 0r");}
        {Boot s;assert(start(s,false) && note()=="rings 1s");s.d.judgeRings(0,turnip::Running,false);assert(note()=="rings 1r");}
        Boot s;assert(!start(s) && note()=="rings 2-");
    }
    // The second time works, and the first is forgotten.
    disk[Driver::ringNote]="rings 0r";
    {Boot s;assert(start(s) && note()=="rings 1r");turnip::now.served=true;turnip::switches=900;s.run(61000,10);assert(note()=="rings 0+");}
    // Switched off before it is proven: no blame. WindowServer alone may leave and come back, and the minute begins again.
    disk[Driver::ringNote]="rings 0r";
    {
        Boot s;assert(start(s) && note()=="rings 1r");turnip::now.served=true;turnip::switches=5000;s.run(40000,10);
        turnip::now.served=false;s.run(100,0,0);assert(note()=="rings 0.");
        turnip::now.served=true;s.run(40000,10);assert(note()=="rings 0r");
        s.run(21000,10);assert(note()=="rings 0+");
        disk[Driver::ringNote]="rings 0.";
        Boot next;assert(start(next) && note()=="rings 0r");next.d.turnipCool(next,false);assert(note()=="rings 0.");
    }
    // No volume for the note, or a note that nobody wrote: as before.
    disk.clear();broken=true;
    {Boot s;assert(!start(s) && !disk.count(Driver::ringNote));turnip::now.served=true;turnip::switches=900;s.run(70000,10);broken=false;
     turnip::now.served=false;s.run(100,0,0);assert(!disk.count(Driver::ringNote));}
    for (const char *odd:{"rings  1","rings 3r","ringz 0s","rings 0x","a+p9t0c9","        ","rings 0"}) {
        disk[Driver::ringNote]=std::string(odd)+std::string(8-strlen(odd),' ');
        Boot s;assert(!start(s) && note()=="rings 0-");}
    turnip::now={};
    printf("PASS rings may be switched: given up after a start that fails or two bad ends, proven by the desktop\n");
}
// The GPU's interrupt (LineTrial.h): when it is listened to and relied on, and what brings back the way without it.
static void line() {
    const auto note=[]() -> std::string {return disk.count(Driver::lineNote) ? disk[Driver::lineNote]:std::string("none");};
    using turnip::line;
    using turnip::heeds;
    const auto fresh=[](const char *before=nullptr) {
        disk.clear();
        disk[Driver::ringNote]="rings 0+";
        if (before) disk[Driver::lineNote]=before;
    };
    // A start with rings that are settled, and WindowServer there.
    const auto start=[&](Boot &s,bool settled=true) {
        line={};turnip::deaf=false;turnip::refused=0;heeds[0]=heeds[1]=heeds[2]=0;lineWish=1;
        turnip::switches=0;
        assert(s.d.prepareRings());
        if (!settled) s.d.judgeRings(0,turnip::Running,false);
        turnip::now.served=true;
    };
    fresh();
    {
        Boot s;start(s);
        s.run(4900,10);assert(note()=="none" && !heeds[1] && lineNow==2);
        s.run(300,10);assert(note()=="line  0s" && line.heed==turnip::Listen && lineNow==2);
        s.run(9500,10);assert(line.heed==turnip::Listen);
        s.run(700,10);assert(line.heed==turnip::Rely && note()=="line  0r" && lineNow==1);
        s.run(55000,10);assert(note()=="line  0r");
        s.run(6000,10);assert(note()=="line  0+");
        // Compared by hand: there and back, and nothing on the disk changes.
        lineWish=0;s.run(100,10);assert(line.heed==turnip::Listen && lineNow==0);
        s.run(20000,10);assert(line.heed==turnip::Listen);
        lineWish=1;s.run(100,10);assert(line.heed==turnip::Rely && lineNow==1 && note()=="line  0+" && heeds[1]==2 && heeds[2]==2 && !heeds[0]);
    }
    // Proven once, it is listened to again in each start, and then relied on; whatever ends that start says nothing about it any more.
    for (unsigned i=0;i<2;i++) {Boot s;start(s);s.run(16000,10);assert(line.heed==turnip::Rely && note()=="line  0+");}
    // 27.3-0.9.19: and that does not take long, for a machine that nobody touches has only a few jobs a minute.
    {Boot s;start(s);s.run(5200,10);assert(line.heed==turnip::Listen);s.run(1200,10);assert(line.heed==turnip::Rely && note()=="line  0+");}
    // Without enough work there is nothing to judge by.
    fresh();
    {Boot s;start(s);s.run(40000,0,5);assert(line.heed==turnip::Listen && note()=="line  0s");s.run(3000,10);assert(line.heed==turnip::Rely);}
    // 27.3-1.1.6: in the dark there are six jobs a minute. None has ended since it is listened to, and the count is one less for a moment: that is no hundred jobs that nobody told of.
    fresh();
    {
        Boot s;start(s);
        s.run(5300,0,0);assert(line.heed==turnip::Listen && note()=="line  0s");
        s.run(17000,0,0);--turnip::now.jobs;s.run(100,0,0);++turnip::now.jobs;s.run(100,0,0);
        assert(line.heed==turnip::Listen && note()=="line  0s");
        s.run(11000,10);assert(line.heed==turnip::Rely);
    }
    // Not beside the trial of the rings, nor before WindowServer is there for a while.
    fresh();disk.erase(Driver::ringNote);
    {
        Boot s;start(s,false);turnip::switches=5000;
        s.run(59000,10);assert(note()=="none" && !heeds[1]);
        s.run(8000,10);assert(disk[Driver::ringNote]=="rings 0+" && note()=="line  0s");
    }
    fresh();
    {Boot s;start(s);for (unsigned i=0;i<20;i++) {turnip::now.served=true;s.run(4000,10);turnip::now.served=false;s.run(200,0,0);}assert(note()=="none" && !heeds[1]);}
    // Jobs end and nothing is heard, the core gives it up, or it does not get the line: as before. 27.3-1.1.6: the next start tries once more.
    for (const unsigned how:{0u,1u,2u,3u}) {
        fresh();
        {
            Boot s;start(s);turnip::deaf=how==0;turnip::refused=how==3 ? 0xe00002c7:0;
            s.run(9000,10);
            if (how==1) line.fault=turnip::Storm;
            if (how==2) {s.run(10000,10);assert(line.heed==turnip::Rely);line.fault=turnip::LostSome;}
            s.run(100,10);
            assert(note()=="line  0-" && line.heed==turnip::HeedNot && lineNow==-1);
            const unsigned asked=heeds[1]+heeds[2];
            lineWish=0;s.run(9000,10);lineWish=1;s.run(30000,10);
            assert(heeds[1]+heeds[2]==asked && line.heed==turnip::HeedNot);
        }
        const auto disks=disk;
        // It was no fault of the line: it is relied on, and proven for good.
        {
            Boot s;start(s);
            s.run(8000,10);assert(note()=="line  1s" && line.heed==turnip::Listen);
            s.run(12000,10);assert(line.heed==turnip::Rely && note()=="line  1r" && lineNow==1);
            s.run(60000,10);assert(note()=="line  0+");
        }
        // Shut down in good order before that: no blame.
        disk=disks;
        {Boot s;start(s);s.run(20000,10);turnip::now.served=false;s.run(100,0,0);assert(note()=="line  0.");}
        // The machine ends in the second try without a word: no third one.
        disk=disks;
        {Boot s;start(s);s.run(8000,10);assert(note()=="line  1s");}
        {Boot s;start(s);s.run(30000,10);assert(note()=="line  1-" && !heeds[1]);}
        // Or it is given up again: from now on without it.
        disk=disks;
        {
            Boot s;start(s);turnip::deaf=how==0;turnip::refused=how==3 ? 0xe00002c7:0;
            s.run(19000,10);
            if (how==1 || how==2) line.fault=how==1 ? turnip::Storm:turnip::LostSome;
            s.run(100,10);
            assert(note()=="line  1-" && line.heed==turnip::HeedNot && lineNow==-1);
        }
        for (unsigned i=0;i<2;i++) {Boot s;start(s);s.run(40000,10);assert(!heeds[1] && !heeds[2] && note()=="line  1-" && lineNow==-1);}
    }
    // The machine ends without a word while it is only listened to: never again. While it is relied on: once more, and then never again.
    fresh();
    {Boot s;start(s);s.run(8000,10);assert(note()=="line  0s");}
    for (unsigned i=0;i<2;i++) {Boot s;start(s);s.run(30000,10);assert(note()=="line  1-" && !heeds[1]);}
    fresh();
    {Boot s;start(s);s.run(20000,10);assert(note()=="line  0r");}
    {Boot s;start(s);s.run(20000,10);assert(note()=="line  1r" && line.heed==turnip::Rely);}
    for (unsigned i=0;i<2;i++) {Boot s;start(s);s.run(30000,10);assert(note()=="line  2-" && !heeds[1]);}
    // Shut down in good order before it is proven: no blame; and WindowServer may come back.
    fresh();
    {
        Boot s;start(s);s.run(20000,10);
        turnip::now.served=false;s.run(100,0,0);assert(note()=="line  0.");
        turnip::now.served=true;s.run(100,10);assert(note()=="line  0r");
        s.d.turnipCool(s,false);assert(note()=="line  0.");
    }
    {Boot s;start(s);s.run(20000,10);assert(note()=="line  0r");s.d.turnipCool(s,true);assert(note()=="line  0r");}
    // No volume for the note, an odd note, or switched off: the line is not touched.
    fresh();
    {Boot s;start(s);broken=true;s.run(40000,10);broken=false;assert(!heeds[1] && !heeds[2] && note()=="none" && lineNow==-1);}
    fresh("rings 0+");
    for (unsigned i=0;i<2;i++) {Boot s;start(s);s.run(40000,10);assert(!heeds[1] && note()=="line  1-");}
    fresh();argument=0;
    {Boot s;start(s);s.run(40000,10);assert(!heeds[1] && note()=="none" && lineNow==-1);}
    argument=~0u;

    // The controller: what was asked for and written there. To silence the line is one word.
    using surface6::Window;
    static int called;
    const auto handler=[](void *) {++called;};
    const auto take=[&](unsigned type,unsigned readback,int answer) {
        Boot s;
        attached={};attached.readback=readback;attached.answer=answer;
        Window::written.clear();Window::words={{4,type}};
        const bool on=s.d.lineOn(handler,nullptr);
        if (on) {assert(attached.handler==handler);s.d.lineOff();s.d.lineOff();}
        return on;
    };
    assert(take(0x1f,0xa002,0) && attached.line==332 && attached.times==1 && Window::where==0x17000000);
    assert(Window::written.size()==2 && Window::written[0]==std::make_pair(0x1a8u,1u<<12));
    assert(!take(9,0xa003,0) && !attached.times);                   // a controller without so many lines
    assert(!take(0x1f,0xa003,-1) && Window::written.empty());       // somebody else has it
    assert(take(0x1f,0xa003,0));                                    // a virtual machine shows the group as well, the Surface does not (27.3-0.4.0: a002)
    for (const unsigned read:{0u,0xa000u,0xa001u,0xa004u,0xa006u,0xa007u})      // not on, or no level: silenced at once
        assert(!take(0x1f,read,0) && Window::written.size()==1);
    Window::there=false;assert(!take(0x1f,0xa003,0) && !attached.times);Window::there=true;
    line={};turnip::now={};disk.clear();
    printf("PASS the interrupt: first heard, then relied on, given up for good after silence, noise or a start that breaks off\n");
}
// A program's job after a rest: the vote goes out at once, without a window's end, and falls after one if that was all.
static void lift() {
    disk[Driver::note]="a+p9t0c9";
    Boot s;
    const auto most=[&] {s.run(3000,0,0);return s.level;};
    assert(most()==1);
    s.run(7,0,0);
    unsigned votes=s.votes;
    turnip::wish=true;s.run(1,0,1);
    assert(s.level==9 && s.votes==votes+1);
    // 2 ms of work, and then nothing: 50 ms at the top.
    s.run(2,100,500);
    unsigned high=3;
    while (s.level==9) {s.run(1,0,0);++high;assert(high<200);}
    assert(high>=50 && high<=52);
    // One every 300 ms: a sixth of the time, where it was all of it.
    high=0;
    for (unsigned i=0;i<20;i++) {turnip::wish=true;s.run(2,100,500);high+=2*(s.level==9);for (unsigned k=0;k<298;k++) {s.run(1,0,0);high+=s.level==9;}}
    assert(high>=20*48 && high<=20*53);
    // Work that goes on keeps it for as long as ever, and a wish meanwhile changes nothing.
    turnip::wish=true;s.run(60,80);assert(s.level==9 && s.d.governor.held);
    votes=s.votes;turnip::wish=true;s.run(1000,40);assert(s.level==9 && s.votes==votes);
    assert(most()==1);
    // The desktop's own small work does not do it: 1 ms in 100.
    for (unsigned i=0;i<30;i++) {s.run(1,100,500);assert(s.level<=2);s.run(99,0,0);}
    assert(s.level==1);
    // Hot, or a firmware that took no vote: no more than is allowed.
    Driver::celsius=955;turnip::wish=true;s.run(1,0,1);assert(s.level==1);Driver::celsius=450;
    s.run(200,0,0);
    s.refuseFrom=2;turnip::wish=true;s.run(1,0,1);assert(s.level==1 && s.d.tuneFailed);
    votes=s.votes;turnip::wish=true;s.run(100,0,1);assert(s.votes==votes);
}

int main() {
    lift();disk.clear();turnip::line={};
    rings();
    line();
    // As the Surface's volume has it: the version before has proven 1350 MHz under a full load, and this one goes on from there.
    disk={{Driver::before,"a+p9t0c9"}};
    // debug.surface_gpu_ease (GpuEase.h), the whole way through the driver: pictures of 2.8 ms at 1350 MHz, 30 a second, and all of it goes with the clock. Off: the highest row, as ever, and nobody calls. On:
    // 572 MHz, where they take 6.6. The display's thread and a program's job bring the highest row with the very look that they wake, and 50 ms later it is over.
    {
        const auto disks=disk;
        disk.clear();disk[Driver::note]="a+p9t0c9";disk[Driver::ringNote]="rings 0+";
        Boot s;turnip::now.served=true;turnip::idleFor=~0u;
        PointerPace pace{};pace.clock.restart(2000);pace.clock.period=8352144;
        s.broker.trace.data->pointer.pace=&pace;
        unsigned was=0;
        double todo=0;              // of the picture that is being made, in microseconds of the highest clock
        const auto film=[&](unsigned ms) {
            for (unsigned i=0;i<ms*4;i++) {
                Driver::clock+=250;surface6::upMs=Driver::clock/1000;
                if (Driver::clock/8352!=was) {was=Driver::clock/8352;if (was%4==0) todo=2800;}
                if (todo>0) {
                    turnip::now.busyUs+=250;todo-=250.*Votes::points[s.level-1].khz/1350000;
                    if (todo<=0) {++turnip::now.jobs;if (s.pictures.ended(turnip::now.busyUs,Driver::clock,8352-Driver::clock%8352)) turnip::wish=true;}
                }
                s.d.turnipTune(s);
            }
        };
        film(6000);assert(s.pictures.kind==Pictures::Full && s.pictures.count>150 && !s.pictures.in[1][4] && s.pictures.beat==8352 && !s.d.ease.on);
        s.pictures.alarm=1;film(100);assert(!s.d.ease.calls);
        easeWish=100;film(1000);
        assert(s.level==3 && s.d.ease.on && s.d.ease.base==3 && s.pictures.kind==Pictures::Low && s.pictures.khz==572000 && s.pictures.usual>2700 && s.pictures.usual<3100 && s.pictures.sparse);
        const unsigned votes=s.votes;film(30000);assert(s.votes==votes && s.level==3 && s.pictures.in[1][4]>800);
        // A copy from the last look, up to 50 ms ago.
        assert(PictureNote::row==3 && PictureNote::base==3 && PictureNote::beat==8352 && s.pictures.in[1][4]-PictureNote::in[1][4]<=2 && PictureNote::streams==1 && PictureNote::low>30000);
        s.pictures.alarm=1;turnip::wish=true;film(1);assert(s.level==9 && s.d.ease.calls==1 && s.pictures.kind==Pictures::Full && s.pictures.before==572000);
        film(40);assert(s.level==9);film(70);assert(s.level==3);
        // A program's job after a rest is counted by the core; who wakes this thread for a picture is not one.
        ++turnip::lifted_;turnip::idleFor=0;turnip::wish=true;const uint32_t had=PictureNote::lifted;
        turnip::since=PictureNote::seen=PictureNote::set=PictureNote::seenMost=PictureNote::setMost=0;film(1);
        assert(PictureNote::lifted==had+1 && PictureNote::seenMost==40 && PictureNote::setMost==80 && PictureNote::set==PictureNote::seen+40);
        assert(s.level==9 && s.d.ease.lifts==1 && s.d.ease.calls==1 && s.pictures.kind==Pictures::FullShared);
        film(110);assert(s.level==3 && s.pictures.kind==Pictures::LowShared);turnip::idleFor=~0u;
        // The saver has its 572 MHz and performance its highest as before, and neither asks.
        surface6::Shared all{};all.external=1;surface6::shared=&all;
        for (const unsigned other:{unsigned(surface6::Shared::Saver),unsigned(surface6::Shared::Performance)}) {
            all.wantedMode=other;film(3000);assert(!s.d.ease.on && s.d.ease.why==Ease::Off && s.pictures.kind==Pictures::Full && s.level<=(other==surface6::Shared::Saver ? 3u:9u));
            all.wantedMode=0;film(1000);assert(s.level==3 && s.d.ease.on);
        }
        surface6::shared=nullptr;
        // Work without pictures: the highest within a window, and a fifth of a second after it is over it goes down.
        s.run(60,75);assert(s.level==9);s.run(300,60);assert(s.level==9 && !s.d.ease.on);s.run(150,0,0);assert(s.level==9);s.run(200,0,0);assert(s.level==1);
        easeWish=0;film(100);assert(!s.d.ease.on && s.d.ease.why==Ease::Off);
        // While a row is being proven the GPU has to work at it.
        disk[Driver::note]="a+p3t0c9";
        Boot n;turnip::now.served=true;easeWish=100;
        n.broker.trace.data->pointer.pace=&pace;
        n.run(6000,30);assert(n.level==9 && n.d.ladder.trying==9 && !n.d.ease.on);
        easeWish=0;disk=disks;turnip::wish=false;
    }
    // debug.surface_gpu_off (GpuOff.h), the driver's half: it waits until the clock is set and nothing else is on trial, and the word on the disk comes first.
    {
        offWished=300;
        {
            Boot n;
            assert(!n.d.offWish(0));
            n.run(100,30);
            n.d.tuneFailed=0;n.d.ladder.trying=0;n.d.rings.state='+';n.d.line.note.state='+';
            assert(n.d.offWish(0)==300);
            n.d.ladder.trying=9;assert(!n.d.offWish(0) && n.d.offWish(300)==300);n.d.ladder.trying=0;
            n.d.rings.state='r';assert(!n.d.offWish(0));n.d.rings.state='+';
            n.d.line.note.state='s';assert(!n.d.offWish(0));n.d.line.note.state='+';
            n.d.tuneFailed=1;assert(!n.d.offWish(0));n.d.tuneFailed=0;
            // What it waits for is said, but not once it is on, or given up, or nobody asks.
            {
                OffState o;
                const auto waits=[&] {n.d.offSay(o);return OffNote::waits;};
                assert(!waits());n.d.line.note.state='r';assert(waits()==16);n.d.rings.state='s';n.d.ladder.trying=9;assert(waits()==28);
                o.us=1;assert(!waits());o.us=0;o.state=OffState::Ended;assert(!waits());o.state=OffState::Not;offWished=0;assert(!waits());offWished=300;
                o.waiting=true;n.d.line.note.state=n.d.rings.state='+';n.d.ladder.trying=0;assert(waits()==32);
            }
            // Not in the performance mode, whether it is on or not; a rehearsal and the rest in the dark cost nobody anything.
            {
                surface6::Shared modes{};auto *const had=surface6::shared;
                modes.external=1;surface6::shared=&modes;
                for (const unsigned mode:{2u,0u,1u,2u}) {
                    modes.wantedMode=mode;
                    assert(surface6::Shared::mode(&modes)==mode);
                    for (const unsigned wish:{1u,2u,100u,300u}) {offWished=wish;for (const unsigned now:{0u,300u}) assert(n.d.offWish(now)==(mode==surface6::Shared::Performance && wish>=100 ? 0:wish));}
                }
                surface6::shared=had;
            }
            // What the GMU hears at its first start: nothing if nothing is wished for, or if this version has ended the machine with it.
            for (const unsigned wish:{0u,1u,2u}) {offWished=wish;assert(!n.d.offFirstTold());}
            offWished=300;
            for (const char *word:{"","+300","-300","?300"}) {
                if (*word) disk[Driver::offFile]=std::string(word)+std::string(8-strlen(word),0);else disk.erase(Driver::offFile);
                n.d.offWord={};assert(n.d.offFirstTold()==300);
            }
            disk[Driver::offFile]=std::string("!300")+std::string(4,0);n.d.offWord={};assert(!n.d.offFirstTold());
            disk.erase(Driver::offFile);n.d.offWord={};
            assert(Driver::offBySelf());offHand=1;assert(!Driver::offBySelf());offHand=0;
            offWished=0;assert(!n.d.offWish(0) && !n.d.offWish(300));
            assert(!disk.count(Driver::offFile) && !n.d.offNote('?',20000) && disk[Driver::offFile].substr(0,6)=="?20000");
            assert(!n.d.offNote('+',0) && disk[Driver::offFile][0]=='+' && !n.d.offNote('?',300) && !n.d.offNote('-',300) && disk[Driver::offFile][0]=='-' && !n.d.offNote('?',300));
            broken=true;assert(n.d.offNote('+',0)==OffState::NoNote && disk[Driver::offFile][0]=='?');broken=false;
            // That one is still there at the next start: the machine ended while it was on. Once may be anything; twice in a row it is left alone, for as long as the file is there.
            const auto next=[&] {n.d.offWord={};n.d.offMark=0;};
            const auto first=[&] {return disk.count(Driver::offFile) ? disk[Driver::offFile][0]:'0';};
            next();assert(!n.d.offNote('?',300) && first()=='!');
            for (unsigned i=0;i<3;i++) {next();assert(n.d.offNote('?',300)==OffState::Died && first()=='!' && !n.d.offNote('.',0) && first()=='!' && n.d.offNote('?',300)==OffState::Died);}
            // Every course of four starts, against the rule in words: it may go on unless it was on at the end of the two last starts in which it had been on at all, and neither ended in order. A start: nothing; on
            // and the end without a word, or in order; on, held on, and either end; on, held, on again, and either end; on, the desktop gone and back, and the end without a word; something wrong.
            unsigned courses=0,left=0;
            offWished=300;
            enum Start {Idle,OnDies,OnEnds,HeldDies,HeldEnds,AgainDies,AgainEnds,BackDies,Wrong,Starts};
            for (unsigned code=0;code<Starts*Starts*Starts*Starts;code++) {
                disk.erase(Driver::offFile);
                unsigned bad=0;                                                  // in a row
                for (unsigned i=0,c=code;i<4;i++,c/=Starts) {
                    const unsigned how=c%Starts;
                    next();
                    const bool told=n.d.offFirstTold()!=0;
                    assert(told==(bad<2));
                    if (how==Idle) {assert(!n.d.offNote('.',0));continue;}          // what the file says stays
                    const unsigned why=n.d.offNote('?',300);
                    assert((why==OffState::Died)==(bad>=2) && (why || first()==(bad ? '!':'?')));
                    if (why) {++left;break;}
                    if (how==HeldDies || how==HeldEnds || how==AgainDies || how==AgainEnds) assert(!n.d.offNote('+',0) && first()==(bad ? '1':'+'));
                    if (how==AgainDies || how==AgainEnds) assert(!n.d.offNote('?',300) && first()==(bad ? '!':'?'));
                    if (how==BackDies) assert(!n.d.offNote('.',300) && first()=='+' && !n.d.offNote('?',300) && first()==(bad ? '!':'?'));
                    if (how==Wrong) {assert(!n.d.offNote('-',300) && first()=='-');bad=0;continue;}
                    if (how==OnEnds || how==HeldEnds || how==AgainEnds) {assert(!n.d.offNote('.',0) && first()=='+');bad=0;}
                    else if (how!=HeldDies) ++bad;                                // it was not on when it ended: that says nothing, and what was before counts as before
                }
                ++courses;
            }
            assert(courses==6561 && left>300);
            offWished=0;next();
            disk.erase(Driver::offFile);broken=true;assert(n.d.offNote('?',300)==OffState::NoNote);broken=false;next();
            // A line when something changes, and every minute while it is on.
            OffState o;n.d.offMark=0;
            const unsigned had=n.d.journal.lines,from=surface6::upMs;
            n.d.offSay(o);n.d.offSay(o);assert(n.d.journal.lines==had);
            o.state=OffState::On;o.us=300;n.d.offSay(o);n.d.offSay(o);assert(n.d.journal.lines==had+3 && OffNote::wakeMost==55);      // three lines each time
            surface6::upMs+=59999;n.d.offSay(o);assert(n.d.journal.lines==had+3);surface6::upMs+=1;n.d.offSay(o);assert(n.d.journal.lines==had+6);
            // Every ten minutes once the first file of the journal is full.
            n.d.isLater=true;surface6::upMs+=599999;n.d.offSay(o);assert(n.d.journal.lines==had+6);surface6::upMs+=1;n.d.offSay(o);assert(n.d.journal.lines==had+9);n.d.isLater=false;
            o.state=OffState::Ended;o.why=OffState::Hung;o.us=0;n.d.offSay(o);surface6::upMs+=70000;n.d.offSay(o);assert(n.d.journal.lines==had+12);
            surface6::upMs=from;
            // The desktop goes and comes back, or the machine goes down behind it: that is no end without a word.
            assert(!n.d.offNote('?',300));
            o.state=OffState::On;o.us=300;n.d.seated=true;n.d.offSay(o);assert(disk[Driver::offFile][0]=='?');
            n.d.seated=false;n.d.offSay(o);assert(disk[Driver::offFile][0]=='+');
            n.d.seated=true;n.d.offSay(o);assert(disk[Driver::offFile][0]=='?');
            // Held on, and the desktop goes: that is an end in order too, in a start of the second kind as well. Nothing is written twice.
            n.d.offWord={1,true};n.d.offMark=0;assert(!n.d.offNote('?',300) && !n.d.offNote('+',0) && disk[Driver::offFile][0]=='1');
            o.us=0;o.state=OffState::Not;n.d.offSay(o);assert(disk[Driver::offFile][0]=='1');
            n.d.seated=false;n.d.offSay(o);assert(disk[Driver::offFile][0]=='+');
            const unsigned wrote=n.d.journal.lines;n.d.offSay(o);assert(n.d.journal.lines==wrote);
            n.d.offWord={};n.d.offMark=0;
        }
        disk.erase(Driver::offFile);
    }
    {
        Boot s;turnip::now.served=true;
        assert(s.d.guarded && s.note()=="a+p9t0c9" && s.level==3);
        GpuNote::say(1,1,1,1);s.d.turnipNote();assert(GpuNote::mhz==1);        // nothing is told before there is a clock
        s.run(1,0,0);assert(GpuNote::mhz==572 && GpuNote::heat==-1);          // and no temperature before one was taken
        s.run(100,0,0);s.run(100,60);
        assert(s.level==9 && s.note()=="a+p9t0c9" && !s.d.ladder.trying);
        // What is told is what the GPU has been set to, what it has done, and how warm it is; a reading that cannot be trusted is none.
        assert(GpuNote::mhz==1350 && GpuNote::top==1350 && GpuNote::busy==turnip::now.busyUs && GpuNote::heat==450);
        // A limit by root holds under a full load, gives way to what the temperature allows, and is gone when it is taken back. Nothing is written for it.
        const std::string kept=s.note();
        for (const unsigned most:{4u,6u,1u}) {mostWish=most;s.run(3000,60);assert(s.level==most && GpuNote::top==Votes::points[most-1].khz/1000 && s.note()==kept);}
        mostWish=6;Driver::celsius=Heat::none;s.run(100,60);assert(s.level==3);Driver::celsius=450;
        mostWish=9;s.run(3000,60);assert(s.level==9 && GpuNote::top==1350 && s.note()==kept && !s.d.ladder.trying);
        // The performance mode, as whoever asks for it leaves it in Shared, and the charger.
        {
            static surface6::Shared all{};
            auto *const before=surface6::shared;
            surface6::shared=&all;
            all.power(true,80,0,1);
            s.run(3000,60);assert(s.level==9 && s.d.governor.mode==0);
            surface6::Shared::store(all.wantedMode,1);s.run(100,60);assert(s.level==3 && GpuNote::top==572);      // saver
            s.run(3000,0,0);assert(s.level==1);
            surface6::Shared::store(all.wantedMode,2);s.run(3000,6);assert(s.level==9 && GpuNote::top==1350);      // performance: 6 % of work are enough
            all.power(false,80,9000,2);s.run(3000,6);assert(s.level==1 && s.d.governor.mode==0);                 // from the battery it is balanced
            all.power(true,80,0,3);s.run(3000,6);assert(s.level==9 && s.d.governor.mode==2);                     // and performance again with the charger
            surface6::Shared::store(all.wantedMode,1);Driver::celsius=Heat::none;s.run(100,60);assert(s.level==3);Driver::celsius=450;
            surface6::Shared::store(all.wantedMode,0);s.run(3000,60);assert(s.level==9 && s.note()==kept && !s.d.ladder.trying);
            surface6::shared=before;
        }
        Driver::celsius=Heat::none;s.run(100,60);assert(GpuNote::heat==-1 && GpuNote::mhz==572);
        Driver::celsius=450;s.run(3000,0,0);assert(GpuNote::heat==450 && GpuNote::mhz==310 && GpuNote::busy==turnip::now.busyUs);
        s.d.turnipCool(s,false);assert(!GpuNote::mhz && !GpuNote::busy && GpuNote::heat==-1);
    }
    // A volume whose starts so far have proven no row above 572 MHz.
    const std::map<std::string,std::string> surface{{Driver::note,"a+p3t0c9"}};
    disk=surface;
    {
        Boot s;
        assert(s.d.guarded && s.note()=="a+p3t9c9" && s.level==3 && !s.votes);
        // Nobody there and nothing to do: the lowest row, and nothing is proven by that.
        s.run(200,0,0);
        assert(s.level==1 && s.votes==1 && !s.log->stats.v[Stats::VoteFails]);
        turnip::now.served=true;
        // A desktop that draws: the highest row within a window, and held for a while between two frames.
        s.run(100,60);
        assert(s.level==9 && s.votes==2 && s.log->stats.v[Stats::Level]==9);
        Driver::looks=0;
        s.run(1000,0,0);
        assert(s.level==9 && s.votes==2 && Driver::looks==20);        // twenty times a second
        s.run(1000,0,0);
        assert(s.level==1 && s.votes==3);
        // A little work now and then: a low row that keeps the GPU less than half busy.
        s.run(500,10,20);
        assert(s.level==1 && s.votes==3);
        // Hot: down by the table, and not up again before it is cooler by three degrees.
        s.run(100,60);
        assert(s.level==9);
        Driver::celsius=700;s.run(100,60);assert(s.level==7);
        Driver::celsius=665;s.run(100,60);assert(s.level==7);
        Driver::celsius=640;s.run(100,60);assert(s.level==8);
        Driver::celsius=450;s.run(100,60);assert(s.level==9 && s.log->stats.v[Stats::MostHeat]==700);
        assert(s.note()=="a+p3t9c9");
        // Two minutes of a desktop that keeps the GPU 60 percent busy prove nothing. A second without a pause does, behind that.
        s.run(120000,60);
        assert(s.level==9 && s.note()=="a+p3t9c9" && s.d.ladder.busyMs>=Ladder::prove && !s.d.ladder.fullMs);
        s.run(1000,100);
        assert(s.level==9 && s.note()=="a+p9t0c9" && !s.d.ladder.trying);
        // The end of the system: WindowServer leaves first. Nothing is being tried any more, and nothing changes.
        turnip::now.served=false;s.run(100,0,0);
        assert(s.note()=="a+p9t0c9");
        s.d.turnipCool(s,false);
        assert(s.level==3 && s.note()=="a+p9t0c9");
        // The next start has 1350 MHz from its first work on.
        Boot next;turnip::now.served=true;
        next.run(100,0,0);next.run(100,60);
        assert(next.level==9 && next.note()=="a+p9t0c9");
        // A program that hangs the GPU there does not take a proven row away.
        next.d.turnipCool(next,true);
        assert(next.note()=="a+p9t0c9" && next.level==9);
    }
    // Hung while the row is being tried: the note has the row below from then on, and the next start keeps to it.
    disk=surface;
    {
        Boot s;turnip::now.served=true;
        s.run(200,0,0);s.run(5000,60);
        assert(s.level==9 && s.note()=="a+p3t9c9");
        s.d.turnipCool(s,true);
        assert(s.note()=="a+p3t0c8");
        Boot next;turnip::now.served=true;
        next.run(100,0,0);next.run(500,60);
        assert(next.level==8 && next.note()=="a+p3t8c8");
    }
    // 27.3-0.8.2: hung while it is being tried, and brought back. The GPU runs at the row of every start, and the governor goes on from there, to
    // the row below. A proven one stays, whatever a program does.
    for (const bool proven:{false,true}) {
        disk=surface;
        if (proven) disk[Driver::note]="a+p9t0c9";
        Boot s;turnip::now.served=true;
        s.run(200,0,0);s.run(5000,60);
        assert(s.level==9 && s.note()==(proven ? "a+p9t0c9":"a+p3t9c9"));
        s.level=3;s.d.tuneFailed=1;
        s.d.turnipAnew();
        assert(s.d.governor.level==3 && s.log->stats.v[Stats::Level]==3 && s.note()==(proven ? "a+p9t0c9":"a+p3t0c8"));
        s.run(5000,60);
        assert(s.level==(proven ? 9u:8u));
    }
    // Reset while it is being tried: nobody could write anything, and the next start knows by the mark.
    disk=surface;
    {
        {Boot s;turnip::now.served=true;s.run(200,0,0);s.run(5000,60);assert(s.level==9);}
        {Boot next;turnip::now.served=true;
         assert(next.note()=="a+p3t8c8");
         next.run(100,0,0);next.run(500,60);
         assert(next.level==8);}
        // And reset again: 1070 MHz, which holds.
        Boot held;turnip::now.served=true;
        held.run(100,0,0);held.run(500,60);
        assert(held.level==7 && held.note()=="a+p3t7c7");
        held.run(25000,100);
        assert(held.level==7 && held.note()=="a+p7t0c7");
        Boot after;turnip::now.served=true;
        after.run(100,0,0);after.run(500,60);
        assert(after.level==7 && after.note()=="a+p7t0c7");
    }
    // Hung at a row below the one being tried: that says nothing about it.
    disk=surface;
    {
        Boot s;turnip::now.served=true;
        Driver::celsius=720;s.run(200,0,0);s.run(500,60);
        assert(s.level==6);                             // 72 C is at the edge of row 7, which wants three degrees less at first
        s.d.turnipCool(s,true);
        assert(s.note()=="a+p3t9c9");
        Driver::celsius=450;
    }
    // Switched off before it is proven: 572 MHz until the power goes, and the next start tries again.
    disk=surface;
    {
        Boot s;turnip::now.served=true;
        s.run(200,0,0);s.run(5000,60);
        turnip::now.served=false;s.run(100,60);
        assert(s.note()=="a+p3t0c9");
        s.run(200,60);
        assert(s.level==3);
        // It was only WindowServer: the mark is on the disk again before the row.
        broken=true;turnip::now.served=true;s.run(200,60);
        assert(s.level==3 && s.note()=="a+p3t0c9");
        turnip::now.served=false;s.run(100,60);broken=false;
        turnip::now.served=true;s.run(200,60);
        assert(s.level==9 && s.note()=="a+p3t9c9");
        turnip::now.served=false;s.run(100,60);
        Boot next;turnip::now.served=true;
        next.run(100,0,0);next.run(500,60);
        assert(next.level==9 && next.note()=="a+p3t9c9");
    }
    // The firmware refuses a row: the GPU stays where it is, and nobody asks again.
    disk=surface;
    {
        Boot s;turnip::now.served=true;
        s.refuseFrom=9;
        s.run(200,0,0);s.run(500,60);
        const unsigned asked=s.votes;
        s.run(500,60);
        assert(s.level==1 && s.votes==asked && s.log->stats.v[Stats::VoteFails]==1 && s.note()=="a+p3t0c8");
    }
    // Without the adaptive clock, without a volume, without a reading of the sensors: 572 MHz at most.
    for (const unsigned what:{0u,1u,2u,3u}) {
        disk=surface;
        broken=what==1;surface6::Aoss::refuse=what==2;Driver::celsius=what==3 ? int(Heat::none):450;
        Boot s(what!=0);turnip::now.served=true;
        s.run(200,0,0);s.run(500,60);
        assert(s.level==3 && s.d.top()==(what==3 ? 9u:3u));
        broken=false;surface6::Aoss::refuse=0;Driver::celsius=450;
    }
    // No note is there: 572 MHz until the adaptive clock is known to work, then the highest row.
    disk.clear();
    {
        Boot s;turnip::now.served=true;
        assert(s.note()=="a?p3t0c9");
        s.run(200,0,0);s.run(1000,60);
        assert(s.level==3);
        s.run(34000,60);
        assert(s.level==9 && s.note()=="a+p3t9c9");
    }
    // The time in use wraps, and so does the clock.
    disk=surface;
    {
        Driver::clock=~0u-150000;
        Boot s;turnip::now={~0u-20000,~0u-5,true};
        s.run(60,0,0);s.run(300,60);
        assert(s.level==9 && s.log->stats.v[Stats::LevelMs]+s.log->stats.v[Stats::LevelMs+2]+s.log->stats.v[Stats::LevelMs+8]<=360);
    }
    printf("PASS the GPU's clock: load, heat, the highest row first, proven by a full load, a hang, two resets, a refusal\n");
}

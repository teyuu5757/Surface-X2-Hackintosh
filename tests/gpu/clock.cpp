// SPDX-License-Identifier: MIT
// The governor (drivers/gpu/GpuDriver.h, turnipTune and turnipCool) over a stand-in for the core, the GPU's sensors and
// the volume. The functions themselves are the driver's: test_gpu.py takes them out of GpuDriver.h and puts them into driver.inc.
#define SURFACE_M7 1
#define M6_TABLET 1
#include "../../drivers/display/SurfaceScanout.h"
#include "../../drivers/gpu/GpuTrial.h"
#include "../../drivers/gpu/GpuScale.h"
#include "../../drivers/gpu/GpuLadder.h"
#include "../../drivers/gpu/RingTrial.h"
#include "../../platform/Shared.h"
#include <cassert>
#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <map>
#include <memory>
#include <string>
using namespace m7;
namespace turnip {
static Load now;
static uint32_t switches;
Load load() {return now;}
uint32_t switched() {return switches;}
}
static std::map<std::string,std::string> disk;
static bool broken;
namespace surface6 {
Shared *shared;
static unsigned uptimeMs() {return 0;}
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
struct Aoss {static unsigned refuse;unsigned reached=0,steps=0;unsigned send(const char *) {return refuse;}};
unsigned Aoss::refuse;
}
static void IOSleep(unsigned) {}
struct Driver {
    static constexpr unsigned page=4096;
    static unsigned clock;
    static int celsius;
    static unsigned ticks() {return clock;}
    static unsigned looks;
    static int temperature() {++looks;return celsius;}
    struct {void line(const char *,...) {} void flush() {}} journal;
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
            turnip::now.busyUs+=share*10;
            if (jobs && i%(1000/jobs)==0) ++turnip::now.jobs;
            d.turnipTune(*this);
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
int main() {
    rings();
    // As the Surface's volume has it: the version before has proven 1350 MHz under a full load, and this one goes on from there.
    disk={{Driver::before,"a+p9t0c9"}};
    {
        Boot s;turnip::now.served=true;
        assert(s.d.guarded && s.note()=="a+p9t0c9" && s.level==3);
        s.run(100,0,0);s.run(100,60);
        assert(s.level==9 && s.note()=="a+p9t0c9" && !s.d.ladder.trying);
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

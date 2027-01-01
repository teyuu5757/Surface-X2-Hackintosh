// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The CPU's levels by load, temperature and power (CpuScale.h, platform/Shared.h).
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include "../../drivers/cpu/CpuScale.h"
using namespace surface6;

// Levels like the ones of the Surface's second cluster: 354 MHz at the bottom, 3432 at 13, 4032 at 17 (27.3-0.0.3).
static unsigned khz[18];
struct Plant {
    CpuGovernor g;PowerLimit p;unsigned now=1000,changes=0;
    Plant() {g.table(18,khz,13);}
    // WORK: MHz that the busiest core needs; CORES of them do as much each. Returns the clock after MS milliseconds.
    unsigned run(unsigned work,unsigned ms,bool frames=false,unsigned cores=1) {
        for (unsigned t=0;t<ms;t+=8) {
            now+=8;
            const unsigned have=g.mhz[g.at],busy=work>=have ? 100:work*100/have,want=g.next(busy,busy*cores,frames,p,now);
            assert(want<g.count);
            if (want!=g.at) {g.at=want;++changes;}
        }
        return g.mhz[g.at];
    }
};
int main() {
    for (unsigned i=0;i<14;i++) khz[i]=354000+i*236770;
    for (unsigned i=14;i<18;i++) khz[i]=khz[13]+(i-13)*150000;
    {
        Plant a;
        assert(a.g.mhz[a.g.at]==3432);
        // Nothing to do: down to the floor, not to the bottom; a little work changes nothing.
        const unsigned low=a.run(20,1000);assert(low>=900 && low<1200);
        a.changes=0;a.run(200,5000);assert(!a.changes);
        // All that there is, in two looks at most, and it stays there.
        assert(a.run(5000,16)==4032);a.changes=0;a.run(5000,5000);assert(!a.changes);
        // A load in the middle gets about a quarter more than it needs, and does not swing.
        const unsigned mid=a.run(1600,3000);assert(mid>=2000 && mid<2400);
        a.changes=0;a.run(1600,10000);assert(a.changes<=1);
        // Not down between two bursts 50 ms apart.
        a.run(5000,100);a.changes=0;
        for (unsigned i=0;i<20;i++) {a.run(5000,24);a.run(0,56);}
        assert(!a.changes);
        assert(a.run(0,300)<1200);
        // While frames are shown never below 3 GHz nor below the level of the start, on the mains.
        assert(a.run(0,50,true)>=3432 && a.run(0,3000,true)==3432);
    }
    {
        // 27.3-0.2.8: programs that wait for the disk, 8000 requests a second one after the other and no core busy for long: not below what frames
        // get. It ends soon after, and what the system writes now and then, some every second or a few at once, changes nothing.
        Plant a;DiskWatch d;unsigned asked=77;
        const auto run=[&](unsigned eachTick,unsigned ms) {
            unsigned least=~0u;
            for (unsigned t=0;t<ms;t+=8) {asked+=eachTick;const unsigned got=a.run(150,8,d.look(asked,a.now));if (got<least) least=got;}
            return least;
        };
        (void)d.look(asked,a.now);a.run(0,1000);
        assert(run(0,500)<1200);
        assert(run(64,24)>900 && run(64,3000)>=3432);
        assert(run(0,600)<1200 && a.g.mhz[a.g.at]<1200);
        for (unsigned i=0;i<20;i++) {assert(run(1,8)<1200 && run(0,992)<1200);assert(run(3,8)<1200 && run(0,992)<1200);}
        // The counter goes round.
        asked=~0u-10;(void)d.look(asked,a.now);a.run(0,400);assert(run(64,2000)>900 && a.g.mhz[a.g.at]>=3432);
    }
    {
        // 27.3-0.9.8: two or more that take turns. They have one core's worth of work whatever the clock is, 95 percent with the pauses between.
        for (unsigned cores=2;cores<=6;cores++) for (int battery=0;battery<2;battery++) {
            Plant a;if (battery) a.p.mode=PowerLimit::Battery;
            a.run(0,1000);assert(a.g.mhz[a.g.at]<1200);
            const auto turns=[&](unsigned all,unsigned ms) {
                for (unsigned t=0;t<ms;t+=8) {a.now+=8;const unsigned want=a.g.next(all/cores,all,false,a.p,a.now);if (want!=a.g.at) {a.g.at=want;++a.changes;}}
                return a.g.mhz[a.g.at];
            };
            const unsigned goal=battery ? 2200:3432,got=turns(95,16);
            assert(got>=goal && got<goal+300);a.changes=0;assert(turns(95,5000)==got && !a.changes);
            // It ends 100 ms after they do.
            assert(a.run(0,300)<1200);
        }
        // A little here and there is not that: six cores with 60 MHz each.
        Plant a;a.run(60,1000,false,6);assert(a.g.mhz[a.g.at]<1200);
        // Two halves of a core need no more than what they do together, and it does not swing.
        const unsigned at=a.run(600,3000,false,2);assert(at>=1500 && at<2400);a.changes=0;a.run(600,5000,false,2);assert(!a.changes);
        // Never above what frames get by this alone, and one core that needs more still gets it.
        assert(a.run(1500,3000,false,6)<=3432 && a.run(5000,16,false,6)==4032);
    }
    // Every steady load ends at a level that carries it, and stays.
    for (unsigned work=0;work<=4000;work+=25) {
        Plant a;const unsigned at=a.run(work,4000);
        assert(at>=work || at==4032);
        a.changes=0;a.run(work,4000);assert(a.changes<=2);
    }
    {
        // Heat: held down step by step, faster above 100 C, never below 1 GHz, back only below 85 C.
        Plant a;a.run(5000,100);
        for (unsigned i=0;i<3;i++) a.g.heat(930);
        assert(a.g.cap==14 && a.run(5000,16)==khz[14]/1000);
        a.g.heat(1010);assert(a.g.cap==10);
        for (unsigned i=0;i<20;i++) a.g.heat(1050);
        const unsigned cold=a.run(5000,16,true);assert(cold>=1000 && cold<1300);
        a.g.heat(880);a.g.heat(860);assert(a.run(5000,16)==cold);
        for (unsigned i=0;i<40;i++) a.g.heat(700);
        assert(a.run(5000,16)==4032);
        // No reading: not above 3 GHz.
        a.g.heat(Tsens::none);assert(a.run(5000,16)<=3000);
    }
    {
        // The battery, a nearly empty one, and the budget.
        // As it is: the same on the battery as on the mains, however empty and whatever flows out of it.
        Shared t{};Plant same;
        for (unsigned i=1;i<9;i++) {
            t.power(false,i<5 ? 80:5,45000,i);same.p.look(&t);
            assert(same.p.mode==PowerLimit::Mains && !same.p.steps && same.p.supply==(i<5 ? PowerLimit::Battery:PowerLimit::Low));
            assert(same.run(5000,16)==4032 && same.run(0,3000,true)==3432);
        }
        // The limits, should they be wanted again.
        Shared s{};Plant a;a.p.limited=true;
        a.p.look(&s);assert(a.p.mode==PowerLimit::Mains);   // nothing is known yet
        s.power(false,80,12000,100);a.p.look(&s);
        assert(a.p.mode==PowerLimit::Battery && a.run(5000,16)<=3000 && a.run(0,3000,true)>=2200 && a.run(0,1000,true)<2600);
        for (unsigned i=0;i<9;i++) {s.power(false,80,40000,200+i);a.p.look(&s);a.p.look(&s);}
        assert(a.p.steps==PowerLimit::mostSteps && a.run(5000,16,true)<=1500 && a.run(5000,16)>=1000);
        for (unsigned i=0;i<9;i++) {s.power(false,80,10000,300+i);a.p.look(&s);}
        assert(!a.p.steps && a.run(5000,16)>2700);
        s.power(false,15,10000,400);a.p.look(&s);assert(a.p.mode==PowerLimit::Low && a.run(5000,16)<=2000);
        s.power(true,15,0,500);a.p.look(&s);assert(a.p.mode==PowerLimit::Mains && a.run(5000,16)==4032);
        a.p.look(nullptr);assert(a.p.mode==PowerLimit::Mains);
    }
    {
        // Frames: two close together, not a clock that redraws once a second.
        FrameWatch f;unsigned n=0,t=1000;
        for (unsigned i=0;i<10;i++) {++n;t+=1000;assert(!f.look(n,t) && !f.look(n,t+50));}
        ++n;t+=2000;f.look(n,t);++n;t+=16;assert(f.look(n,t) && f.look(n,t+200) && !f.look(n,t+400));
    }
    {   // What debug.surface_heat gives: the hotter group, whatever is known, and never a -1 that is a temperature.
        const int none[2]={Tsens::none,Tsens::none},one[2]={Tsens::none,431},both[2]={655,431},cold[2]={-1,-37};
        assert(Tsens::shown(none,2)==-1 && Tsens::shown(one,2)==431 && Tsens::shown(both,2)==655 && Tsens::shown(cold,2)==0);
    }
    puts("PASS the CPU's levels: up at once, down after a while, held by heat, battery and budget, 161 steady loads carried");
}

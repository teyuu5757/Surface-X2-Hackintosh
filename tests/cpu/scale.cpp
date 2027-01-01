// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The CPU's levels by load, temperature and power (CpuScale.h, platform/Shared.h).
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <initializer_list>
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
        // debug.surface_calm. A film: the busiest core uses 350 MHz, all together 650, and frames are shown. Without it both groups stay where the start had them.
        const auto film=[](Plant &a,unsigned ms,bool steady,unsigned work=350,unsigned all=650) {
            unsigned least=~0u;
            for (unsigned t=0;t<ms;t+=8) {
                a.now+=8;
                const unsigned have=a.g.mhz[a.g.at],want=a.g.next(work*100/have,all*100/have,true,a.p,a.now,steady);
                if (want!=a.g.at) {a.g.at=want;++a.changes;}
                if (a.g.mhz[a.g.at]<least) least=a.g.mhz[a.g.at];
            }
            return least;
        };
        Plant a;
        assert(film(a,20000,false)==3432);
        a.changes=0;assert(film(a,2900,true)==3432 && !a.changes);
        const unsigned low=(film(a,1000,true),a.g.mhz[a.g.at]);
        assert(low>=2200 && low<2500 && a.changes==1);
        a.changes=0;film(a,60000,true);assert(!a.changes);
        // More to do: up with the very next look, and three seconds more before it is calm again.
        film(a,8,true,1900,1900);assert(a.g.mhz[a.g.at]>=3432);
        a.changes=0;film(a,2900,true);assert(!a.changes);film(a,1000,true);assert(a.g.mhz[a.g.at]==low);
        // A core that works for 3 ms without a rest: what frames get, at once. Again soon after: twice as long until the next time, then four times.
        assert(a.g.slow(a.p));a.g.at=a.g.quick(a.p,a.now);assert(a.g.mhz[a.g.at]>=3432 && !a.g.calm.on);
        film(a,5600,true);assert(a.g.mhz[a.g.at]>=3432);film(a,1000,true);assert(a.g.mhz[a.g.at]==low);
        a.g.at=a.g.quick(a.p,a.now);film(a,11500,true);assert(a.g.mhz[a.g.at]>=3432);film(a,1500,true);assert(a.g.mhz[a.g.at]==low);
        for (unsigned i=0;i<9;i++) {a.g.at=a.g.quick(a.p,a.now);film(a,49000,true);assert(a.g.mhz[a.g.at]==low && a.g.calm.wait<=48000);a.now+=0;}
        // Undisturbed for ten seconds it is three again.
        film(a,11000,true);a.g.at=a.g.quick(a.p,a.now);film(a,3500,true);assert(a.g.mhz[a.g.at]==low);
        // Work that grows slowly leaves it by the mean, and so does much work in small pieces.
        film(a,2000,true,1000,1000);assert(a.g.mhz[a.g.at]>=3432);
        {Plant b;film(b,30000,true,700,2000);assert(b.g.mhz[b.g.at]>=3432 && !b.g.calm.on);}
        // Short peaks of a single look below SUDDEN do not end it.
        {Plant b;film(b,5000,true);b.changes=0;for (unsigned i=0;i<100;i++) {film(b,8,true,1400,1400);film(b,120,true,200,300);}assert(!b.changes);}
        // No frames: the floor of a quiet machine, as ever; frames again begin to count anew, and that was no disturbance.
        {Plant b;film(b,5000,true);assert(b.run(20,1000)<1200 && b.g.calm.wait==3000);film(b,2500,true);assert(b.g.mhz[b.g.at]==3432);}
        // Off while it is calm: back at the next look. On the battery, in the saver and in performance it is never on.
        {Plant b;film(b,5000,true);film(b,8,false);assert(b.g.mhz[b.g.at]==3432);}
        {Plant b;b.p.mode=PowerLimit::Battery;film(b,9000,true);assert(!b.g.calm.on);}
        for (const unsigned mode:{unsigned(Shared::Saver),unsigned(Shared::Performance)}) {Plant b;b.g.at=b.g.turn(mode,false,b.p,b.now);film(b,9000,true);assert(!b.g.calm.on);}
        // Hot: the limit counts.
        {Plant b;film(b,5000,true);b.g.cap=2;film(b,8,true);assert(b.g.at==2);}
    }
    {
        // Off it is the rule as it was, whatever comes: in two million looks, with and without the new argument.
        Plant one,two;unsigned seed=7;
        const auto random=[&](unsigned n) {seed=seed*1103515245u+12345u;return (seed>>8)%n;};
        for (unsigned i=0;i<2000000;i++) {
            const unsigned busy=random(101),together=busy+random(300),wait=1+random(40);const bool frames=random(3);
            one.now+=wait;two.now+=wait;
            if (!random(50)) {const unsigned a=one.g.quick(one.p,one.now),b=two.g.quick(two.p,two.now);assert(a==b);one.g.at=a;two.g.at=b;}
            const unsigned a=one.g.next(busy,together,frames,one.p,one.now),b=two.g.next(busy,together,frames,two.p,two.now,false);
            assert(a==b && !two.g.calm.on && one.g.wish==two.g.wish && one.g.since==two.g.since);
            one.g.at=a;two.g.at=b;
        }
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
    {
        // 27.3-1.0.21, the modes. Three quarters of a core: performance gives the top, the others what carries it. A core that stops: how long its level stays.
        const auto mode=[](unsigned m) {Plant a;a.g.at=a.g.turn(m,false,a.p,a.now);return a;};
        for (unsigned m=0;m<Shared::Modes;m++) {
            Plant a=mode(m);a.run(0,4000);
            const unsigned low=a.g.mhz[a.g.at],some=a.run(low*3/4,8);
            assert(m==2 ? low>=1800 && some==4032:low<1200 && some==low);
            const unsigned top=a.run(5000,40);assert(m==1 ? top<=2920 && top>2600:top==4032);
            const unsigned held=m==2 ? 1000:100;
            assert(a.run(0,held-24)==top && a.run(0,48)==low);
            // With frames: never below what they get, and longer.
            a.run(5000,40,true);
            const unsigned heldShown=m==0 ? 300:m==1 ? 100:1500,floor=a.run(0,heldShown+24,true);
            assert(m==1 ? floor>=2200 && floor<2600:floor==3432);
            a.run(5000,40,true);assert(a.run(0,heldShown-24,true)==top);
            // After a pause: as much as frames get, or all at once.
            a.run(0,4000);assert(a.g.slow(a.p));
            const unsigned woken=a.g.mhz[a.g.quick(a.p,a.now)];assert(woken==(m==2 ? 4032:floor));
        }
        // To each from each, in the middle of much work and of little: at once within what the new one allows, and a cluster that rests stays at the bottom whatever is said of it.
        for (unsigned from=0;from<Shared::Modes;from++) for (unsigned to=0;to<Shared::Modes;to++) for (unsigned work:{0u,1500u,5000u}) for (int rest=0;rest<2;rest++) {
            Plant a=mode(from);
            if (rest) a.g.at=a.g.turn(from,true,a.p,a.now);
            a.run(work,2000,true);if (rest) assert(!a.g.at && !a.g.slow(a.p) && !a.g.quick(a.p,a.now));
            const unsigned before=a.g.at,got=a.g.turn(to,false,a.p,a.now);
            assert(a.g.mhz[got]<=(to==1 ? 2920u:4032u) && (rest ? a.g.mhz[got]>=2200:got==before || to==1));
            a.g.at=got;Plant b=mode(to);assert(a.run(work,4000,true)==b.run(work,4000,true));
        }
        // Heat comes before every mode, and a number that is none is the first.
        for (unsigned m=0;m<Shared::Modes;m++) {Plant a=mode(m);a.run(5000,100);for (unsigned i=0;i<30;i++) a.g.heat(1050);const unsigned cold=a.run(5000,16,true);assert(cold>=1000 && cold<1300 && a.g.quick(a.p,a.now)==a.g.at);}
        Plant a=mode(7);assert(!a.g.mode);
    }
    puts("PASS the CPU's levels: up at once, down after a while, held by heat, battery and budget, 161 steady loads carried");
}

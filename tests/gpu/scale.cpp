// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The GPU's frequency by load and temperature (GpuScale.h).
#undef NDEBUG
#include <cassert>
#include <cstdint>
#include <cstdio>
#include "../../drivers/gpu/GpuScale.h"
using namespace m7;

int main() {
    constexpr unsigned khz[]={0,310000,410000,572000,760000,820000,915000};
    // Control words as the survey of the A16 read them: enabled, sensors 0 to 15, real temperatures.
    const unsigned on=1u|0x7fff8u|1u<<21;
    assert(Heat::known(0x30020000) && Heat::known(0x20080000) && !Heat::known(~0u) && !Heat::known(0) && !Heat::known(0x10040000));
    assert(Heat::decode(on,1,1u<<21|455)==455 && Heat::decode(on,14,1u<<21|(4096-55))==-55);
    assert(Heat::decode(on,1,455)==Heat::none);                 // not valid
    assert(Heat::decode(on&~1u,1,1u<<21|455)==Heat::none);      // controller off
    assert(Heat::decode(on|2,1,1u<<21|455)==Heat::none);        // in reset
    assert(Heat::decode(on&~(1u<<4),1,1u<<21|455)==Heat::none); // that sensor off
    assert(Heat::decode(on&~(1u<<21),1,1u<<21|455)==Heat::none);
    assert(Heat::decode(on,1,1u<<21|1999)==Heat::none && Heat::decode(on,1,~0u)==Heat::none && Heat::decode(~0u,1,1u<<21|455)==Heat::none);
    Governor g;
    unsigned now=0xfff00000;    // The clock goes around during the test.
    const auto run=[&](unsigned percent,int heat,unsigned windows=1) {
        for (unsigned i=0;i<windows;i++) {now+=60000;g.level=g.next(600*percent,60000,now,heat,6,khz);}
        return g.level;
    };
    assert(g.level==3);
    // Nothing known of the temperature: never above what rc21 ran, whatever the load.
    assert(run(90,Heat::none,50)==3);
    // Cool and busy: the top in one window, held through the pauses of a drag, then down.
    assert(run(40,450)==6 && run(0,450,24)==6 && run(0,450,2)==1);
    // A little work at the lowest row stays there, a frame brings the top back.
    assert(run(10,450,10)==1 && run(15,450)==6);
    // Light work after the hold: 14 % of 915 MHz wants 257 MHz, 14 % of 310 MHz less.
    assert(run(14,450,26)==1);
    // Each step of the temperature, and none back up before it is 3 degrees cooler.
    const int up[]={740,751,801,851,901,951};const unsigned rows[]={6,5,4,3,2,1};
    for (unsigned i=0;i<6;i++) assert(run(60,up[i])==rows[i]);
    assert(run(60,930)==1 && run(60,919)==2 && run(60,871)==2 && run(60,869)==3 && run(60,721)==5 && run(60,719)==6);
    // 27.3-0.0.4: the three rows above, each only when it is cooler still.
    {
        constexpr unsigned all[]={0,310000,410000,572000,760000,820000,915000,1070000,1185000,1350000};
        const int warm[]={620,661,691,721,751};const unsigned row[]={9,8,7,6,5};
        Governor n;for (unsigned i=0;i<5;i++) {now+=60000;n.level=n.next(50000,60000,now,warm[i],9,all);assert(n.level==row[i]);}
        now+=60000;assert(n.next(50000,60000,now,629,9,all)==9 && n.next(50000,60000,now,400,6,all)==6);
    }
    // The sensor goes away while hot: the safe row; back again, by its own temperature.
    assert(run(60,960)==1 && run(60,Heat::none)==3 && run(60,960)==1 && run(60,400)==6);
    // Fewer rows in the table, none at all, an empty window.
    assert(g.next(60000,60000,now,400,3,khz)==3 && g.next(60000,60000,now,400,0,khz)==g.level && g.next(5,0,now,400,6,khz)==g.level);
    // More busy than time went by.
    assert(g.next(90000,60000,now,400,6,khz)==6);
    // rc23: capped at the row the Surface has run for hours, held there by a submission that does not end
    // (rc22 saw a hung GPU as an idle one), down again when there is none.
    Governor h;
    unsigned ended=0xfffffff0,begun=now+1000;
    for (unsigned i=0;i<100;i++) {
        const unsigned before=Governor::worked(ended,begun,now);now+=60000;
        h.level=h.next(int(Governor::worked(ended,begun,now)-before)>0 ? Governor::worked(ended,begun,now)-before:0,60000,now,400,Governor::trusted,khz);
        assert(h.level==3);
    }
    assert(Governor::worked(500,0,now)==500 && Governor::worked(500,now+5,now)==500 && Governor::worked(500,now-40,now)==540);
    for (unsigned i=0;i<30;i++) {now+=60000;h.level=h.next(0,60000,now,400,Governor::trusted,khz);}
    assert(h.level==1);
    {
        // 27.3-0.10.18: work after a pause does not wait for the window's end; a small picture alone does not count, nor what is held already.
        constexpr unsigned all[]={0,310000,410000,572000,760000,820000,915000,1070000,1185000,1350000};
        Governor r;
        for (unsigned i=0;i<30;i++) {now+=50000;r.level=r.next(0,50000,now,400,9,all);}
        assert(r.level==1 && !r.held && !r.roused(4999,9) && r.roused(5000,9) && !r.roused(5000,1));
        now+=40000;
        assert((r.level=r.next(5000,40000,now,400,9,all,true))==9 && r.held && !r.roused(50000,9));
        for (unsigned i=0;i<28;i++) {now+=50000;assert((r.level=r.next(0,50000,now,400,9,all))==9);}      // as long as after any other work
        for (unsigned i=0;i<4;i++) {now+=50000;r.level=r.next(0,50000,now,400,9,all);}
        assert(r.level==1 && r.roused(9000,9));
        // Too hot for more, or nothing known of the temperature.
        assert((r.level=r.next(5000,40000,now,955,9,all,true))==1 && (r.held=false,!r.roused(9000,9)));
        assert(r.next(5000,40000,now,Heat::none,9,all,true)<=Governor::safe);
    }
    {   // A program's job after a rest: the highest row at once, and only for that window if there is no more.
        constexpr unsigned all[]={0,310000,410000,572000,760000,820000,915000,1070000,1185000,1350000};
        Governor r;
        const auto idle=[&](unsigned n) {for (unsigned i=0;i<n;i++) {now+=50000;r.level=r.next(0,50000,now,400,9,all);}};
        idle(30);
        assert(r.level==1 && !r.held && r.lifts(9) && !r.lifts(1));
        assert((r.level=r.next(0,20000,now,400,9,all,false,true))==9 && !r.held && !r.lifts(9));
        now+=50000;
        assert((r.level=r.next(2000,50000,now,400,9,all))<=2 && !r.held && r.lifts(9));       // 2 ms of work, and it falls
        // One of 2 ms every 300 ms: a sixth of the time at the highest row and not all of it.
        unsigned high=0;
        for (unsigned i=0;i<40;i++) {r.level=r.next(0,1000,now,400,9,all,false,true);high+=r.level==9;now+=50000;r.level=r.next(2000,50000,now,400,9,all);assert(r.level<=2);idle(5);}
        assert(high==40 && r.level==1);
        // Lifted just behind a look, with the job under way: still only for the window.
        assert((r.level=r.next(900,1000,now,400,9,all,false,true))==9 && !r.held);now+=50000;
        assert((r.level=r.next(2000,50000,now,400,9,all))<=2 && !r.held);idle(3);
        // One that goes on: it stays, and then for as long as ever.
        r.level=r.next(0,1000,now,400,9,all,false,true);now+=50000;
        assert((r.level=r.next(45000,50000,now,400,9,all))==9 && r.held && !r.lifts(9));
        for (unsigned i=0;i<29;i++) {now+=50000;assert((r.level=r.next(0,50000,now,400,9,all))==9);}
        idle(2);assert(r.level==1);
        // Heat and the proven rows hold it down as ever.
        assert(r.next(0,1000,now,955,9,all,false,true)==1 && r.next(0,1000,now+1,400,5,all,false,true)==5 && r.next(0,1000,now+2,Heat::none,9,all,false,true)<=Governor::safe);
    }
    {   // The performance modes. Balanced is the rule without any (above); the numbers of the others, and that none outlives its mode.
        constexpr unsigned all[]={0,310000,410000,572000,760000,820000,915000,1070000,1185000,1350000};
        unsigned now=1000000;
        const auto step=[&](Governor &r,unsigned us,bool rouse=false) {now+=50000;return r.level=r.next(us,50000,now,400,Governor::most(r.mode),all,rouse);};
        const auto rested=[&](unsigned mode) {Governor r;r.set(mode);for (unsigned i=0;i<200;i++) step(r,0);assert(r.level==1 && !r.held);return r;};
        assert(Governor::most(Governor::Balanced)==9 && Governor::most(Governor::Saver)==3 && Governor::most(Governor::Performance)==9);
        {Governor r;r.set(7);assert(r.mode==Governor::Balanced);r.set(Governor::Saver);assert(r.mode==Governor::Saver);}
        for (unsigned mode=0;mode<Governor::Modes;mode++) {
            Governor r=rested(mode);
            const Governor::Pace p=Governor::paces[mode];
            const unsigned top=Governor::most(mode);
            assert(!r.roused(p.soon-1,top) && r.roused(p.soon,top));
            assert(step(r,p.share*500-500)<top && !r.held);                 // a percent less than what holds
            assert(step(r,p.share*500)==top && r.held);
            unsigned windows=0;
            while (step(r,0)==top) assert(++windows<1000);
            assert(windows==p.hold/50000-1 && r.level==1);
            assert(r.next(50000,50000,now+=50000,955,top,all)==1);          // heat first, in every mode
        }
        // The saver keeps to 572 MHz under a full load, and performance is at the top for a desktop that works 6 % of the time, which balanced is not.
        Governor s=rested(Governor::Saver),b=rested(Governor::Balanced),p=rested(Governor::Performance);
        for (unsigned i=0;i<100;i++) assert(step(s,50000)==3);
        for (unsigned i=0;i<100;i++) {assert(step(b,3000)==1);now-=50000;assert(step(p,3000)==9);}
        // From performance to balanced (the charger is pulled): the hold of five seconds goes with the mode.
        p.set(Governor::Balanced);assert(step(p,0)==1 && !p.held);
        for (unsigned i=0;i<3;i++) step(s,50000);
        s.set(Governor::Balanced);assert(step(s,50000)==9);s.set(Governor::Saver);assert(step(s,50000)==3);
    }
    {   // debug.surface_gpu_desk. With a program at work, or off, it is the rule as it was, in every window.
        constexpr unsigned all[]={0,310000,410000,572000,760000,820000,915000,1070000,1185000,1350000};
        Governor one,two;
        unsigned now=1000000,seed=1;
        const auto random=[&](unsigned most) {seed=seed*1103515245u+12345u;return (seed>>8)%most;};
        for (unsigned i=0;i<2000000;i++) {
            const unsigned wall=1+random(90000),busy=random(3) ? random(wall+1):0,top=1+random(9);
            const int heat=random(50) ? int(400+random(600)):Heat::none;
            const bool rouse=!random(9),lift=!random(20);
            const Desk::Seen seen{0,random(1000000)*1000ull};
            now+=wall;
            assert(one.next(busy,wall,now,heat,top,all,rouse,lift)==two.next(busy,wall,now,heat,top,all,rouse,lift,&seen));
            assert(one.held==two.held && one.until==two.until && one.cap==two.cap && !two.desk.known);
            one.level=two.level=1+random(9);
        }
        // The same pictures seen at any row ask for the same: 1.7 ms at 1350 MHz in each 8.33, and none may take more than AIM.
        constexpr unsigned aims[]={1000,2000,3000,4000,8000};
        for (const unsigned aim:aims) for (unsigned at=3;at<=9;at++) {
            Governor g;
            const uint64_t job=1700ull*1350000;
            g.level=at;
            const Desk::Seen seen{aim,job};
            for (unsigned i=0;i<100;i++) {now+=50000;g.level=g.next(unsigned(6*job/all[g.level]),50000,now,400,9,all,false,false,&seen);}
            const auto enough=[&](unsigned row) {return job/all[row]<=aim && 6*job/all[row]<=25000;};
            assert(g.level==9 || enough(g.level));
            assert(g.level<3 || !enough(g.level-2));              // not two rows more than that needs
            assert(!g.held && g.desk.known);
        }
        // The lit lock screen of 27.3-1.1.3: 1.6 and 1.3 ms for each of 100 pictures a second, on the panel's beat with every sixth left out. Windows of 50 ms have five or six of
        // them, one now and then seven. By the mean that is 29 % at 1350 MHz, so 783 MHz would do; by the fullest window it stayed at 1350.
        {
            Governor g;
            g.level=9;
            const uint64_t big=1600ull*1350000,both=2900ull*1350000;
            unsigned most=0;
            for (unsigned i=0;i<200;i++) {
                now+=50000;
                const unsigned pictures=i%4==3 ? 7:i%4==1 ? 4:5;
                const Desk::Seen seen{4000,big};
                g.level=g.next(unsigned(pictures*both/all[g.level]),50000,now,400,9,all,false,false,&seen);
                if (i>=70 && g.level>most) most=g.level;
            }
            assert(most>=5 && most<=6);                            // 820 or 915 MHz: with some room, and no going to and fro
            // And when much more comes, one window is enough.
            now+=50000;
            const Desk::Seen seen{4000,big};
            assert((g.level=g.next(45000,50000,now,400,9,all,false,false,&seen))==9);
        }
    }
    puts("PASS frequency by load, held through a drag, capped by temperature with 3 degrees back, 572 MHz without a reading");
}

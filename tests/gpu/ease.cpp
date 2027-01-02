// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// A lower clock of the GPU for a film (drivers/gpu/GpuEase.h), on a model: pictures come, a GPU works them off one after the other at the clock it has, the display's thread looks every 0.4 ms while one is
// being made, and the service's thread comes by every 50 ms or when it is called. The same pictures are also made at the highest clock: what is late there is not the rule's fault.
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <deque>
#include <functional>
#include <random>
#include <vector>
#include "../../drivers/gpu/GpuEase.h"
using namespace m7;
static const unsigned khz[10]={0,310000,410000,572000,760000,820000,915000,1070000,1185000,1350000};
constexpr unsigned Beat=8352;
struct Plant {
    Ease ease;
    Pictures p;
    unsigned wish=75, now=1000000, top=9, row=9, beat=Beat, votes=0, late=0, done=0, called=0, looked=0, next=0, programs=0;     // PROGRAMS: when a program had a job last
    uint64_t busy=0;
    double left=0;                      // of the picture that is being made, WORK
    unsigned asked=0;                   // since when
    std::deque<std::pair<unsigned,double>> line;
    std::vector<unsigned> took;
    std::vector<unsigned> rows;         // microseconds at each row
    std::mt19937 dice{7};
    unsigned turning=0, to=9;           // a vote takes 200 us
    Plant():rows(10) {}
    void look() {
        const Ease::Seen s{wish,beat,programs ? now-programs:~0u,Pictures::read(p.count),Pictures::read(p.last),__atomic_exchange_n(&p.worst,uint64_t(0),__ATOMIC_ACQ_REL),
            __atomic_exchange_n(&p.alarm,0u,__ATOMIC_ACQ_REL)!=0};
        const unsigned want=ease.look(s,top,khz,now,now-looked);
        assert(want>=1 && want<=top && (wish || want==top));
        looked=now;
        if (want!=to) {++votes;to=want;turning=now+200;}
        p.told(khz[to],beat,ease.limit,want<top);
    }
    // US microseconds in which a picture of WORK(n) milliseconds at the highest clock comes every GAP.
    void run(unsigned us,unsigned gap,const std::function<double(unsigned)> &work) {
        unsigned n=0;
        next=now;
        for (const unsigned end=now+us;int(end-now)>0;now+=50) {
            if (gap && int(now-next)>=0) {line.push_back({now,work(n++)*1000*khz[9]});next+=gap;}
            if (turning && int(now-turning)>=0) {row=to;turning=0;}
            rows[row]+=50;
            if (!left && !line.empty()) {left=line.front().second;asked=line.front().first;line.pop_front();}
            if (left) {
                busy+=50;left-=50.*khz[row];
                if (left<=0) {
                    left=0;++done;took.push_back(now-asked);late+=now-asked>Beat;
                    if (p.ended(uint32_t(busy),now)) called=now;
                } else if (now%400<50 && p.overdue(uint32_t(busy))) called=now;
            }
            if (called || now-looked>=50000) {called=0;look();}
        }
    }
    double share(unsigned r) const {double all=0;for (unsigned v:rows) all+=v;return 100.*rows[r]/all;}
};
// The wallpaper of the lock screen: 100 pictures a second of 2.8 ms, by a quarter more or less, and one in 150 takes half as much again.
static std::function<double(unsigned)> wallpaper(Plant &p) {
    return [&p](unsigned) {
        const double v=2.8*(0.75+0.5*std::uniform_real_distribution<>()(p.dice));
        return std::uniform_int_distribution<>(0,149)(p.dice) ? v:v*1.5;
    };
}
// The same pictures with and without the rule.
static void both(Plant &with,Plant &without,const std::function<void(Plant &)> &what) {without.wish=0;what(with);what(without);assert(without.ease.why==Ease::Off && !without.votes);}

int main()
{
    // Each share that may be written: the wallpaper gets a lower clock, no picture more is late, and the clock rests where it is.
    for (const unsigned wish:{50u,60u,70u,75u,80u,90u,100u,120u,140u}) {
        Plant a,b;a.wish=wish;
        both(a,b,[](Plant &p) {p.run(60000000,10000,wallpaper(p));});
        double mhz=0;
        for (unsigned r=1;r<10;r++) mhz+=a.share(r)*khz[r]/100000;
        unsigned most=0;for (const unsigned t:a.took) most=t>most ? t:most;
        printf("%u %%: %.0f MHz in the mean, row %u, %u votes, %u alarms, longest picture %u us, late %u (%u without)\n",wish,mhz,a.ease.on ? a.ease.row:0,a.votes,a.ease.alarms,most,a.late,b.late);
        // At 50 percent its slowest picture, 4.5 to 5.2 ms at the highest clock, needs that clock. From 70 on there is a gain.
        assert((a.late==b.late || wish>90) && a.votes<=10 && a.ease.on && mhz<=1350 && (wish<70 || mhz<1200) && a.done==b.done);
        unsigned slow=0,fast=0;for (unsigned i=0;i<Pictures::bins;i++) slow+=a.p.in[1][i],fast+=b.p.in[1][i];
        assert(!fast && (wish<70 || slow>4000));
    }
    // It begins after two seconds and comes down row by row, each for 0.3 s.
    {
        Plant a;a.run(1900000,10000,[](unsigned) {return 1.0;});assert(!a.ease.on && a.row==9 && a.ease.why==Ease::Waits);
        for (unsigned r=8;r>=6;--r) {a.run(r==8 ? 250000:300000,10000,[](unsigned) {return 1.0;});assert(a.row==r);}
        a.run(4000000,10000,[](unsigned) {return 1.0;});assert(a.row==1);            // 1 ms at 1350 MHz are 4.4 at 310
        // A program's job: at once the highest, and for 1.5 s and two more.
        a.programs=a.now;a.called=a.now;a.run(1000,10000,[](unsigned) {return 1.0;});assert(a.row==9 && a.ease.why==Ease::Program);
        a.run(3300000,10000,[](unsigned) {return 1.0;});assert(a.row==9);a.run(1000000,10000,[](unsigned) {return 1.0;});assert(a.row<9);
    }
    // In the middle of a film something heavy begins: the first picture of it is late, as it may be from any lower clock; from the second on all is as at the highest.
    {
        Plant a,b;
        both(a,b,[](Plant &p) {p.run(10000000,10000,wallpaper(p));assert(!p.wish || p.row<9);p.late=0;p.took.clear();p.run(1000000,8352,[](unsigned) {return 7.0;});});
        assert(a.row==9 && a.ease.alarms==1 && a.late<=b.late+2);
        printf("a heavy start: %u us for the first picture, %u for the second, %u for the tenth; at the highest clock %u\n",a.took[0],a.took[1],a.took[9],b.took[0]);
        assert(a.took[0]<13000 && a.took[9]<=b.took[9]+100);
    }
    // Something heavy again and again: each time it waits twice as long, and the clock does not go to and fro.
    {
        Plant a;
        const auto light=wallpaper(a);
        for (unsigned i=0;i<20;i++) {a.run(6000000,10000,light);a.run(300000,8352,[](unsigned) {return 7.5;});}
        printf("heavy every 6 s for two minutes: %u votes, %u alarms, wait %u s\n",a.votes,a.ease.alarms,a.ease.wait/1000000);
        assert(a.ease.alarms<=3 && a.votes<=24);
        // After that calm again: it comes back to it, and a disturbance much later counts as the first.
        a.run(70000000,10000,light);assert(a.ease.on && a.row<9);
        a.run(300000,8352,[](unsigned) {return 7.5;});assert(a.ease.wait==Ease::calm);
    }
    // Every 12 s, when what was heavy is forgotten again.
    {
        Plant a;
        for (unsigned i=0;i<15;i++) {a.run(11700000,10000,[](unsigned) {return 2.0;});a.run(300000,8352,[](unsigned) {return 7.5;});}
        printf("heavy every 12 s for three minutes: %u votes, %u alarms, wait %u s\n",a.votes,a.ease.alarms,a.ease.wait/1000000);
        assert(a.ease.alarms>=2 && a.ease.alarms<=6 && a.ease.wait==Ease::longest && a.votes<=42);
    }
    // From the lowest clock: the first heavy picture is not made to its end there, which would take 30 ms. It is noticed at seven eighths of a refresh, and the rest goes at the highest.
    {
        Plant a;a.run(8000000,10000,[](unsigned) {return 1.0;});assert(a.row==1);
        a.took.clear();a.run(200000,8352,[](unsigned) {return 7.0;});
        printf("a heavy start from 310 MHz: %u us, %u, %u\n",a.took[0],a.took[1],a.took[2]);
        assert(a.took[0]<14000 && a.took[5]<=7100 && a.row==9);
    }
    // Switched off and on, it has forgotten how often it was disturbed.
    {
        Plant a;
        for (unsigned i=0;i<6;i++) {a.run(11700000,10000,[](unsigned) {return 2.0;});a.run(300000,8352,[](unsigned) {return 7.5;});}
        assert(a.ease.wait>Ease::calm);a.wish=0;a.run(100000,10000,wallpaper(a));a.wish=75;a.run(5000000,10000,wallpaper(a));assert(a.ease.on && a.row<9);
    }
    // No pictures, or few: the rule as it was. A pause, and the first picture after it has no alarm of its own.
    {
        Plant a;a.run(20000000,200000,[](unsigned) {return 1.0;});assert(!a.ease.on && !a.votes);       // five a second
        a.run(5000000,10000,wallpaper(a));assert(a.ease.on);
        a.run(1000000,0,{});assert(!a.ease.on && a.ease.why==Ease::Still && a.row==9 && !a.p.limit);
        const unsigned before=a.ease.alarms;a.busy+=400000;a.run(100000,10000,wallpaper(a));assert(a.ease.alarms==before);
    }
    // A hotter GPU, or a limit: never above it, and below it as before. Without a refresh, or switched off in the middle: as it was.
    {
        Plant a;a.run(8000000,10000,wallpaper(a));const unsigned was=a.row;assert(was>3);
        a.top=3;a.run(100000,10000,wallpaper(a));assert(a.row==3);a.top=9;a.run(3000000,10000,wallpaper(a));assert(a.row>=was-1 && a.row<9);
        a.beat=0;a.run(100000,10000,wallpaper(a));assert(a.row==9 && a.ease.why==Ease::Off);a.beat=Beat;a.run(5000000,10000,wallpaper(a));assert(a.row<9);
        a.wish=0;a.run(100000,10000,wallpaper(a));assert(a.row==9 && !a.ease.on && !a.p.limit);
    }
    // At 60 Hz a picture has twice the time: 2.8 ms at 1350 MHz are 9.2 at 410.
    {Plant a;a.beat=16700;a.run(10000000,16700,[](unsigned) {return 2.8;});assert(a.row==2);}
    // The counters go round: a day is longer than 32 bits of microseconds.
    {Plant a;a.now=~0u-3000000;a.busy=~0u-700000;a.run(10000000,10000,wallpaper(a));assert(a.ease.on && a.row<9 && !a.ease.alarms);}
    // When it is an alarm; and a picture that nobody looked at while it was made is one at its end, once until the service's thread has been there.
    {
        Ease::Seen s{};s.beat=8352;s.wish=75;assert(Ease::alarmAt(s)==7266);s.wish=100;assert(Ease::alarmAt(s)==9187);s.wish=50;assert(Ease::alarmAt(s)==6264);
        Pictures p;p.told(572000,8352,7000,true);
        assert(!p.ended(1000,1000) && !p.ended(8000,9000) && p.ended(15001,17000) && !p.ended(25000,27000) && p.alarm);
    }
    puts("PASS a lower clock for films");
}

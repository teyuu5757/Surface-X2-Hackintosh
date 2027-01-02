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
#include <tuple>
#include <vector>
#include "../../drivers/display/PanelClock.h"
#include "../../drivers/gpu/GpuEase.h"
using namespace m7;
static const unsigned khz[10]={0,310000,410000,572000,760000,820000,915000,1070000,1185000,1350000};
constexpr unsigned Beat=8352;
// What each row gives of the highest: 1185 and 1070 MHz between the measured ones; 915, 760 and 572 from how busy the GPU was with the same pictures (27.3-1.1.5: 36.5, 42.5 and 54 percent, at 1350 MHz 28.5).
static const double gives[10]={0,.26,.34,.47,.67,.71,.78,.86,.93,1};
struct Plant {
    Ease ease;
    Pictures p;
    unsigned wish=90, now=1000000, top=9, row=9, beat=Beat, votes=0, late=0, done=0, called=0, looked=0, next=0, programs=0;     // PROGRAMS: when a program had a job last
    bool grid=true;                     // the panel's steps are known
    bool linear=false;                  // all work goes with the clock
    unsigned hold=0;                    // this row and no rule
    uint64_t busy=0;
    double left=0;                      // of the picture that is being made, in us of the highest clock
    unsigned asked=0;                   // since when
    std::deque<std::pair<unsigned,double>> line;
    std::vector<unsigned> took;
    std::vector<unsigned> rows;         // microseconds at each row
    std::mt19937 dice{7};
    unsigned turning=0, to=9;           // a vote takes 200 us
    Plant():rows(10) {}
    double any(double from,double to) {return std::uniform_real_distribution<>(from,to)(dice);}
    unsigned toStep() const {return grid && beat ? beat-now%beat:0;}
    void look() {
        const Ease::Seen s{wish,beat,programs ? now-programs:~0u,Pictures::read(p.count),Pictures::read(p.last),Pictures::read(p.from),__atomic_exchange_n(&p.need,0u,__ATOMIC_ACQ_REL),
            __atomic_exchange_n(&p.longest,0u,__ATOMIC_ACQ_REL),__atomic_exchange_n(&p.alarm,0u,__ATOMIC_ACQ_REL)!=0};
        const unsigned want=hold ? hold:ease.look(s,top,khz,now,now-looked);
        assert(want>=1 && want<=top && (wish || hold || want==top));
        looked=now;
        if (want!=to) {++votes;to=want;turning=now+200;}
        p.told(ease.gives(to,khz)*1024/ease.gives(top,khz),beat,want<top && !hold ? Pictures::Eased:Pictures::Ruled,ease.works());
    }
    // US microseconds in which a picture of WORK(n) milliseconds at the highest clock comes every GAP.
    void run(unsigned us,unsigned gap,const std::function<double(unsigned)> &work) {
        unsigned n=0;
        next=now;
        for (const unsigned end=now+us;int(end-now)>0;now+=50) {
            if (gap && int(now-next)>=0) {line.push_back({now,work(n++)*1000});next+=gap;}
            step();
        }
    }
    // The lit lock screen: 30 times a second a picture of the film, 6.4 ms of work that begins 3.5 ms after a step of the panel. WindowServer leaves the step after it out two times of three, else the picture
    // for that one waits behind it. At the others 1.3 ms of work, soon after the step; and no picture there if the GPU is not done with the last one by then. 1.25 times a second one of those comes late,
    // OUTLIERS 2, or there is another big one, 1. With 2 that gives the journals of 27.3-1.1.7 and the four points of 27.3-1.1.5 (see main).
    unsigned outliers=2;
    double heavy=6400, begin=3500;
    void lock(unsigned us) {
        unsigned was=now/beat,k=0,due=0;
        double work=0;
        for (const unsigned end=now+us;int(end-now)>0;now+=50) {
            if (now/beat!=was) {
                was=now/beat;work=0;
                const unsigned at=now-now%beat;
                switch (k++%4) {
                case 0: work=heavy*any(.94,1.08);due=at+unsigned(begin+any(-500,500));break;
                case 1: if (any(0,3)<1) {work=1300*any(.7,1.4);due=at+300;} break;
                case 2: if (outliers && any(0,24)<1) {work=outliers==1 ? heavy:1300;due=at+(outliers==1 ? 200:4300);break;}
                    [[fallthrough]];
                case 3: if (!left && line.empty()) {work=1300*any(.7,1.4);due=at+300+unsigned(any(0,300));}
                }
            }
            if (work && int(now-due)>=0) {line.push_back({now,work});work=0;}
            step();
        }
    }
    void step() {
        if (turning && int(now-turning)>=0) {row=to;turning=0;}
        rows[row]+=50;
        if (!left && !line.empty()) {left=line.front().second;asked=line.front().first;line.pop_front();}
        if (left) {
            busy+=50;left-=50*(linear ? double(khz[row])/khz[9]:gives[row]);
            if (left<=0) {
                left=0;++done;took.push_back(now-asked);late+=now-asked>beat;
                if (p.ended(uint32_t(busy),now,toStep())) called=now;
            } else if (now%400<50 && p.overdue(uint32_t(busy),now,toStep())) called=now;
        }
        if (called || now-looked>=50000) {called=0;look();}
    }
    double share(unsigned r) const {double all=0;for (unsigned v:rows) all+=v;return 100.*rows[r]/all;}
    double mhz() const {double all=0;for (unsigned r=1;r<10;r++) all+=share(r)*khz[r]/100000;return all;}
    void clear() {late=done=votes=0;took.clear();for (unsigned &v:rows) v=0;busy0=busy;now0=now;}
    uint64_t busy0=0;
    unsigned now0=1000000;
    double rate() const {return done*1e6/(now-now0);}
    double part() const {return (busy-busy0)*100./(now-now0);}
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

// One of which nobody knows the panel's steps; and all its work goes with the clock.
struct Free : Plant { Free() {grid=false;linear=true;wish=75;} };

int main()
{
    // The model is the lock screen: pictures a second and how busy the GPU is at the four clocks that were held there, and where in a refresh the pictures end at the highest.
    for (const auto &[r,rate,part]:{std::tuple<unsigned,double,double>{9,99.4,28.5},{6,99.8,36.5},{4,99.3,42.5},{3,78,54}}) {
        Plant a;a.hold=r;a.lock(1000000);a.clear();a.lock(48000000);
        printf("held at %4u MHz: %.1f pictures/s, GPU busy %.1f %% (measured %.1f, %.1f); ends",khz[r]/1000,a.rate(),a.part(),rate,part);
        for (const unsigned n:a.p.ends[0]) printf(" %u",n/2);
        printf("; late ones %u short, %u long\n",a.p.tight[0]/2,a.p.tight[1]/2);
        assert(a.rate()>rate-5 && a.rate()<rate+1.5 && a.part()>part-1.5 && a.part()<part+1.5);
        if (r==9) assert(a.p.ends[0][6]>3000 && a.p.ends[0][5]>800 && a.p.ends[0][2]>40 && a.p.ends[0][2]<90 && a.p.tight[0]>40 && !a.p.tight[1]);       // 1700, 553 and 33 in 24 s there
    }
    // With the rule: as many pictures as without, none that lost its step, and the clock rests. If the late ones were big pictures instead, a lower clock would cost them their step: then it stays higher.
    for (const unsigned outliers:{2u,1u}) for (const unsigned wish:{80u,90u,100u,110u,120u,140u}) {
        Plant a,b;a.outliers=b.outliers=outliers;
        a.wish=wish;b.wish=0;a.lock(20000000);b.lock(20000000);a.clear();b.clear();const unsigned alarms=a.ease.alarms;a.lock(60000000);b.lock(60000000);
        printf("%s %u %%: %.0f MHz in the mean, row %u, %u votes, %u alarms, %.1f pictures/s (%.1f without), %u lost their step; needs %u %%, gives %u %%\n",outliers==1 ? "big ones,":"late ones,",wish,a.mhz(),
            a.ease.on ? a.ease.row:0,a.votes,a.ease.alarms-alarms,a.rate(),b.rate(),a.p.cost,a.ease.needs()*100/1024,a.ease.gives(a.row,khz)*100/1024);
        if (wish<=100) assert(!a.p.cost && a.ease.alarms==0 && a.votes<=6 && a.rate()>b.rate()-0.2);
        if (wish==100) assert(outliers==2 ? a.mhz()<830:a.mhz()>900);
        // Too much is asked of it: once a picture is nearly late, and then it stays above that row, and not at the highest.
        if (wish==110 || wish==120) assert(a.votes<=10 && a.p.cost<=1 && a.mhz()<(outliers==2 ? 900:1100));
    }
    // It begins after two seconds and comes down row by row, each for a hundred pictures.
    {
        Free a;a.run(1900000,10000,[](unsigned) {return 1.0;});assert(!a.ease.on && a.row==9 && a.ease.why==Ease::Waits);
        for (unsigned r=8;r>=6;--r) {a.run(r==8 ? 250000:1050000,10000,[](unsigned) {return 1.0;});assert(a.row==r);}
        a.run(8000000,10000,[](unsigned) {return 1.0;});assert(a.row==1);            // 1 ms at 1350 MHz are 4.4 at 310
        // A program's job: at once the highest, and for 1.5 s and two more.
        a.programs=a.now;a.called=a.now;a.run(1000,10000,[](unsigned) {return 1.0;});assert(a.row==9 && a.ease.why==Ease::Program);
        a.run(3300000,10000,[](unsigned) {return 1.0;});assert(a.row==9);a.run(1000000,10000,[](unsigned) {return 1.0;});assert(a.row<9);
    }
    // In the middle of a film something heavy begins: the first picture of it is late, as it may be from any lower clock; from the second on all is as at the highest.
    {
        Free a,b;
        both(a,b,[](Plant &p) {p.run(15000000,10000,wallpaper(p));assert(!p.wish || p.row<9);p.late=0;p.took.clear();p.run(1000000,8352,[](unsigned) {return 7.0;});});
        assert(a.row==9 && a.ease.alarms==1 && a.late<=b.late+2);
        printf("a heavy start: %u us for the first picture, %u for the second, %u for the tenth; at the highest clock %u\n",a.took[0],a.took[1],a.took[9],b.took[0]);
        assert(a.took[0]<13000 && a.took[9]<=b.took[9]+100);
    }
    // Something heavy again and again: each time it waits twice as long, and the clock does not go to and fro.
    {
        Free a;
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
        Free a;
        for (unsigned i=0;i<15;i++) {a.run(11700000,10000,[](unsigned) {return 2.0;});a.run(300000,8352,[](unsigned) {return 7.5;});}
        printf("heavy every 12 s for three minutes: %u votes, %u alarms, wait %u s\n",a.votes,a.ease.alarms,a.ease.wait/1000000);
        assert(a.ease.alarms>=2 && a.ease.alarms<=6 && a.ease.wait==Ease::longest && a.votes<=42);
    }
    // From the lowest clock: the first heavy picture is not made to its end there, which would take 30 ms. It is noticed at seven eighths of a refresh, and the rest goes at the highest.
    {
        Free a;a.run(15000000,10000,[](unsigned) {return 1.0;});assert(a.row==1);
        a.took.clear();a.run(200000,8352,[](unsigned) {return 7.0;});
        printf("a heavy start from 310 MHz: %u us, %u, %u\n",a.took[0],a.took[1],a.took[2]);
        assert(a.took[0]<14000 && a.took[5]<=7100 && a.row==9);
    }
    // Switched off and on, it has forgotten how often it was disturbed.
    {
        Free a;
        for (unsigned i=0;i<6;i++) {a.run(11700000,10000,[](unsigned) {return 2.0;});a.run(300000,8352,[](unsigned) {return 7.5;});}
        assert(a.ease.wait>Ease::calm);a.wish=0;a.run(100000,10000,wallpaper(a));a.wish=75;a.run(5000000,10000,wallpaper(a));assert(a.ease.on && a.row<9);
    }
    // And when it has been lower for 20 s without one: a program's job then costs the usual two seconds, and not the long wait from before.
    {
        Free a;
        for (unsigned i=0;i<6;i++) {a.run(11700000,10000,[](unsigned) {return 2.0;});a.run(300000,8352,[](unsigned) {return 7.5;});}
        assert(a.ease.wait>10*Ease::calm);a.run(a.ease.wait+22000000,10000,[](unsigned) {return 2.0;});assert(a.ease.on && a.ease.wait==Ease::calm);
    }
    // No pictures, or few: the rule as it was. A pause, and the first picture after it has no alarm of its own.
    {
        Free a;a.run(20000000,200000,[](unsigned) {return 1.0;});assert(!a.ease.on && !a.votes);       // five a second
        a.run(5000000,10000,wallpaper(a));assert(a.ease.on);
        a.run(1000000,0,{});assert(!a.ease.on && a.ease.why==Ease::Still && a.row==9 && a.p.kind==Pictures::Ruled);
        const unsigned before=a.ease.alarms;a.busy+=400000;a.run(100000,10000,wallpaper(a));assert(a.ease.alarms==before);
    }
    // A hotter GPU, or a limit: never above it, and below it as before. Without a refresh, or switched off in the middle: as it was.
    {
        Free a;a.run(25000000,10000,wallpaper(a));const unsigned was=a.row;assert(was>3 && was<9);
        a.top=3;a.run(100000,10000,wallpaper(a));assert(a.row==3);a.top=9;a.run(100000,10000,wallpaper(a));assert(a.row==9);a.run(25000000,10000,wallpaper(a));assert(a.row+1>=was && a.row<=was+1 && a.ease.on);
        a.beat=0;a.run(100000,10000,wallpaper(a));assert(a.row==9 && a.ease.why==Ease::Off);a.beat=Beat;a.run(5000000,10000,wallpaper(a));assert(a.row<9);
        a.wish=0;a.run(100000,10000,wallpaper(a));assert(a.row==9 && !a.ease.on && a.p.kind==Pictures::Ruled);
    }
    // At 60 Hz a picture has twice the time: 2.8 ms at 1350 MHz are 9.2 at 410.
    {Free a;a.beat=16700;a.run(25000000,16700,[](unsigned) {return 2.8;});assert(a.row==2);}
    // The counters go round: a day is longer than 32 bits of microseconds.
    {Free a;a.now=~0u-3000000;a.busy=~0u-700000;a.run(10000000,10000,wallpaper(a));assert(a.ease.on && a.row<9 && !a.ease.alarms);}
    // The arithmetic of one picture, at a clock that gives half of the highest: 4 ms of work would be 2 there.
    {
        const auto one=[](unsigned us,unsigned left,unsigned speed=512,Pictures::Kind kind=Pictures::Eased) {
            Pictures p;p.told(speed,8352,kind,4000);assert(!p.ended(1000,1000,0));
            const bool called=p.ended(1000+us,1000+us,left);
            return std::pair<Pictures,bool>(p,called);
        };
        {auto [p,c]=one(4000,2000);assert(!c && p.need==2000*1024/6000 && p.longest==2000 && !p.cost && p.ends[1][1]==1 && p.in[1][2]==1);}        // six from its beginning to the step
        {auto [p,c]=one(4000,500);assert(c && !p.cost);}                                    // just in time is not enough
        {auto [p,c]=one(4000,8352-1999);assert(c && p.cost==1);}                            // it would have been in time at the highest clock
        {auto [p,c]=one(4000,8352-2001);assert(!c && !p.cost && p.need==2000*1024/(4000+6351));}        // it would not, so it has until the next one
        {auto [p,c]=one(10000,3000);assert(!c && !p.cost && p.need==5000*1024/13000);}      // longer than a refresh, and in time
        {auto [p,c]=one(20000,3000);assert(c && p.cost==1);}                                // two steps later than it would have been
        {auto [p,c]=one(4000,0);assert(!c && p.need==2000*1024/8352 && !p.ends[1][0]);}     // nobody knows the steps: a refresh
        {auto [p,c]=one(4000,500,1024,Pictures::Ruled);assert(!c && p.ends[0][0]==1 && p.tight[1]==1 && !p.tight[0]);}         // at the rule's clock nobody calls
        {auto [p,c]=one(1000,2500,1024,Pictures::Ruled);assert(!c && p.tight[0]==1);}       // short, and close to its step: it came late
        {auto [p,c]=one(4000,500,1024,Pictures::Shared);assert(!c && p.in[2][2]==1 && !p.tight[1]);}
        // A small one that waits for a big one counts together with it. At half the speed both are late, the second only because of the first.
        for (const bool half:{false,true}) {
            Pictures p;p.told(half ? 512:1024,8352,half ? Pictures::Eased:Pictures::Ruled,6400);const unsigned n=half ? 2:1;
            p.ended(1000,1000,0);const unsigned big=5000+6400*n,small=big+1300*n;
            assert(p.ended(1000+6400*n,big,8352-big%8352)==half && p.ended(1000+7700*n,small,8352-small%8352)==false && p.cost==(half ? 2:0) && p.need==7700*1024/(16704-5000));
        }
        // While it is made, once until the service's thread has been there. It is for the first step after the moment at which the longest of late would be ready.
        Pictures p;p.told(512,8352,Pictures::Eased,2000);assert(!p.overdue(9000,9000,100));p.ended(1000,1000,0);
        assert(!p.overdue(1000,1000,100) && !p.overdue(6000,6000,600) && p.overdue(6000,6000,400) && !p.overdue(6000,6000,300));p.alarm=0;
        assert(!p.overdue(2500,2500,400) && !p.overdue(8000,8000,0) && p.overdue(9000,9000,0));         // begun just before a step: for the next one; without steps a whole refresh
        // One that is ended at the highest clock is counted by the one that it began with.
        p.told(1024,8352,Pictures::Ruled,2000);p.ended(10000,10000,8000);assert(p.cost==1 && p.in[1][6]==1);
    }
    // What a row gives is learned from the mean of a hundred pictures, within what can be; the next one down is guessed from it.
    {
        Plant a;a.wish=100;a.lock(20000000);
        printf("learned:");for (unsigned r=9;r>=a.row;--r) printf(" %u MHz %u %% (%.0f)",khz[r]/1000,a.ease.known[r]*100/1024,gives[r]*100);puts("");
        for (unsigned r=9;r>=a.row;--r) assert(a.ease.known[r]>=gives[r]*1024*0.94 && a.ease.known[r]<=gives[r]*1024*1.06);
        assert(a.ease.gives(a.row-1,khz)==uint64_t(a.ease.known[a.row])*khz[a.row-1]/khz[a.row]);
    }
    // The scene gets lighter just when the clock has gone down: that is not the row, and no more is believed than can be.
    {
        Ease e;unsigned now=1000000,count=0,busy=0;
        const auto look=[&](unsigned us,unsigned times) {for (unsigned i=0;i<times;i++) {now+=50000;count+=5;busy+=5*us;e.look({75,8352,~0u,count,now-1000,busy,100,us,false},9,khz,now,50000);}};
        look(3000,42);assert(e.on && e.row==8);look(1000,21);const unsigned linear=1024u*1185/1350;
        assert(e.known[8]==linear+(1024-linear)*45/100);look(9000,25);assert(e.known[7]==1024u*1070/1350);
    }
    // What it would do beside programs: nothing is changed, and it is counted only while they have jobs.
    {
        Would w;unsigned count=0,now=1000000;
        const auto look=[&](unsigned alone,unsigned need,unsigned times) {for (unsigned i=0;i<times;i++) {now+=50000;count+=5;w.look({0,8352,alone,count,now-1000,count*3000,need,3000,false},9,khz,now,50000);}};
        look(~0u,532,200);assert(w.ease.row==5 && !w.at[4]);                                // 52 percent and a tenth more: 820 MHz give 61 if all of it goes with the clock, 760 only 56
        look(1000,532,200);assert(w.ease.row==5 && w.at[4]==10000000 && !w.shared);
        look(1000,1000,1);assert(w.shared==1 && w.at[8]==50000);look(1000,1000,400);assert(w.at[8]>10000000);
    }
    // When the next step is (PanelClock.h): from the last beat that was told, for four of them, and across the clock's end.
    {
        PanelClock c{};c.restart(1952);c.period=8352144;assert(!c.left(5));
        c.edge=10000;assert(c.left(9000)==1000 && c.left(10000)==8352 && c.left(10001)==8351 && c.left(10000+8352*3+1)==8351 && !c.left(10000+8352*5) && c.left(1648)==8352 && c.left(1000)==648);
        c.edge=300;assert(c.left(~0u-99)==400);
    }
    puts("PASS a lower clock for films");
}

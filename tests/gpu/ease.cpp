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
#include "../../drivers/display/PanelClock.h"
#include "../../drivers/gpu/GpuEase.h"
using namespace m7;
static const unsigned khz[10]={0,310000,410000,572000,760000,820000,915000,1070000,1185000,1350000};
constexpr unsigned Beat=8352;
struct Plant {
    Ease ease;
    Pictures p;
    unsigned wish=90, now=1000000, top=9, row=9, beat=Beat, votes=0, late=0, done=0, called=0, looked=0, next=0, programs=0;     // PROGRAMS: when a program had a job last
    bool grid=true;                     // the panel's steps are known
    double bound=0;                     // how much of the work at the highest clock waits for the memory, and takes as long at every clock
    uint64_t busy=0;
    double left=0, still=0;             // of the picture that is being made, at the highest clock in us: what goes with the clock, and what does not
    unsigned asked=0;                   // since when
    std::deque<std::pair<unsigned,double>> line;
    std::vector<unsigned> took, steps;  // STEPS: how many steps of the panel after the one it was asked at
    std::vector<unsigned> rows;         // microseconds at each row
    std::mt19937 dice{7};
    unsigned turning=0, to=9;           // a vote takes 200 us
    Plant():rows(10) {}
    unsigned toStep() const {return grid && beat ? beat-now%beat:0;}
    void look() {
        const Ease::Seen s{wish,beat,programs ? now-programs:~0u,Pictures::read(p.count),Pictures::read(p.last),__atomic_exchange_n(&p.need,0u,__ATOMIC_ACQ_REL),
            __atomic_exchange_n(&p.alarm,0u,__ATOMIC_ACQ_REL)!=0};
        const unsigned want=ease.look(s,top,khz,now,now-looked);
        assert(want>=1 && want<=top && (wish || want==top));
        looked=now;
        if (want!=to) {++votes;to=want;turning=now+200;}
        p.told(khz[to],khz[top],beat,want<top ? Pictures::Eased:Pictures::Ruled);
    }
    // US microseconds in which a picture of WORK(n) milliseconds at the highest clock comes every GAP; with BEGIN it is that long after a step of the panel, and GAP says after how many of six none comes.
    void run(unsigned us,unsigned gap,const std::function<double(unsigned)> &work) {
        unsigned n=0;
        next=now;
        for (const unsigned end=now+us;int(end-now)>0;now+=50) {
            if (gap && int(now-next)>=0) {line.push_back({now,work(n++)*1000});next+=gap;}
            step();
        }
    }
    // The same as WindowServer does it: BEGIN after a step of the panel, and after five of them it leaves one out.
    void steps5(unsigned us,unsigned begin,const std::function<double(unsigned)> &work) {
        unsigned n=0,was=now/beat;
        bool due=false;
        for (const unsigned end=now+us;int(end-now)>0;now+=50) {
            if (now/beat!=was) {was=now/beat;due=was%6!=0;}
            if (due && now%beat>=begin && line.empty() && !left && !still) {due=false;line.push_back({now-now%beat,work(n++)*1000});}
            step();
        }
    }
    void step() {
        if (turning && int(now-turning)>=0) {row=to;turning=0;}
        rows[row]+=50;
        if (!left && !still && !line.empty()) {left=line.front().second*(1-bound);still=line.front().second*bound;asked=line.front().first;line.pop_front();}
        if (left || still) {
            busy+=50;
            if (still>0) {still-=50;if (still<0) still=0;}
            else left-=50.*khz[row]/khz[9];
            if (left<=0 && !still) {
                left=0;++done;took.push_back(now-asked);late+=now-asked>beat;if (grid) steps.push_back(now/beat-asked/beat);
                if (p.ended(uint32_t(busy),now,toStep())) called=now;
            } else if (now%400<50 && p.overdue(uint32_t(busy),toStep())) called=now;
        }
        if (called || now-looked>=50000) {called=0;look();}
    }
    double share(unsigned r) const {double all=0;for (unsigned v:rows) all+=v;return 100.*rows[r]/all;}
    double mhz() const {double all=0;for (unsigned r=1;r<10;r++) all+=share(r)*khz[r]/100000;return all;}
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

// One whose picture may take a whole refresh, whatever the panel does: nobody knows its steps.
struct Free : Plant { Free() {grid=false;wish=75;} };

int main()
{
    // The lock screen: WindowServer begins 1 ms after a step, and two fifths of the work wait for the memory (from what 1350, 915 and 760 MHz took there). Up to 100 percent no picture misses a step
    // that it has at the highest clock, and the clock rests where it is.
    for (const unsigned wish:{60u,70u,80u,90u,100u,110u,120u,140u}) {
        Plant a,b;a.wish=wish;a.bound=b.bound=0.4;
        both(a,b,[](Plant &p) {p.steps5(60000000,1000,wallpaper(p));});
        unsigned more=0,most=0;
        for (const unsigned s:a.steps) more+=s;
        for (const unsigned s:b.steps) more-=s;
        for (const unsigned u:a.took) most=u>most ? u:most;
        printf("%u %%: %.0f MHz in the mean, row %u, %u votes, %u alarms, longest picture %u us, %d steps lost, %u by its own count, needs %u MHz\n",wish,a.mhz(),a.ease.on ? a.ease.row:0,a.votes,a.ease.alarms,most,int(more),
            a.p.cost,a.ease.needs()/1000);
        assert(a.ease.on || a.ease.alarms);
        assert(a.votes<=40 && a.done==b.done && (wish>100 || (!more && !a.p.cost && !a.ease.alarms && a.votes<=8)) && (wish<90 || wish>100 || a.mhz()<1150) && int(a.p.cost)>=int(more));
        unsigned slow=0,fast=0;for (unsigned i=0;i<Pictures::bins;i++) slow+=a.p.in[1][i],fast+=b.p.in[1][i];
        assert(!fast && (wish<80 || wish>100 || slow>4000));
    }
    // It begins late: less time, a higher clock, and still nothing lost. So late that it ends after the next step at every clock: it has the one after that.
    {
        unsigned before=0;
        for (const unsigned begin:{200u,2000u,3500u,4500u}) {
            Plant a,b;a.bound=b.bound=0.4;
            both(a,b,[begin](Plant &p) {p.steps5(40000000,begin,wallpaper(p));});
            unsigned more=0;for (const unsigned s:a.steps) more+=s;for (const unsigned s:b.steps) more-=s;
            printf("begun after %u us: row %u, %.0f MHz in the mean, %u alarms, %d steps lost\n",begin,a.row,a.mhz(),a.ease.alarms,int(more));
            assert(!more && a.row>=before);before=a.row;
        }
        Plant a,b;
        both(a,b,[](Plant &p) {p.steps5(40000000,7800,[](unsigned) {return 2.0;});});
        unsigned more=0;for (const unsigned s:a.steps) more+=s;for (const unsigned s:b.steps) more-=s;
        printf("begun after 7800 us: row %u, %d steps lost\n",a.row,int(more));
        assert(!more && a.row<=4);
    }
    // It begins after two seconds and comes down row by row, each for 0.3 s.
    {
        Free a;a.run(1900000,10000,[](unsigned) {return 1.0;});assert(!a.ease.on && a.row==9 && a.ease.why==Ease::Waits);
        for (unsigned r=8;r>=6;--r) {a.run(r==8 ? 250000:300000,10000,[](unsigned) {return 1.0;});assert(a.row==r);}
        a.run(4000000,10000,[](unsigned) {return 1.0;});assert(a.row==1);            // 1 ms at 1350 MHz are 4.4 at 310
        // A program's job: at once the highest, and for 1.5 s and two more.
        a.programs=a.now;a.called=a.now;a.run(1000,10000,[](unsigned) {return 1.0;});assert(a.row==9 && a.ease.why==Ease::Program);
        a.run(3300000,10000,[](unsigned) {return 1.0;});assert(a.row==9);a.run(1000000,10000,[](unsigned) {return 1.0;});assert(a.row<9);
    }
    // In the middle of a film something heavy begins: the first picture of it is late, as it may be from any lower clock; from the second on all is as at the highest.
    {
        Free a,b;
        both(a,b,[](Plant &p) {p.run(10000000,10000,wallpaper(p));assert(!p.wish || p.row<9);p.late=0;p.took.clear();p.run(1000000,8352,[](unsigned) {return 7.0;});});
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
        Free a;a.run(8000000,10000,[](unsigned) {return 1.0;});assert(a.row==1);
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
        Free a;a.run(8000000,10000,wallpaper(a));const unsigned was=a.row;assert(was>3);
        a.top=3;a.run(100000,10000,wallpaper(a));assert(a.row==3);a.top=9;a.run(3000000,10000,wallpaper(a));assert(a.row>=was-1 && a.row<9);
        a.beat=0;a.run(100000,10000,wallpaper(a));assert(a.row==9 && a.ease.why==Ease::Off);a.beat=Beat;a.run(5000000,10000,wallpaper(a));assert(a.row<9);
        a.wish=0;a.run(100000,10000,wallpaper(a));assert(a.row==9 && !a.ease.on && a.p.kind==Pictures::Ruled);
    }
    // At 60 Hz a picture has twice the time: 2.8 ms at 1350 MHz are 9.2 at 410.
    {Free a;a.beat=16700;a.run(10000000,16700,[](unsigned) {return 2.8;});assert(a.row==2);}
    // The counters go round: a day is longer than 32 bits of microseconds.
    {Free a;a.now=~0u-3000000;a.busy=~0u-700000;a.run(10000000,10000,wallpaper(a));assert(a.ease.on && a.row<9 && !a.ease.alarms);}
    // The arithmetic of one picture. At 675 of 1350 MHz 4 ms of work would be 2 at the highest, if all of it went with the clock.
    {
        const auto one=[](unsigned us,unsigned left,unsigned khz=675000,Pictures::Kind kind=Pictures::Eased) {
            Pictures p;p.told(khz,1350000,8352,kind);assert(!p.ended(1000,1000,0));
            const bool called=p.ended(1000+us,1000+us,left);
            return std::pair<Pictures,bool>(p,called);
        };
        {auto [p,c]=one(4000,2000);assert(!c && p.need==4000*675000ull/6000 && !p.cost && p.ends[1][1]==1 && p.in[1][2]==1);}        // six from its beginning to the step
        {auto [p,c]=one(4000,500);assert(c && !p.cost);}                                    // just in time is not enough
        {auto [p,c]=one(4000,8352-1999);assert(c && p.cost==1 && p.need>1350000-1000);}     // it would have been in time at the highest clock
        {auto [p,c]=one(4000,8352-2001);assert(!c && !p.cost && p.need==4000*675000ull/8352);}  // it would not
        {auto [p,c]=one(8000,3000);assert(c && !p.cost);}                                   // longer than a refresh less its reserve: the next ones would have to wait
        {auto [p,c]=one(4000,0);assert(!c && p.need==4000*675000ull/8352 && !p.ends[1][0]);}    // nobody knows the steps
        {auto [p,c]=one(4000,500,1350000,Pictures::Ruled);assert(!c && p.ends[0][0]==1);}   // at the rule's clock nobody calls
        {auto [p,c]=one(4000,500,1350000,Pictures::Shared);assert(!c && p.in[2][2]==1);}
        // While it is made, once until the service's thread has been there.
        Pictures p;p.told(675000,1350000,8352,Pictures::Eased);assert(!p.overdue(9000,100));p.ended(1000,1000,0);
        assert(!p.overdue(1000,100) && !p.overdue(6000,600) && p.overdue(6000,400) && !p.overdue(6000,300));p.alarm=0;
        assert(!p.overdue(3000,400) && !p.overdue(8000,0) && p.overdue(9000,0));            // begun just before the step it is for the next; without steps a whole refresh
    }
    // What it would do beside programs: nothing is changed, and it is counted only while they have jobs.
    {
        Would w;unsigned count=0,now=1000000;
        const auto look=[&](unsigned alone,unsigned need,unsigned times) {for (unsigned i=0;i<times;i++) {now+=50000;count+=5;w.look({0,8352,alone,count,now-1000,need,false},9,khz,now,50000);}};
        look(~0u,700000,200);assert(w.ease.row==6 && !w.at[5]);                             // 915 MHz: 700 in 90 percent of the time, and a tenth more to come down
        look(1000,700000,200);assert(w.ease.row==6 && w.at[5]==10000000 && !w.shared);
        look(1000,1300000,1);assert(w.shared==1 && w.at[8]==50000);look(1000,1300000,400);assert(w.at[8]>10000000);
    }
    // When the next step is (PanelClock.h): from the last beat that was told, for four of them, and across the clock's end.
    {
        PanelClock c{};c.restart(1952);c.period=8352144;assert(!c.left(5));
        c.edge=10000;assert(c.left(9000)==1000 && c.left(10000)==8352 && c.left(10001)==8351 && c.left(10000+8352*3+1)==8351 && !c.left(10000+8352*5) && c.left(1648)==8352 && c.left(1000)==648);
        c.edge=300;assert(c.left(~0u-99)==400);
    }
    puts("PASS a lower clock for films");
}

// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The GPU's clock by need (drivers/gpu/GpuEase.h) on a model: a GPU, WindowServer and programs on a clock that only the test moves. Each scene is run three times: at 1350 MHz all the time, by the rule of
// GpuScale.h as it has been since 27.3-1.0.12, and by need. What counts: as many pictures, none later, programs' jobs as quick, and less power.
#undef NDEBUG
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <functional>
#include <random>
#include <vector>
#include "../../drivers/display/PanelClock.h"
#include "../../drivers/gpu/GpuScale.h"
#include "../../drivers/gpu/GpuEase.h"
using namespace m7;
static const unsigned khz[10]={0,310000,410000,572000,760000,820000,915000,1070000,1185000,1350000};
constexpr unsigned Beat=8352;
// What each row gives of the highest. WALL: the moving wallpaper (27.3-1.1.5, measured at 1350, 915, 760 and 572 MHz). FILM: a film in Safari (27.3-1.1.9: busy for 12 % at 1350 and 15 % at 572).
// SHADER: all of it goes with the clock.
enum Work {Wall,Film,Shader};
static double gives(Work w,unsigned r) {
    static const double wall[10]={0,.26,.34,.47,.67,.71,.78,.86,.93,1},film[10]={0,.55,.68,.80,.87,.89,.92,.96,.98,1};
    return w==Wall ? wall[r]:w==Film ? film[r]:double(khz[r])/khz[9];
}
// Milliwatts of the GPU at each row: at rest and, more, while it works. From the same measurements (1350, 915, 760 and 572 MHz), the others between them.
static const double idle[10]={0,120,130,159,215,235,265,330,390,450},works[10]={0,430,560,808,1306,1450,1767,2200,2700,3333};
struct Job {unsigned at;double work;int step;bool big,program,picture;};
struct Plant {
    Governor g;
    Ease e;
    Pictures p;
    Work kind=Wall;
    unsigned wish=100, held=0, top=9, now=1000000, row=9, to=9, turning=0, votes=0, voteUs=200;
    uint64_t busy=0;
    std::deque<Job> line;
    bool working=false;
    Job job{};
    double left=0;
    unsigned tuned=1000000, tunedBusy=0, lastProgram=0, lookAt=0;
    bool lift=false, called=false, steps=true;
    std::mt19937 dice{5};
    double power=0;
    unsigned from=1000000;
    uint64_t busyFrom=0;
    struct Shown {int asked,step;bool big;unsigned us;};
    std::vector<Shown> shown;
    std::vector<unsigned> took;                 // jobs of programs without a picture, from handing in to the end
    std::vector<unsigned> rows;
    Plant():rows(10) {g.level=9;g.cap=9;}
    double any(double a,double b) {return a+(b-a)*double(dice())/4294967295.;}
    void hand(Job j) {
        if (j.program) {if (now-lastProgram>=150000) {lift=true;called=true;}lastProgram=now;}
        line.push_back(j);
    }
    void tune() {
        const unsigned wall=now-tuned,worked=unsigned(busy)-tunedBusy;
        const bool alarm=p.alarm,over=wall>=Governor::window;
        const bool rouse=!over && (wish && !held ? e.rouses(worked,wall,row<top):g.roused(worked,top));
        const bool lifted=lift && (wish ? row<top:g.lifts(top));
        lift=false;
        if (!over && !rouse && !lifted && !alarm) return;
        p.alarm=0;
        unsigned want=g.next(worked,wall,now,400,top,khz,rouse && !wish,lifted);
        want=e.look({wish,Beat,now,wall,worked,over,lifted,rouse,alarm},p,top,want,to,khz);
        if (held) want=held;
        if (want!=to) {to=want;turning=now+voteUs;++votes;}
        g.level=to;
        p.told(to,khz[to],unsigned(busy),Beat,to<top ? Pictures::Low:Pictures::Full,e.longest(),e.seldom(Beat));
        tuned=now;tunedBusy=unsigned(busy);
    }
    void step() {
        if (turning && int(now-turning)>=0) {row=to;turning=0;}
        rows[row]+=50;
        if (!working && !line.empty()) {job=line.front();line.pop_front();left=job.work;working=true;}
        power+=idle[row]*50;
        if (working) {
            busy+=50;power+=works[row]*50;left-=50*gives(kind,row);
            if (left<=0) {
                working=false;
                if (job.picture) {shown.push_back({job.step,int(now/Beat),job.big,now-job.at});if (p.ended(unsigned(busy),now,steps ? Beat-now%Beat:0)) called=true;}
                else took.push_back(now-job.at);
            } else if (now%400<50 && p.overdue(unsigned(busy))) called=true;
        }
        if (called || now>=lookAt) {called=false;lookAt=now+(line.empty() && !working ? 4000:1000);tune();}
        now+=50;
    }
    void rest(unsigned us) {for (const unsigned end=now+us;int(end-now)>0;) step();}
    // At each step of the panel WHAT gives the pictures: after how long, and how much work. A small one is left out if the GPU is not done with the last one at the step.
    struct Ask {double after,work;bool big,program;};
    void film(unsigned us,const std::function<std::vector<Ask>(unsigned)> &what) {
        unsigned was=now/Beat,k=0;
        std::deque<Job> due;
        for (const unsigned end=now+us;int(end-now)>0;) {
            if (now/Beat!=was) {
                was=now/Beat;const bool free=!working && line.empty();
                for (const Ask &a:what(k++)) if (a.big || free) due.push_back({was*Beat+unsigned(a.after),a.work,int(was),a.big,a.program,true});
            }
            while (!due.empty() && int(now-due.front().at)>=0) {hand(due.front());due.pop_front();}
            step();
        }
    }
    void clear() {power=0;from=now;busyFrom=busy;votes=0;shown.clear();took.clear();for (unsigned &r:rows) r=0;}
    struct Sum {double rate,part,mw,mhz,votes,late,uneven;};
    Sum sum() const {
        Sum s{};const double t=now-from;
        s.rate=shown.size()*1e6/t;s.part=100*double(busy-busyFrom)/t;s.mw=power/t;s.votes=votes*60e6/t;
        for (unsigned r=1;r<10;r++) s.mhz+=rows[r]*double(khz[r])/1000/t;
        unsigned small=0,late=0,bigs=0,uneven=0;int asked=-1,step=-1;
        for (const Shown &x:shown) {
            if (!x.big) {++small;late+=x.step>x.asked;}
            else {if (bigs++) uneven+=x.step-step!=x.asked-asked;asked=x.asked;step=x.step;}
        }
        s.late=small ? 100.*late/small:0;s.uneven=bigs>1 ? 100.*uneven/(bigs-1):0;
        return s;
    }
};

using Ask=Plant::Ask;
struct Runs {Plant::Sum held,old,need;unsigned middle[3],longest[3],calls;};
static Runs run(const char *name,Work kind,unsigned settle,unsigned us,const std::function<void(Plant &,unsigned)> &go,unsigned wish=100)
{
    Runs r{};
    for (unsigned how=0;how<3;how++) {
        Plant p;p.kind=kind;p.wish=how==2 ? wish:0;p.held=how==0 ? 9:0;
        go(p,settle);p.clear();go(p,us);
        const auto s=p.sum();(how==0 ? r.held:how==1 ? r.old:r.need)=s;
        std::vector<unsigned> t=p.took;if (t.empty()) for (const auto &x:p.shown) t.push_back(x.us);
        std::sort(t.begin(),t.end());r.middle[how]=t[t.size()/2];r.longest[how]=t.back();r.calls=p.e.calls;
        printf("%-36s %-7s %6.1f pictures/s, busy %5.1f %%, %5.0f MHz, %5.0f mW, %4.0f changes a minute, %4.1f %% late, %4.1f %% uneven, middle %5u us, longest %5u\n",how ? "":name,how==0 ? "1350":how==1 ? "before":"by need",
            s.rate,s.part,s.mhz,s.mw,s.votes,s.late,s.uneven,r.middle[how],r.longest[how]);
    }
    return r;
}
int main()
{
    // The moving wallpaper: 30 big pictures a second that begin BEGIN after a step of the panel, and small ones at the other steps (27.3-1.1.7 and 1.1.8: where in a refresh the big ones begin is another
    // in every start, and wanders).
    const auto wall=[](double begin) {return [begin](Plant &p,unsigned us) {p.film(us,[&p,begin](unsigned k) -> std::vector<Ask> {
        switch (k%4) {
        case 0: return {{begin+p.any(-300,300),6400*p.any(.94,1.08),true,false}};
        case 1: if (begin>1500 && p.any(0,3)>1) return {};[[fallthrough]];
        default: return {{300+p.any(0,300),1300*p.any(.7,1.4),false,false}};
        }
    });};};
    const auto every=[](double work,double jitter,double after,unsigned steps,bool program) {return [=](Plant &p,unsigned us) {p.film(us,[=,&p](unsigned k) -> std::vector<Ask> {
        if (k%steps) return {};
        return {{after+p.any(0,400),work*p.any(1-jitter,1+jitter),work>3000,program}};});};};
    // Pictures at each step for ON, then nothing for OFF; the same in a film; jobs of a program without pictures, GAP apart.
    const auto burst=[](double work,unsigned on,unsigned off,bool program) {return [=](Plant &p,unsigned us) {for (const unsigned end=p.now+us;int(end-p.now)>0;) {
        p.film(on,[=,&p](unsigned) -> std::vector<Ask> {return {{600+p.any(0,400),work*p.any(.9,1.1),false,program}};});p.rest(off);}};};
    const auto filmAnd=[](double work) {return [=](Plant &p,unsigned us) {p.film(us,[=,&p](unsigned k) -> std::vector<Ask> {
        if (k%360<60) return {{600+p.any(0,400),work*p.any(.9,1.1),false,false}};if (k%4) return {};return {{1000,4000,true,true}};});};};
    const auto jobs=[](double work,unsigned gap,unsigned on,unsigned off) {return [=](Plant &p,unsigned us) {for (const unsigned end=p.now+us;int(end-p.now)>0;) {
        for (const unsigned to=p.now+on;int(to-p.now)>0;) {p.hand({p.now,work,0,false,true,false});do p.step(); while (p.working || !p.line.empty());p.rest(gap);}
        p.rest(off);}};};
    const auto same=[](const Runs &r) {return r.need.rate>r.held.rate*0.995 && r.need.late<=r.held.late+0.05 && r.need.uneven<=r.held.uneven+1;};

    // Films. In Safari it is as it was measured: 850 mW before, 280 at 572 MHz.
    for (const auto &[name,work,steps]:{std::tuple<const char *,double,unsigned>{"film in Safari, 30 a second",4000,4},{"film in Safari, 24 a second",5000,5},{"film in Safari, 60 a second",2000,2}}) {
        const auto r=run(name,Film,3000000,20000000,every(work,.12,1000,steps,true));
        assert(same(r) && r.old.mw>800 && r.old.mw<900 && (steps==5 ? r.need.mw<430:r.need.mw<300 && r.need.mhz<600) && r.need.votes<40);          // at 24 some end just at a step with 572 MHz
    }
    {const auto r=run("lock screen, big ones at the step",Wall,8000000,30000000,wall(600));assert(same(r) && r.need.mw<r.old.mw*0.9 && r.need.votes<=60);}
    {const auto r=run("lock screen, big ones between",Wall,8000000,30000000,wall(3500));assert(same(r) && r.need.mw<r.old.mw*0.65 && r.need.votes<=60);}
    // At every step of the panel: dragging, scrolling. A heavy page has the highest clock, as it must.
    {const auto r=run("a window dragged",Shader,1000000,10000000,every(2200,.15,500,1,false));assert(same(r) && r.need.mw<r.old.mw*0.7 && r.need.votes<=60);}
    {const auto r=run("a light page scrolled",Shader,1000000,10000000,every(3000,.2,700,1,true));assert(same(r) && r.need.mw<r.old.mw*0.8 && r.need.votes<=90);}
    {const auto r=run("a heavy page scrolled",Shader,1000000,10000000,every(6500,.1,700,1,true));assert(same(r) && r.need.mhz>1340 && r.need.votes<=12);}
    // What comes suddenly. The first picture finds a low clock and may be late, as before after a rest.
    {const auto r=run("Mission Control, 0.5 s every 2.5 s",Shader,5000000,40000000,burst(5500,500000,2000000,false));assert(r.need.late<=r.old.late+0.3 && r.need.rate>r.old.rate*0.99 && r.need.mw<r.old.mw*0.85);}
    {const auto r=run("flicks, 0.6 s of 4 ms, 0.4 s none",Shader,3000000,20000000,burst(4000,600000,400000,true));assert(same(r) && r.need.mw<r.old.mw && r.need.votes<=240);}
    {const auto r=run("film, 0.5 s of 5.5 ms every 3 s",Shader,3000000,30000000,filmAnd(5500));assert(r.need.late<=2./60*100 && r.need.rate>r.old.rate*0.985 && r.need.mw<r.old.mw*0.8);}
    // Work without pictures: as quick as before, whatever the gaps.
    const auto quick=[](const Runs &r) {return r.need.rate+1e-9>=r.old.rate*0.999 && r.middle[2]<=r.middle[1] && r.longest[2]<=r.longest[1]+200;};
    {const auto r=run("calculating, 8 ms after 8 ms",Shader,1000000,10000000,jobs(8000,50,10000000,0));assert(quick(r) && r.need.mhz>1349);}
    {const auto r=run("calculating, 5 ms and 7 ms none",Shader,1000000,10000000,jobs(5000,7000,10000000,0));assert(quick(r) && r.need.mhz>1349);}
    {const auto r=run("calculating 1 s, 0.1 s none",Shader,1000000,10000000,jobs(3000,500,1000000,100000));assert(quick(r) && r.need.mhz>1349);}
    {const auto r=run("calculating 1 s, 1 s none",Shader,1000000,20000000,jobs(3000,500,1000000,1000000));assert(quick(r) && r.need.mw<r.old.mw);}
    for (const unsigned work:{500u,2000u,8000u}) {char n[40];snprintf(n,sizeof n,"%u us after 2 s",work);const auto r=run(n,Shader,4000000,40000000,jobs(work,100,100,2000000));assert(quick(r) && r.need.mw<=r.old.mw+1);}
    {const auto r=run("2 ms every 0.3 s",Shader,4000000,20000000,jobs(2000,100,100,300000));assert(quick(r) && r.need.mw<=r.old.mw+1);}
    {const auto r=run("2 ms every 0.1 s",Shader,4000000,20000000,jobs(2000,100,100,100000));assert(quick(r) && r.need.mw<=r.old.mw*1.02);}
    // Somebody calculates beside a film for a second of every three: 10 ms of work, 2 ms none. He has the highest clock after a window, and the film goes on.
    {
        const auto r=run("film, and somebody calculates",Shader,3000000,30000000,[&](Plant &p,unsigned us) {p.film(us,[&p](unsigned k) -> std::vector<Ask> {
            if (k%360<120 && k%4==1) p.hand({p.now,20000,0,false,true,false});if (k%4) return {};return {{1000,3000,true,true}};});});
        assert(r.need.rate>r.held.rate*0.99 && r.middle[2]<=r.middle[1]*1.03 && r.need.mw<r.old.mw*0.85);
    }
    // How many percent of their time the pictures may take: less, and the clock is higher. Nothing is lost at any.
    {
        double last=0;
        for (const unsigned wish:{120u,100u,80u,60u}) {const auto r=run(wish==120 ? "dragged, 120 %":wish==100 ? "100 %":wish==80 ? "80 %":"60 %",Shader,1000000,10000000,every(2200,.15,500,1,false),wish);assert(same(r) && r.need.mhz>=last-1);last=r.need.mhz;}
    }
    // Hot, saving, switched off in the middle, a panel whose steps nobody knows, and clocks that go round.
    {
        Plant p;p.kind=Film;const auto film=every(4000,.1,1000,4,true);
        film(p,3000000);assert(p.to==3 && p.e.on && p.e.base==3);
        p.top=2;film(p,200000);assert(p.to<=2 && !p.e.on);p.top=9;film(p,3000000);assert(p.to==3);
        p.wish=0;film(p,2000000);assert(p.to==9 && !p.e.on && p.e.why==Ease::Off);p.wish=100;film(p,3000000);assert(p.to==3);
        p.steps=false;film(p,3000000);p.clear();film(p,10000000);const auto s=p.sum();assert(p.to<=6 && s.uneven<1 && s.rate>29.8);
        Plant q;q.kind=Film;q.now=q.tuned=q.from=~0u-5000000;q.busy=~0u-300000;q.tunedBusy=unsigned(q.busy);q.p.from=unsigned(q.busy);q.p.turned=unsigned(q.busy);
        film(q,3000000);assert(q.to==3);film(q,6000000);assert(q.to==3 && q.e.on);
    }
    // What decides, one thing at a time: pictures made at ROW, each {step of the panel, after it, WORK at the highest clock}, again after PERIOD steps; and the row that is chosen for them.
    {
        struct Made {unsigned step,after,work;};
        struct Stream {
            Pictures p;Ease e;unsigned at=Beat*100,busy=0;
            void feed(const std::vector<Made> &m,unsigned period,unsigned times,unsigned row) {
                p.told(row,khz[row],busy,Beat,row<9 ? Pictures::Low:Pictures::Full,2000000,false);
                for (unsigned i=0;i<times;i++,at+=period*Beat) for (const Made &x:m) {
                    const unsigned us=unsigned(uint64_t(x.work)*khz[9]/khz[row]),now=at+x.step*Beat+x.after+us;
                    busy+=us;p.ended(busy,now,Beat-now%Beat);
                }
            }
            unsigned look(unsigned wish=100,unsigned level=9) {return e.look({wish,Beat,at,50000,5000,true,false,false,false},p,9,9,level,khz);}
        };
        const auto row=[](const std::vector<Made> &m,unsigned period,unsigned made=9,unsigned wish=100) {Stream s;s.feed(m,period,40/period+4,made);return s.look(wish);};
        assert(row({{0,600,4000}},4)==3);                                       // a film: all a step later, and as even as before
        assert(row({{0,5000,2900}},4)==8);                                      // a small one may not be later
        assert(row({{0,600,5000},{1,300,500}},4)==6);                           // the small one after it would find the GPU busy
        assert(row({{0,600,5000},{4,3400,5000}},8)==6);                         // one later and the other not
        assert(row({{0,600,3800}},2,3)==4);                                     // one at every second step, late at 572 MHz: an animation that has become slow, and no film
        assert(row({{0,600,2600}},1)==4 && row({{0,600,2600}},1,9,60)==8 && row({{0,600,2600}},1,9,150)==3);     // the share of the time, and the percentage that is asked for
        // WindowServer makes fewer since the last step down, for whatever reason: up again, and not there for a while.
        Stream s;s.feed({{0,600,2900}},1,40,9);unsigned r=s.look();assert(r==5);
        for (unsigned i=0;i<8;i++) {s.feed({{0,600,2200}},1,8,r);r=s.look(100,r);}
        assert(r==4 && s.e.lowered==1);
        for (unsigned i=0;i<3;i++) {s.feed({{0,600,2200}},2,4,r);r=s.look(100,r);}
        assert(r==5 && s.e.raised==1 && s.e.barFor[4]==Ease::barFirst);
        for (unsigned i=0;i<12;i++) {s.feed({{0,600,2200}},1,8,r);r=s.look(100,r);assert(r==5);}
        for (unsigned i=0;i<8;i++) {s.feed({{0,600,2200}},1,8,r);r=s.look(100,r);}
        assert(r==4);
    }
    // One picture by hand: its work at two clocks, and the ring.
    {
        Pictures p;p.told(3,572000,0,8352,Pictures::Low,2000,false);
        assert(!p.ended(1000,1000,0) && !p.count);                                                  // the first after a start says nothing
        p.ended(5000,6000,2352);assert(p.count==1 && p.ones[0].start==2000 && p.ones[0].us==4000 && p.ones[0].work==4000ull*572/1350 && p.ones[0].step==8352 && p.ones[0].row==3 && p.in[1][2]==1 && p.ends[1][2]==1);
        assert(!p.overdue(5000) && !p.overdue(5000+6300) && p.overdue(5000+6400) && !p.overdue(5000+6500) && p.alarm);       // 2.7 ms of work, a fifth more than 2 and 0.3: once
        p.told(9,1350000,5000+6400,8352,Pictures::Full,2000,false);p.ended(5000+8400,16000,0);
        assert(p.ones[1].work==(6400ull*572000+2000ull*1350000)/1350000 && !p.ones[1].row && !p.ones[1].step && p.in[0][7]==0 && p.in[0][5]+p.in[0][6]==1);
        p.ended(20000,900000,0);assert(p.count==2);                                                 // after a pause
        // A film's rhythm is over: two within a refresh and a half.
        p.alarm=0;p.told(3,572000,20000,8352,Pictures::Low,2000,true);assert(!p.ended(23000,933000,0) && p.ended(26000,941000,0) && !p.ended(29000,950000,0));
        p.alarm=0;p.told(9,1350000,29000,8352,Pictures::Full,2000,true);assert(!p.ended(31000,958000,0) && !p.overdue(90000));   // at the highest clock nobody calls
        // Seventy percent of a refresh and more, with one at each step: that is when the GPU had better stay on. Whoever asked for it is called for the first of them only.
        assert(p.tight==16000);p.tight=0;                                                           // the one of 8400 above
        p.rests=1;
        assert(!p.ended(36800,966400,0) && !p.tight && p.ended(42700,974800,0) && p.tight==974800 && !p.rests);     // 5800 and 5900 of 8352
        assert(!p.ended(49000,983200,0) && p.tight==983200);
        p.rests=1;assert(!p.ended(56000,1000000,0) && p.tight==983200 && p.rests);                                  // as long, but at every second step
        p.alarm=p.rests=0;assert(!p.ended(63000,1008000,0) && p.tight==1008000);                                    // nobody asked
    }
    // When the next step is (PanelClock.h): from the last beat that was told, for four of them, and across the clock's end.
    {
        PanelClock c{};c.restart(1952);c.period=8352144;assert(!c.left(5));
        c.edge=10000;assert(c.left(9000)==1000 && c.left(10000)==8352 && c.left(10001)==8351 && c.left(10000+8352*3+1)==8351 && !c.left(10000+8352*5) && c.left(1648)==8352 && c.left(1000)==648);
        c.edge=300;assert(c.left(~0u-99)==400);
    }
    puts("PASS the GPU's clock by need");
}

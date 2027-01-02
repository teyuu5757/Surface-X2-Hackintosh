// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The panel's refresh follows what is shown (PanelFollow.h), on the desktop of pace.cpp: the code of the engine, the broker and the scanout as they are, a
// panel whose refreshes vary in length, and what programs show. Everything is run twice, at a fixed 120 Hz and with refreshes that follow, and the rule is
// that no picture comes later than at the fixed rate, counted from the system's beat for which it was drawn.
#ifndef NINETY
#define FAST
#endif
#define main paceMain
#pragma clang diagnostic ignored "-Wreturn-type"
#include "pace.cpp"
#undef main
#include <algorithm>
#include <functional>

namespace {
constexpr unsigned periodNs=PanelClock::refresh(rows==2602 ? 90:120);
// What is shown: whether there is something new at AT, the time of a beat since the start, in microseconds.
using Content=std::function<bool(double at)>;
static Content film(double hz) {return [hz,last=-1.0](double at) mutable {const double n=std::floor(at*hz/1e6+1e-6);const bool is=n!=last;last=n;return is;};}
static Content every(unsigned beats) {return [beats,n=0u](double) mutable {return !(n++%beats);};}
static bool never_(double) {return false;}
// A text cursor that blinks beside it: two pictures in a row every 0.53 seconds [measured, 27.3-1.1.19].
static Content caret(Content what) {return [what,n=0u](double at) mutable {const unsigned i=n++%63;return bool(int(what(at))|int(i<2));};}
struct Part {double until;Content what;};
static Content then(std::vector<Part> parts) {return [parts,i=size_t(0)](double at) mutable {while (i+1<parts.size() && at>=parts[i].until) ++i;return parts[i].what(at);};}

struct Result {
    std::vector<double> delay;          // of each picture, from its beat, in steps
    std::vector<unsigned> begins,shown;
    unsigned moves=0,moveGap=0;
    PanelFollow follow{};
};
struct Flow : World {
    Content what;
    bool on;
    std::vector<unsigned> beats,shown;
    unsigned start=0;
    Flow(const Load &l,Content c,bool follows,bool atOnce=false) : World(l),what(std::move(c)),on(follows) {
        live=atOnce;
        most=unsigned(uint64_t(PanelFollow::longest)*refresh/rows);panel.at(0x3927c)=PanelFollow::longest*3000;
        pace.clock.period=periodNs;
        nextFrame=never;
    }
    void tick() {
        const unsigned at=now;
        if (!start) start=now;
        scan.serviceCursor();
        layer.applyMotion(scan);
        if (b.nativePending() || scan.pointerWaits()) turn();
        if (on && !engine.follow.on && ticks==20) engine.follow.begin(periodNs,rows,PanelFollow::longest,panel.at(0x390ac));
        must(engine.followed(now/1000),"the new length of the refreshes was not taken");
        ++ticks;
        // WindowServer begins one millisecond after its beat, if anything has changed.
        if (what(double(at-start))) {nextFrame=now+1000;beats.push_back(at);}
        unsigned left;
        auto &f=engine.follow;
        if (f.on) left=f.beat(now);
        else left=pace.clock.next(panel.get(0x390b0),panelHeight);
        timer=now+left+lag();
    }
    static void must(bool good,const char *why) {if (!good) {printf("FAIL %s\n",why);exit(1);}}
    Result go(double seconds) {
        const uint64_t end=uint64_t(seconds*1e6);
        unsigned flips=t.flips;
        for (uint64_t elapsed=0;elapsed<end;) {
            const unsigned before=now;
            if (endTimer!=never && int(now-endTimer)>=0) {endTimer=never;engine.endLong();}
            else if (int(now-timer)>=0) tick();
            else if (flipTimer!=never && int(now-flipTimer)>=0) turn();
            else if (!swaps.empty()) {swaps.pop_front();blit();}
            else {
                unsigned next=100;
                for (const unsigned at : {endTimer,timer,flipTimer}) if (at!=never && at-now<next) next=at-now;
                advance(next ? next:1);
            }
            elapsed+=now-before;
            if (t.flips!=flips) {must(t.flips==flips+1,"two pictures at once");flips=t.flips;shown.push_back(lastFlip);}
            must(b.dpu.enabled==2 && !b.p.error && !t.cpu,"the display engine was given up");
        }
        Result r;
        for (size_t i=0;i<shown.size();++i) r.delay.push_back(double(shown[i]-beats[i])*1000/periodNs);
        r.begins=begins;r.shown=shown;r.moves=t.moves;r.moveGap=t.moveGap;r.follow=engine.follow;
        return r;
    }
};
struct Case {
    const char *name;
    Load load;
    std::function<Content()> what;
    double seconds;
    double hzMost;                      // refreshes in a second, at most, after the first second
    double even;                        // steps of every refresh after the first second, 0: they vary
    unsigned half;                      // pictures that may come half a step later
    double stands=0;                    // most that the time of a picture on the panel may differ from the others', in steps, from the third second on; 0: not asked
};
// The shortest and the longest time that a picture stood, in ms, and how far they are spread (the standard deviation), from the third second on.
struct Stood {double least=1e9,most=0,spread=0;};
static Stood stood(const Result &r) {
    Stood s;double sum=0,squares=0;unsigned n=0;
    for (size_t i=1;i<r.shown.size();++i) {
        if (r.shown[i-1]-r.begins[0]<2500000) continue;
        const double ms=double(r.shown[i]-r.shown[i-1])/1000;
        s.least=std::min(s.least,ms);s.most=std::max(s.most,ms);sum+=ms;squares+=ms*ms;++n;
    }
    s.spread=n ? std::sqrt(std::max(0.,squares/n-sum/n*sum/n)):0;
    return s;
}
static double seed(unsigned) {return 0;}
}
int main() {
    (void)seed;(void)paceMain;
    const Load idle={"",3000,0,true,false,0},mouse={"",3000,0,true,true,0},heavy={"",4000,9000,true,false,0};
    const auto late=[](Load l,unsigned us) {l.late=us;return l;};
#ifdef NINETY
    for (bool live : {false,true}) {
        {   // The mouse ends a refresh before a picture joins it.
            Load l=mouse;l.mouseEvery=33000;
            auto *w=new Flow(l,film(60),true,live);
            w->mouseAt=w->now+2009000;
            const auto r=w->go(4);
            Flow::must(!r.follow.odd,"a joined picture counted a short refresh as a long one");
            delete w;
        }
        for (bool resumed : {false,true}) {
            auto *w=new Flow(idle,resumed ? then({{2e6,never_},{3e6,film(60)}}):film(60),true,live);
            auto &d=w->engine;
            auto &f=d.follow;
            if (!resumed) {     // Two steps at 120 are one line more than a pair at 90.
                w->most=3904*refresh/rows;w->panel.at(0x3927c)=3904*3000;
                f.begin(PanelClock::refresh(120),1952,3904,0);
                d.unfollow();
                f.begin(periodNs,rows,f.most,0);
            }
            w->go(resumed ? 2.7:1.7);
            Flow::must(f.pair && f.most==f.want && !f.odd,"PAIR used the new length before it took effect");
            delete w;
        }
        for (int change : {135,136,137}) {     // Miss either picture, or fill the empty step.
            auto *w=new Flow(idle,[n=0,change](double) mutable {const int i=n++;return (i%3!=2)!=(i==change);},true,live);
            const auto r=w->go(1.7);
            Flow::must(r.follow.pair && *std::max_element(r.delay.begin(),r.delay.end())<1.56,"one picture broke PAIR");
            delete w;
        }
        for (bool paired : {false,true}) {
            auto *w=new Flow(idle,then({{2e6,film(paired ? 60:54)},{5e6,film(54)}}),true,live);
            const auto r=w->go(5);
            Flow::must(!r.follow.pair && stood(r).most<2.06*refresh/1000,"two, two, one was taken for PAIR");
            delete w;
        }
        {   // One, one, two, two has the same average, but the pictures no longer alternate.
            Load l=idle;l.draw=4000;
            auto *w=new Flow(l,[n=0](double) mutable {const int i=n++;return i<180 ? i%3!=2:i%6<3 || i%6==4;},true,live);
            const auto r=w->go(5);
            Flow::must(!r.follow.pair && stood(r).most<2.06*refresh/1000,"PAIR held a picture for two and a half steps");
            delete w;
        }
    }
    const Case cases[]={
        {"nothing moves",idle,[]{return Content(never_);},6,30.1,3,0},
        {"a film, 24 pictures",idle,[]{return film(24);},20,49,0,0},
        {"a film, 23.976",idle,[]{return film(23.976);},40,49,0,0},
        {"a film, 25 pictures",idle,[]{return film(25);},20,50,0,0},
        {"a film, 30 pictures",idle,[]{return film(30);},20,31,0,0},
        {"every two steps",idle,[]{return every(2);},12,45,2,0},
        {"a film, 50 pictures",idle,[]{return film(50);},20,90,0,0},
        {"a film, 59.94 pictures",idle,[]{return film(59.94);},40,61,0,~0u,.52},
        {"a film, 60 pictures",idle,[]{return film(60);},40,61,0,~0u,.52},
        {"scrolling",idle,[]{return film(200);},6,90,1,0},
        {"scrolling, stop, scrolling",idle,[]{return then({{2e6,film(200)},{5e6,never_},{6e6,film(200)},{8e6,never_},{9e6,film(200)}});},9,70,0,0},
        {"a film at 60, then scrolling",idle,[]{return then({{4.013e6,film(60)},{6e6,film(200)},{9e6,film(60)},{10e6,film(200)}});},10,90,0,~0u},
        {"a caret and typing",idle,[]{return then({{4e6,film(2)},{8e6,film(9)}});},8,36,0,0},
        {"scrolling, heavy drawing",heavy,[]{return film(200);},8,90,0,0},
        {"a film at 60, the mouse moves",mouse,[]{return film(60);},6,90,0,0},
        {"timers 300 us late, 60",late(idle,300),[]{return film(60);},20,61,0,~0u,1.6},      // one in twenty seconds is missed
    };
#else
    const Case cases[]={
        {"nothing moves",idle,[]{return Content(never_);},6,31,4,0},
        {"a film, 24 pictures",idle,[]{return film(24);},12,48.5,0,0},
        {"the same in step with the panel",idle,[]{return every(5);},12,48,2.5,0},
        {"20 pictures",idle,[]{return every(6);},12,40.1,3,0},
        {"12 pictures",idle,[]{return every(10);},12,48,2.5,0},
        {"seven steps, then four",idle,[]{return then({{2e6,every(7)},{5e6,every(4)}});},5,50,0,0},
        {"a film, then two, two, three",idle,[]{return then({{2e6,every(5)},{2e6+4*refresh,every(2)},{4e6,every(3)}});},4,50,0,0},
        {"a film, 23.976",idle,[]{return film(23.976);},40,50,0,0},
        {"a film, 25 pictures",idle,[]{return film(25);},12,56,0,0},
        {"a film, 30 pictures",idle,[]{return film(30);},12,31,0,0},
        {"a film, 48 pictures",idle,[]{return film(48);},12,50,0,0},
        {"a film, 50 pictures",idle,[]{return film(50);},12,52,0,0},
        {"a film, 59.94 pictures",idle,[]{return film(59.94);},20,62,0,0},
        {"a film, 60 pictures",idle,[]{return film(60);},20,62,0,0},
        {"100 pictures",idle,[]{return film(100);},8,121,0,0},
        {"scrolling, 119.73 pictures",idle,[]{return film(200);},6,121,1,0},
        {"scrolling, stop, scrolling",idle,[]{return then({{2e6,film(200)},{5e6,never_},{6e6,film(200)},{8e6,never_},{9e6,film(200)}});},9,90,0,0},
        {"a caret and typing",idle,[]{return then({{4e6,film(2)},{8e6,film(9)}});},8,36,0,0},
        {"a film at 60 and a caret",idle,[]{return caret(film(60));},20,63,0,0},
        {"a film at 24 and a caret",idle,[]{return caret(film(24));},20,53,0,24},        // a cursor in the middle of a film's refresh of two and a half steps
        {"a film at 30 and a caret",idle,[]{return caret(film(30));},20,36,0,0},
        {"a film, then scrolling",idle,[]{return then({{4.013e6,film(24)},{6e6,film(200)},{9e6,film(24)},{10e6,film(200)}});},10,90,0,2},
        {"a film at 60, heavy drawing",heavy,[]{return film(60);},10,121,0,0},
        {"scrolling, heavy drawing",heavy,[]{return film(200);},8,121,0,0},
        {"a film, the mouse moves",mouse,[]{return film(24);},6,121,0,0},
        {"timers 300 us late, 60",late(idle,300),[]{return film(60);},12,62,0,0},
        {"timers 300 us late, 50",late(idle,300),[]{return film(50);},12,53,0,0},
        {"timers 1 ms late, 24",late(idle,1000),[]{return film(24);},12,60,0,2},
    };
#endif
    bool good=true;
    for (const auto &c : cases) {
        Result r[2];
        for (const bool on : {false,true}) {
            auto *w=new Flow(c.load,c.what(),on);
            r[on]=w->go(c.seconds);
            delete w;
        }
        const auto &fixed=r[0],&now=r[1];
        // Refreshes, after the first two seconds: four pictures with their distance are to be seen first.
        double least=1e9,longest=0,sum=0;
        unsigned n=0;
        for (size_t i=1;i<now.begins.size();++i) {
            if (now.begins[i-1]-now.begins[0]<2000000) continue;
            const double steps=double(now.begins[i]-now.begins[i-1])*1000/periodNs;
            least=std::min(least,steps);longest=std::max(longest,steps);sum+=steps;++n;
        }
        const double hz=n/(sum*periodNs/1e9);
        // The delay of each picture, beside that at the fixed rate.
        double most=0,mostNow=0;
        for (double d : fixed.delay) most=std::max(most,d);
        unsigned later=0,halves=0,muchLater=0;
        for (double d : now.delay) {mostNow=std::max(mostNow,d);later+=d>most+.06;halves+=d>most+.06 && d<=most+.56;muchLater+=d>most+.56;}
        bool fine=least>.99 && longest<4.02 && hz<=c.hzMost && !muchLater && halves<=c.half && now.delay.size()+1>=fixed.delay.size();
        if (c.even) fine=fine && least>c.even-.02 && longest<c.even+.02;
        if (c.load.mouse) fine=fine && now.moves+3>=fixed.moves && now.moveGap<=fixed.moveGap+500;
        const Stood was=stood(fixed),is=stood(now);
        if (c.stands) fine=fine && is.most-is.least<c.stands*periodNs/1e6;
        good=good && fine;
        printf("%s %-30s %5.1f Hz, refreshes of %.2f to %.2f steps, pictures %zu of %zu, delay at most %.2f and %.2f steps, later %u; ends by clock %u, at most %u us late, begun anew %u, odd %u; a picture stands for %.1f to %.1f ms (spread %.2f), at the fixed rate %.1f to %.1f (%.2f)\n",
               fine ? "ok  ":"FAIL",c.name,hz,least,longest,now.delay.size(),fixed.delay.size(),most,mostNow,later,now.follow.cuts,now.follow.cutMost,now.follow.rebased,now.follow.odd,
               is.least,is.most,is.spread,was.least,was.most,was.spread);
    }
#ifdef NINETY
    {   // Where in its step a film's picture was handed in: drawn in 3 ms behind the beat's first, and copied, that is before the half.
        auto *w=new Flow(idle,film(24),true);
        w->go(5);
        const auto *q=w->engine.follow.quarters;
        Flow::must(q[0]+q[1]+q[2]+q[3]>100 && q[1]+q[2]>100 && !q[3],"when the pictures were handed in");
        delete w;
    }
    assert(good);
    puts("PASS at 90 Hz, too");
    return 0;
#endif
    // Something begins to move at any moment of a film, and anything at all: pieces of everything above, one after another.
    unsigned halves=0,later=0,pictures=0,films=0;
    const auto both=[&](const Load &l,const std::function<Content()> &what,double seconds,bool atOnce=false) {
        Result r[2];
        for (const bool on : {false,true}) {auto *w=new Flow(l,what(),on,atOnce);r[on]=w->go(seconds);delete w;}
        double most=0;
        for (double d : r[0].delay) most=std::max(most,d);
        unsigned half=0;
        for (double d : r[1].delay) {half+=d>most+.06 && d<=most+.56;later+=d>most+.56;}
        halves+=half;pictures+=r[1].delay.size();
        double least=9,longest=0;
        for (size_t i=2;i<r[1].begins.size();++i) {const double s=double(r[1].begins[i]-r[1].begins[i-1])*1000/periodNs;least=std::min(least,s);longest=std::max(longest,s);}
        Flow::must(least>.99 && longest<4.02 && r[1].delay.size()+2>=r[0].delay.size() && !r[1].follow.odd,"a refresh was too short or too long");
        return half;
    };
    for (unsigned i=0;i<20;++i) {
        const double at=4e6+i*periodNs/4000.;
        const unsigned half=both(idle,[at]{return then({{at,every(5)},{at+1e6,film(200)}});},6);
        films+=half!=0;
        if (half>2 || later) printf("at %.1f ms: %u half a step later, %u more\n",at/1000,half,later);
        Flow::must(half<=2 && !later,"more than the first two pictures were later");
    }
    Flow::must(films>=1 && films<=4,"how often the first picture after a film is half a step later");
    unsigned seed=7;
    const auto any=[&](unsigned n) {seed=seed*1103515245u+12345u;return (seed>>16)%n;};
    halves=pictures=0;
    for (unsigned round=0;round<60;++round) {
        std::vector<Part> parts;
        constexpr double rates[]={2,9,15,20,24,25,30,48,50,60,75,100,200};
        double until=0;
        for (unsigned i=0;i<8;++i) {until+=2e5+any(20)*1e5;parts.push_back({until,any(5) ? film(rates[any(13)]):Content(never_)});}
        Load l=any(3) ? idle:heavy;
        l.mouse=!any(6);
        (void)both(l,[parts]{return then(parts);},until/1e6,round&1);
    }
    printf("anything after anything: %u pictures, %u half a step later, %u more than that; a film that is interrupted: the first picture is later in %u of 20 cases\n",pictures,halves,later,films);
    Flow::must(!later && halves*200<pictures,"pictures came later");
    for (bool live : {false,true}) {
        Flow::must(!both(idle,[]{return then({{2e6,every(2)},{4e6,every(10)}});},4,live),"the longer limit held the picture that brought it");
        Load l=idle;l.replace=true;
        auto *w=new Flow(l,every(5),true,live);
        auto &d=w->engine;
        while (!d.follow.riding && w->now<2000000) w->go(.001);
        assert(d.follow.riding);
        if (live) {
            w->advance(300000);    // the next look begins the count anew
            assert(d.advance()==1);
        } else assert(d.restore());
        Flow::must(!d.follow.riding && w->most==d.follow.us(d.follow.most),"lost the length of a pending flip");
        delete w;
    }
    {   // The timer comes just before the picture is taken.
        auto *w=new Flow(idle,every(1),true);
        w->go(1);
        auto &d=w->engine;
        assert(d.waiting() && !d.follow.slow && d.followed(w->now/1000));
        Flow::must(!d.follow.slow,"a picture for the next step counted as a long rest");
        delete w;
    }
    {   // After a rest a flip joins a pointer just as its overdue cut is made.
        auto *w=new Flow(idle,never_,true);
        auto &d=w->engine;
        auto &f=d.follow;
        w->go(1);
        w->advance(w->lines-w->now+refresh+1000);
        assert(d.cursor(w->picture.data(),100,100,32,32,true,true) && f.cutAt);
        w->advance(f.cutAt-w->now+500);
        assert(d.post(1));
        Flow::must(!f.cutAt,"a joined flip asked to end the same refresh twice");
        w->advance(refresh/2);
        assert(d.advance()==1 && w->t.flips==1 && w->t.moves==1);
        d.unfollow();
        f.begin(periodNs,rows,f.most,d.get(d.frame));
        assert(d.followed(w->now/1000));
        Flow::must(f.beat(w->now)<refresh,"a move before unfollow skipped a beat after begin");
        delete w;
    }
    // Ninety minutes on one clock, through the wrap of the microseconds.
    const auto mixed=[] {return Content([n=0u](double) mutable {
        constexpr unsigned gaps[]={2,10,0,1,3,5,0,4};
        const unsigned gap=gaps[n/1200%8];
        ++n;
        return gap && !(n%gap);
    });};
    pictures=0;
    Flow::must(!both(idle,mixed,90*60,true) && !later,"a picture was late in ninety minutes");
    printf("ninety minutes through the clock wrap: %u pictures\n",pictures);
    assert(good);
    puts("PASS the refresh follows what is shown, and no picture comes later");
}

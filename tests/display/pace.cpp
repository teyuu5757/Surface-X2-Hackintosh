// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// rc25. A second of a desktop at 60 Hz, several times over: the code of the
// scanout, of the broker and of the display engine as they are, on a clock of
// this test's own. The panel takes a flush at its refresh and nowhere else, the
// GPU runs one thing after another, WindowServer hands a frame's commands to it
// and swaps the frame at once, the copy to the panel's picture runs behind them,
// and the mouse reports 125 times a second. Counted is what the panel shows.
//
// rc26: the panel as measured on the Surface, and what may differ there from
// what the code assumes: late timers, the line at which a flush is taken, and
// what a second write of the flush register means. rc25 kept 59.7 moves a second
// without any of that and fell to 26-51 with it; the user saw the pointer stutter.
#define SURFACE_M7 1
#define M6_TABLET 1
#include "../../drivers/display/SurfaceScanout.h"
#include "../../drivers/display/DisplayEngine.h"
#include <cassert>
#include <cstdio>
#include <deque>
#include <vector>
using namespace m7;

namespace {
// The panel of the Surface as its journal has it (rc25): 59.865 Hz, 3904 lines, 1920 of them visible.
// 27.3-0.0.2, FAST: the same with half the lines, 119.73 Hz (PanelRate.h).
#ifdef NINETY                   // 27.3-1.1.8, 89.82 Hz
constexpr unsigned refresh=11133,rows=2602,first=682;
#elif defined(FAST)
constexpr unsigned refresh=8352,rows=1952,first=32;
#else
constexpr unsigned refresh=16704,rows=3904,first=40;
#endif
constexpr unsigned never=~0u;
struct World;
World *world;
struct Panel {
    unsigned regs[0x46000/4]{};
    unsigned frames=0;
    unsigned &at(unsigned i) {return regs[i/4];}
    unsigned get(unsigned i);
    void set(unsigned i,unsigned v);
    bool live() {return true;}
    unsigned stamp();
    void soon(unsigned us);
    void pause();
    void carry();
    void saw(unsigned what,unsigned line);
    unsigned glyphAddress(unsigned i) const {return 0x90000000+65536*i;}
    void upload(unsigned,const uint8_t *,unsigned,unsigned,unsigned) {}
    Panel() {
        at(0x39008)=3000u<<16;at(0x3900c)=rows*3000;at(0x3901c)=first*3000+40;at(0x3926c)=1;at(0x150fc)=0x30000;at(0x390a8)=3;
        for (unsigned i=0;i<2;i++) {
            const unsigned pipe=0x4000+i*0x2000;
            at(pipe+20)=0xb0000000;at(pipe+36)=packedRow;at(pipe+48)=0x237ff;at(pipe+52)=0x03020001;
            at(0x44004+i*4096)=(panelHeight<<16)|1440;at(0x15000+i*4)=0x100002d;
        }
    }
};
struct Load {
    const char *name;
    unsigned draw,more;     // GPU time of a frame, and of every third one on top
    bool frames,mouse;
    unsigned every;         // WindowServer's own pace, 0: with the display's tick
    // What the Surface may do otherwise than assumed: timers that come late by up
    // to LATE, a flush taken DRAIN after the counter of lines starts again (or
    // before), and a flush register that takes a word in place of the one before.
    unsigned late=0;
    int drain=0;
    bool replace=false;
    unsigned mouseEvery=8000;
    unsigned ahead=2;       // swaps it may be ahead of the display
};
struct Tally {
    unsigned flips=0,moves=0,flipGap=0,moveGap=0,late=0,cpu=0,longest=0;
};
struct World {
    unsigned now=1000000,edge=1000000+refresh,lines=1000000+refresh;
    Panel panel;
    SplitDisplay<Panel> engine{panel};
    Broker b;
    PresentationLog::Data data{};
    FrameGate gate{};
    CursorLayer layer{};
    SurfaceScanout scan{};
    std::vector<uint8_t> desktop,output,glyphs,picture;
    Load load;
    Tally t;
    // The GPU: what it still has to do, in order.
    struct Work {unsigned left;int frame;};
    std::deque<Work> ring;
    // WindowServer and its submissions.
    std::deque<int> swaps;
    int frames=0;
    unsigned nextFrame=1000000,mouseAt=1000000,mouseX=100;
    unsigned shownSlot=0,shownPointer=0,lastFlip=0,lastMove=0;
    unsigned timer=1000000,flipTimer=never;

    static unsigned random() {static unsigned s=1;s=s*1103515245u+12345u;return s>>16;}
    unsigned lag() const {return load.late ? random()%load.late:0;}
    PointerPace pace{};
    unsigned ticks=0,firstTick=0,lastTick=0,firstAt=0;
    explicit World(const Load &l) : desktop(16),output(16),glyphs(SurfaceScanout::cursorBytes),picture(32*32*4,255),load(l) {
        world=this;
        edge+=unsigned(l.drain);
        assert(engine.inspect(0xb0000000));
        Beam beam{};
        engine.snapshot(beam,0xb0000000);
        engine.first=0x90020000;
        b.context=this;b.console=0xb0000000;b.state=Broker::Open;
        b.powered(true,true);
        b.trace.data=&data;
        b.trace.stamp=[] {return world->now;};
        // IOSleep(1) takes a little longer than it says.
        b.rest=[](unsigned us) {world->advance(us<1000 ? us:1400);};
        gate.poll=[](void *) {return 0u;};
        gate.scan=[](void *,const FrameSource &s,unsigned) {
            world->data.view.scanned=0;
            world->ring.push_back({1000,-1});
            (void)s;
            return 0u;
        };
        gate.unscan=[](void *) {return 0u;};
        gate.drain=[](void *) {return 0u;};
        data.gate=&gate;
        auto &d=b.dpu;
        d.board=this;d.base=engine.first;d.enabled=2;
        d.pointer=[](void *p,const uint8_t *s,int x,int y,unsigned w,unsigned h,bool v) {return static_cast<World *>(p)->engine.cursor(s,x,y,w,h,v,true);};
        d.poll=[](void *p) {return static_cast<World *>(p)->engine.poll();};
        d.post=[](void *p,unsigned n) {return static_cast<World *>(p)->engine.post(n);};
        d.retire=[](void *p,bool w) {return static_cast<World *>(p)->engine.retire(w);};
        d.recover=[](void *,unsigned,uint8_t *) {};
        d.restore=[](void *p) {return static_cast<World *>(p)->engine.restore();};
        scan.width=panelWidth;scan.height=panelHeight;scan.row=packedRow;
        scan.desktop=desktop.data();scan.output=output.data();scan.cursor=glyphs.data();
        scan.ready=true;
        scan.broker=&b;scan.layer=&layer;layer.advertised=1;
        data.pointer.load=[](void *p,const uint8_t *s,int x,int y,unsigned w,unsigned h,bool v) {return static_cast<World *>(p)->engine.load(s,x,y,w,h,v);};
        data.pointer.pace=&pace;
        pace.clock.total=rows;pace.clock.start=first;
        data.pointer.due=[](void *p) {return static_cast<World *>(p)->engine.dueIn();};
        data.pointer.edge=[](void *p) {return static_cast<World *>(p)->engine.edgeIn();};
        scan.follow();
        SurfaceScanout::Pixels pointer{picture.data(),128,32,32};
        scan.present(nullptr,&pointer,0,0);
        assert(scan.hwCursor && d.enabled==2);
        lastFlip=lastMove=now;
    }
    // Everything but the display's thread goes on until THEN.
    void advance(unsigned us) {
        const unsigned then=now+us;
        while (now!=then) {
            unsigned step=then-now;
            const auto until=[&](unsigned at) {if (at!=never && at-now<step) step=at-now;};
            until(edge);
            until(lines);
            if (load.mouse) until(mouseAt);
            if (load.frames && now<nextFrame) until(nextFrame);
            if (!ring.empty() && ring.front().left<step) step=ring.front().left;
            now+=step;
            if (!ring.empty() && !(ring.front().left-=step)) {
                if (ring.front().frame<0) data.view.scanned=1;
                else ++data.stats.v[Stats::Completed];
                ring.pop_front();
            }
            const bool takes=now==edge;
            if (takes) edge=never;
            if (now==lines) newRefresh();
            if (takes || now==edge) refreshed();
            if (load.mouse && now==mouseAt) {
                if (mouseX>2700) mouseX=100;
                if (layer.motion(mouseX+=2,200,true,now)) flipTimer=now+20+lag();
                mouseAt+=load.mouseEvery;
            }
            producer();
        }
    }
    // Refreshes that vary in length (follow.cpp): the words of PanelStill.h, and what the engine ends by its timer.
    unsigned began=0,most=0,endTimer=never;
    bool live=false;        // a new length counts at once, and not from the next refresh on
    std::vector<unsigned> begins;
    unsigned length() {return panel.at(0x39270)&1 && most ? most:refresh;}
    void newRefresh() {
        began=lines;
        begins.push_back(began);
        ++panel.at(0x390ac);
        if (panel.at(0x15018)&(1u<<31)) most=unsigned(uint64_t(panel.at(0x3927c)/3000)*refresh/rows);
        lines+=length();
        edge=load.drain>0 ? now+unsigned(load.drain):lines+unsigned(load.drain);
    }
    // A long one is ended or made, or the next takes another length.
    void varied() {
        const unsigned end=began+length();
        lines=int(end-now)>0 ? end:now+20;
        if (load.drain<=0) edge=lines;
    }
    void refreshed() {
        unsigned &flush=panel.at(0x15018);
        if (flush&3) {
            const unsigned slot=1+(panel.at(0x4014)-engine.first)/panelBytes;
            if (slot!=shownSlot) {
                shownSlot=slot;++t.flips;
                if (now-lastFlip>t.flipGap) t.flipGap=now-lastFlip;
                lastFlip=now;
            }
        }
        if (flush&(1u<<11) && panel.at(0x24010)!=shownPointer) {
            shownPointer=panel.at(0x24010);++t.moves;
            if (now-lastMove>t.moveGap) t.moveGap=now-lastMove;
            lastMove=now;
        }
        flush=0;
    }
    // Draws a frame and swaps it at once, at most two swaps ahead of the display.
    void producer() {
        if (!load.frames || now<nextFrame || swaps.size()>=load.ahead) return;
        const int n=frames++;
        ring.push_back({load.draw+(n%3==2 ? load.more:0),n});
        swaps.push_back(n);
        nextFrame=load.every ? now+load.every:never;
    }
    // The functions of SurfaceDisplay.cpp of the same names.
    void turn() {
        flipTimer=never;
        const bool again=b.turnNative();
        unsigned next=scan.pointerTurn();
        if (again && (!next || next>400)) next=400;
        if (next) flipTimer=now+next+lag();
    }
    void tick() {
        scan.serviceCursor();
        layer.applyMotion(scan);
        if (b.nativePending() || scan.pointerWaits()) turn();
        // SurfaceDisplay::refresh() and ScanBoard::tick().
        if (ticks>=100) {if (!firstTick) firstTick=ticks;lastTick=now;if (firstTick==ticks) firstAt=now;}
        ++ticks;
        if (!load.every) nextFrame=now+2000;     // WindowServer draws when the tick says so
        const unsigned at=panel.get(0x390b0),left=(pace.clock.observe(now,panel.at(0x390ac),at),pace.clock.next(at,panelHeight));
        assert(left);
        timer=now+left+lag();
    }
    void blit() {
        SurfaceScanout::Pixels main{};
        main.stride=packedRow;main.w=panelWidth;main.h=panelHeight;
        main.source.memory=this;main.source.layout=1;
        main.source.hold=[](void *) {return true;};
        main.source.drop=[](void *) {};
        const unsigned begin=now;
        const bool queued=scan.presentQueued(main,nullptr);
        if (now-begin>t.longest) t.longest=now-begin;
        if (!queued) {++t.cpu;return;}
        flipTimer=now+400;
        scan.present(&main,nullptr,0,0,true);
    }
    Tally run(unsigned us) {
        const unsigned end=now+us;
        while (int(end-now)>0) {
            if (now>=timer) tick();
            else if (now>=flipTimer) turn();
            else if (!swaps.empty()) {swaps.pop_front();blit();}
            else advance(100);
            advance(20);
        }
        if (now-lastFlip>t.flipGap) t.flipGap=now-lastFlip;
        if (now-lastMove>t.moveGap) t.moveGap=now-lastMove;
        assert(b.dpu.enabled==2 && !b.p.error);
        return t;
    }
};
unsigned Panel::get(unsigned i) {
    // The counter of lines, 0 at the refresh.
    if (i==0x390b0) return (world->began ? world->now-world->began:refresh-(world->lines-world->now))*rows/refresh;
    return at(i);
}
void Panel::set(unsigned i,unsigned v) {
    if (i==0x15018 && !world->load.replace) v|=at(i);
    at(i)=v;
    if (i==0x39270) world->varied();
    if (i==0x3927c && world->live && world->began) {
        world->most=unsigned(uint64_t(v/3000)*refresh/rows);
        // What a counter does that is beyond its new end already is not known: it must not happen.
        assert(!(at(0x39270)&1) || world->now-world->began<world->most);
        world->varied();
    }
}
unsigned Panel::stamp() {world->advance(1);return world->now;}     // whoever waits for the clock sees it go on
void Panel::soon(unsigned us) {world->endTimer=world->now+us+world->lag();}
void Panel::saw(unsigned what,unsigned line) {world->pace.saw(what,line);}
void Panel::pause() {world->advance(50);}
void Panel::carry() {
    auto &a=world->data.pointer;
    if (a.carry) a.carry(a.who);
}
}
int main() {
    static const Load loads[]={
        {"frames at every tick",5000,0,true,true,0},
        {"a heavy frame now and then",9000,16000,true,true,0},
        {"frames slower than the panel",26000,0,true,true,0},
        {"the pointer alone",0,0,false,true,0},
        {"frames without the mouse",5000,0,true,false,0},
        {"one frame at a time",5000,0,true,true,0,0,0,false,8000,1},
        {"half as many frames",5000,0,true,true,2*refresh},
        {"a mouse at 1000 Hz, alone",0,0,false,true,0,0,0,false,1000},
    };
    struct Off {unsigned late;int drain;bool replace;};
    static const Off offs[]={{0,0,false},{0,0,true},{300,0,false},{1000,0,true},{2000,0,false},
        {0,200,false},{0,600,true},{0,-600,false},{0,-1200,true},{0,-3000,false},{0,-int(refresh)*48/100,true},{1000,-int(refresh)*48/100,false},{1000,300,true}};
    // Of the refreshes in a second, what they were at 60 Hz.
    constexpr unsigned most=1000000/refresh,slow=16704;     // SLOW: what the GPU takes does not depend on the panel
    constexpr unsigned seconds=4;
    bool good=true;
    for (const auto &l:loads) {
        Tally worst{~0u,~0u};
        for (const auto &o:offs) {
            Load m=l;
            m.late=o.late;m.drain=o.drain;m.replace=o.replace;
            auto *w=new World(m);
            const Tally t=w->run(seconds*1000000);
            const unsigned index=unsigned(&l-loads);
            bool fine=!t.cpu && t.longest<(index==2 ? 80000u:index==1 ? (refresh<slow ? 35000u:30000u):20000u);
            // The panel makes 59.865 refreshes a second.
            // While the display's thread waits for a frame's commands it looks for the pointer every 1.4 ms.
            if (l.mouse) fine=fine && t.moves>=(index==2 ? 44:index==1 ? 50:most-most/20+1)*seconds && t.moveGap<=(index==1 || index==2 ? slow*3:3*refresh+1000);
            if (index==0 || index==4 || index==5) fine=fine && t.flips>=(most-most/20+1)*seconds && t.flipGap<=3*refresh;
            if (index==1) fine=fine && t.flips>=45*seconds && t.flipGap<=5*slow;
            if (index==2) fine=fine && t.flips>=30*seconds && t.flipGap<=4*slow;
            if (index==6) fine=fine && t.flips>=(most/2-1)*seconds && t.flipGap<=4*refresh;
            // The tick keeps the pace of the panel, and what it says of the period is right.
            const double period=double(w->lastTick-w->firstAt)/(w->lastTick==w->firstAt ? 1:w->ticks-1-w->firstTick);
            // That wait also swallows ticks, as it did before.
            fine=fine && ((index==1 || index==2) || (period>refresh-15 && period<refresh+15)) && w->pace.clock.period>refresh*1000-4000 && w->pace.clock.period<refresh*1000+4000;
            if (!fine) printf("late %u drain %d replace %d: flips %u gap %u moves %u gap %u wait %u cpu %u tick %.1f period %u\n",
                              o.late,o.drain,o.replace,t.flips,t.flipGap,t.moves,t.moveGap,t.longest,t.cpu,period,w->pace.clock.period);
            good=good && fine;
            worst.flips=t.flips<worst.flips ? t.flips:worst.flips;
            worst.moves=t.moves<worst.moves ? t.moves:worst.moves;
            worst.flipGap=t.flipGap>worst.flipGap || worst.flipGap>1000000000 ? t.flipGap:worst.flipGap;
            worst.moveGap=t.moveGap>worst.moveGap ? t.moveGap:worst.moveGap;
            delete w;
        }
        printf("%-30s at worst: flips %4.1f/s longest %6.1f ms   pointer %4.1f/s longest %6.1f ms\n",l.name,
               double(worst.flips)/seconds,worst.flipGap/1000.0,double(worst.moves)/seconds,worst.moveGap/1000.0);
    }
    assert(good);
    puts("PASS pointer and frames at the pace of the panel, nobody waits for the other");
}

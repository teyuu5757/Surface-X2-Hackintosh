// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// State, geometry and memory-isolation tests. No device mappings.
#define SURFACE_M7 1
#define M6_TABLET 1
#include "../../drivers/display/SurfaceScanout.h"
#include "../../drivers/display/DisplayEngine.h"
#include "../../drivers/display/DisplayMap.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>

using namespace m7;
struct Registers {
    unsigned regs[0x57800/4]{};
    bool forgets=false;     // the colours' registers
    unsigned never=0;       // bits of the flush that the panel does not take
    bool stuck=false, ticking=true, powered=true, arm=false, frozenLine=false;
    unsigned writes=0,uploads=0,flushes=0,last=0;
    unsigned &get(unsigned i) {assert(i<sizeof(regs) && surface6::DisplayMap::covers(surface6::DisplayMap::dpu+i));return regs[i/4];}
    bool found=true;        // the way to the memory was looked at (DisplayBoard.h)
    bool awake() {return powered;}
    bool live() {return powered && found;}
    void (*carrier)(void *)=nullptr;
    void *aim=nullptr;
    void carry() {if (carrier) carrier(aim);}
    unsigned stamp() const {return 0;}
    void soon(unsigned) {}
    unsigned seen[3]{},seenLine=0;
    void saw(unsigned what,unsigned line) {++seen[what];seenLine=line;}
    void pause() {
        if (!ticking || (arm && get(0x390a8)!=3)) return;
        if (frozenLine) {++get(0x390ac);return;}
        get(0x390b0)+=100;
        if (get(0x390b0)>=2000) {get(0x390b0)=0;++get(0x390ac);}
        if (!arm) ++get(0x390ac);
    }
    void set(unsigned off,unsigned val) {
        ++writes;
        if (off==0x15018) {++flushes;last=val;}
        if (forgets && off>=0x55700) val=0;
        get(off)=off==0x15018 && !stuck ? (get(off)|val)&never:val;
    }
    unsigned glyphAddress(unsigned i) const {return 0x90000000+65536*i;}
    void upload(unsigned i,const uint8_t *p,unsigned w,unsigned h,unsigned) {
        assert(i<2 && p && w*h && w<=128 && h<=128);++uploads;
    }
    Registers() {
        get(0x39008)=3000u<<16;
        get(0x3900c)=6000000;
        get(0x3926c)=1;
        get(0x150fc)=0x30000;
        for (unsigned i=0;i<2;i++) {
            const unsigned pipe=0x4000+i*0x2000;
            get(pipe+20)=0xb0000000;
            get(pipe+36)=packedRow;
            get(pipe+48)=0x237ff;
            get(pipe+52)=0x03020001;
            get(0x44004+i*4096)=(panelHeight<<16)|1440;
            get(0x15000+i*4)=0x100002d;
        }
    }
};
static void counterTest() {
    static Registers r;
    SplitDisplay<Registers> d{r};
    Beam b{};
    constexpr unsigned boot=0xb0000000u;
    r.arm=true;
    assert(d.inspect(boot));
    d.snapshot(b,boot);
    assert(!b.prior && d.timing(b) && b.attempt && b.after==3 && b.frames>=2 && b.wraps);
    assert(d.countOwned && r.writes==1 && d.restoreCount() && !r.get(0x390a8));
    // A live engine can report zero on an enable read. Observe it first.
    r.arm=false;
    d.snapshot(b,boot);
    assert(d.timing(b) && !b.attempt && !d.countOwned && r.writes==2);
    r.arm=true;r.ticking=false;
    d.snapshot(b,boot);
    assert(!d.timing(b) && b.attempt && !r.get(0x390a8) && !d.countOwned);
    r.ticking=true;r.frozenLine=true;
    d.snapshot(b,boot);
    assert(!d.timing(b) && !b.lines && !r.get(0x390a8));
    r.frozenLine=false;
    auto writes=r.writes;
    r.get(0x3900c)=1;
    d.snapshot(b,boot);
    assert(!d.timing(b) && writes==r.writes);
    r.get(0x3900c)=6000000;
    r.get(0x150fc)^=1;
    d.snapshot(b,boot);
    assert(!d.timing(b) && writes==r.writes);
    r.get(0x150fc)^=1;
    r.get(0x6014)=boot+packedRow/2;
    assert(!d.inspect(boot));
    r.get(0x6000)=(panelHeight<<16)|panelWidth/2;
    r.get(0x15000)=5;r.get(0x15004)=40;
    d.first=0x94020000;
    assert(d.inspect(boot));
    d.snapshot(b,boot);
    assert(d.timing(b) && d.flip(1) && r.get(0x6014)==d.first+packedRow/2);
    assert(d.restore() && !r.get(0x390a8) && r.get(0x6014)==boot+packedRow/2);
}
// 27.3-0.9.16: given back, and then found otherwise than at the first light. Everything that is ever written here comes back, one refresh later, and
// the look after that accepts it; what nobody here writes is not touched, and still refused.
static void mendTest(bool shared) {
    for (unsigned what=0;what<12;what++) {
        Registers r;
        SplitDisplay<Registers> d{r};
        r.get(0x15130)=3;r.get(0x1512c)=0x30000;r.get(0x15000)=r.get(0x15004)=0;
        for (unsigned i=0;i<2;i++) {
            for (unsigned j=0;j<=11;j++) r.get(d.selector(i,j))=d.vacant;
            r.get(d.selector(i,shared ? 4:0))=shared ? 0x4140:(0xc040+i);
        }
        assert(!d.mend() && !r.writes);                                 // nothing kept yet
        assert(d.inspect(0xb0000000,true));
        d.keep();
        assert(!d.strange());
        uint8_t glyph[16*16*4]={255};
        d.first=0x94020000;
        assert(d.flip(1) && d.cursor(glyph,1432,1,16,16,true) && d.restore() && !d.strange());
        assert(d.gave[1]==0x94020000 && (d.gave[3]&15)==1);
        const unsigned top=shared ? 5:1;
        switch (what) {
            case 0: break;
            case 1: r.get(0x4014)=0x94020000;break;                     // still a picture of ours
            case 2: r.get(0x6014)=0x94020000;break;
            case 3: r.get(0x150fc)=0x30001;break;                       // the pointer's pipe
            case 4: r.get(0x1512c)=0x30003;break;
            case 5: r.get(d.selector(0,top))=0xc000;break;              // and its layer
            case 6: r.get(d.selector(1,top))=0xc001;r.get(d.selector(0,top))=0xc000;r.get(0x150fc)=r.get(0x1512c)=0x30003;break;
            case 7: r.get(0x24014)=0x90000000;break;
            case 8: r.get(0x4014)=r.get(0x6014)=0x94020000;r.get(0x150fc)=r.get(0x1512c)=0x30001;r.get(d.selector(0,top))=0xc000;break;
            case 9: r.get(0x4024)=1;break;                              // the picture's row: not ours
            case 10: r.get(0x4030)=0;break;                             // its format
            case 11: r.stuck=true;r.get(0x15018)=3;break;               // the panel takes nothing any more
        }
        // As setup() does it: nothing is known of the way to the memory yet. And the frames may be counted or not.
        r.found=false;
        if (what%2) {r.arm=true;r.get(0x390a8)=0;}
        const bool same=d.inspect(0xb0000000,true);
        assert(same==(what==0 || what==7));                             // a pointer's register alone is nobody's business
        const unsigned strange=d.strange(),writes=r.writes,flushes=r.flushes;
        assert(!strange==(what==0 || what==9 || what==10) && (what!=11 || strange==64));
        if (what>=9) {
            assert((d.mend() && !d.inspect(0xb0000000,true)) || what==11);
            assert(what==11 || (r.get(what==9 ? 0x4024:0x4030)==(what==9)));
            continue;
        }
        if (what!=0 && what!=7) assert(r.writes==writes);
        assert(d.mend() && r.flushes==flushes+1 && !d.strange());
        assert(d.inspect(0xb0000000,true) && r.get(0x4014)==0xb0000000 && r.get(0x6014)==0xb0000000);
        assert(r.get(0x390a8)==0);                                      // the counter as it was
        r.found=true;
        r.arm=false;
        d.first=0x94020000;
        assert(d.flip(2) && d.cursor(glyph,1432,1,16,16,true) && !d.mend() && d.restore() && !d.strange());
        r.powered=false;
        assert(!d.mend());
    }
}
// The colours' bit alone stays: the pictures and the pointer go on without it, once it has been asked for again, and the colours are left alone.
static void deadTest(bool wakes) {
    Registers r;
    SplitDisplay<Registers> d{r};
    r.get(0x15130)=3;r.get(0x1512c)=0x30000;r.get(0x15000)=r.get(0x15004)=0;
    for (unsigned i=0;i<2;i++) {
        for (unsigned j=0;j<=11;j++) r.get(d.selector(i,j))=d.vacant;
        r.get(d.selector(i,0))=0xc040+i;
    }
    assert(d.inspect(0xb0000000,true));
    d.keep();
    d.first=0x94020000;
    const unsigned words[9]={0x8000,0,0,0,0x8000,0,0,0,0x8000};
    r.never=d.colours;
    assert(d.tint(words,true)==1 && d.pending==d.colours);
    for (unsigned i=0;i<9;i++) {r.pause();assert(!d.poll());}
    assert(d.restore() && d.gave[0]==d.colours && (d.gave[3]&1u<<13));  // content, and yet
    assert(!d.inspect(0xb0000000,true) && d.mismatch==4 && d.strange()==64);
    if (wakes) r.never=0;
    r.found=false;
    r.arm=true;
    assert(d.mend() && d.inspect(0xb0000000,true) && d.dead==(wakes ? 0:d.colours));
    assert(d.strange()==(wakes ? 0u:128u));
    r.found=true;
    r.arm=false;
    uint8_t glyph[16*16*4]={255};
    d.first=0x94020000;
    for (unsigned n=0;n<4;n++) assert(d.flip(1+n%2) && d.cursor(glyph,1432,1,16,16,true));
    assert(d.post(1) && !d.retire(false));
    r.pause();
    assert(d.retire(false)==1 && d.tint(words,true)==(wakes ? 1:-1));
    r.pause();
    assert(d.poll()==1);
    r.get(0x15018)|=1u<<20;                                             // any other bit is still not ours to pass over
    assert(!d.flip(1) && !d.cursor(glyph,1432,1,16,16,true));
}
static void crossbarTest(bool shared) {
    Registers r;
    SplitDisplay<Registers> d{r};
    uint8_t glyph[16*16*4]={255};
    r.get(0x15130)=3;
    r.get(0x1512c)=0x30000;
    r.get(0x15000)=r.get(0x15004)=0;
    for (unsigned i=0;i<2;i++) {
        for (unsigned j=0;j<=11;j++) r.get(d.selector(i,j))=d.vacant;
        r.get(d.selector(i,shared ? 4:0))=shared ? 0x4140:(0xc040+i);
    }
    assert(!d.inspect(0xb0000000) && d.mismatch==0x202000 && !r.writes);
    const unsigned sel=d.selector(0,shared ? 5:1);
    r.get(sel-4)=0x300;r.get(sel+4)=0x100;
    assert(d.inspect(0xb0000000,true) && d.sourceSplit==shared);
    d.first=0x94020000;
    assert(!d.post(0) && !d.post(3));
    r.get(d.frame)=~0u;
    assert(d.post(1) && !d.post(2) && !d.retire(false));
    assert(!d.cursor(glyph,1432,1,16,16,true) && !d.flip(2));
    r.pause();
    assert(d.retire(false)==1 && !d.post(1));
    assert(d.cursor(glyph,1432,1,16,16,true,true));
    // rc26: a flip that finds the pointer's flush pending joins it, in one word, and both land together.
    const unsigned own=d.pending,joined=r.flushes,early=r.seen[1];
    assert(own && d.dueIn() && d.post(2) && d.issued && d.active==2 && !d.pending && d.extra==own);
    assert(r.flushes==joined+1 && r.last==(3|own) && r.seen[0]==1 && !d.retire(false) && r.seen[1]==early+1);
    r.pause();
    assert(d.retire(false)==1 && r.seen[2] && d.poll()==1 && d.restore());
    // Bits in the register that nobody here asked for: not ours to write over.
    assert(d.cursor(glyph,1432,1,16,16,true,true));
    r.get(0x15018)=1u<<20;
    assert(!d.post(2));
    r.get(0x15018)=0;
    r.pause();
    assert(d.poll()==1 && d.restore());
    // rc25: the pointer in the flip's own flush. Not outside of it, not twice, and not where it does not fit.
    struct Aim {SplitDisplay<Registers> *d;const uint8_t *glyph;int x;unsigned calls,w;bool taken;} aim{&d,glyph,1432,0,16,false};
    assert(!d.load(glyph,1432,1,16,16,true));
    r.aim=&aim;
    r.carrier=[](void *p) {
        auto &a=*static_cast<Aim *>(p);
        ++a.calls;
        a.taken=a.d->load(a.glyph,a.x,1,a.w,16,true);
        assert(!a.taken || !a.d->load(a.glyph,a.x,1,a.w,16,true));
    };
    const unsigned flushes=r.flushes;
    assert(d.post(1) && aim.calls==1 && aim.taken && r.flushes==flushes+1 && (r.last&3)==3 && (r.last&(1u<<11)) && (r.last&(1u<<17)));
    assert(r.get(0x24010)==((1u<<16)|1432) && !d.cursor(glyph,9,1,16,16,true,true) && !d.retire(false));
    r.pause();
    assert(d.retire(false)==1 && d.owns() && d.visible && !d.extra);
    // While the pointer's own flush is pending its registers are not touched, so it is not asked.
    aim.x=700;
    assert(d.cursor(glyph,600,1,16,16,true,true) && d.post(2) && aim.calls==1 && r.get(0x24010)==((1u<<16)|600));
    r.pause();
    assert(d.retire(false)==1);
    // Moved only: no route change, so not that bit.
    assert(d.post(1) && aim.calls==2 && r.get(0x24010)==((1u<<16)|700) && !(r.last&(1u<<17)));
    r.pause();
    assert(d.retire(false)==1 && d.post(2));
    r.pause();
    assert(d.retire(false)==1);
    // The glyph the panel reads is not the one that was given: as for the pointer alone.
    aim.x=701;
    assert(d.post(1));
    r.get(0x24014)^=65536;
    r.pause();
    assert(d.retire(false)<0);
    r.get(0x24014)^=65536;
    assert(d.retire(false)==1);
    r.carrier=nullptr;
    assert(d.cursor(nullptr,0,0,0,0,false) && d.post(2) && d.retire(true)==1);
    // Time left until the refresh.
    d.total=2000;r.get(0x390b0)=1500;
    assert(d.edgeIn()==500*4279/1000+1);
    r.get(0x390b0)=2000;
    assert(!d.edgeIn());
    r.get(0x390b0)=0;
    r.stuck=true;
    assert(d.post(1) && d.retire(true)<0 && !d.post(2));
    r.stuck=false;
    assert(d.restore() && !d.queued && !d.issued);
    assert(d.post(2));
    r.pause();r.get(0x6014)^=4096;
    assert(d.retire(false)<0 && !d.restore());
    r.get(0x6014)^=4096;
    assert(d.restore());
    assert(d.flip(1) && d.cursor(glyph,1432,1,16,16,true));
    assert(r.get(0x1512c)==(shared ? 0x30001u:0x30003u) && r.get(0x1512c)==r.get(0x150fc));
    assert(r.get(sel)==0xc000 && r.get(sel+0x1000)==(shared ? 0xc000:0xc001));
    assert(r.get(sel+4)==0x3ff0000 && !r.get(0x15000) && !r.get(0x15004));
    assert(d.cursor(glyph,2000,15,16,16,true) && d.flip(2));
    assert(r.get(0x1512c)==(shared ? 0x30001u:0x30002u) && r.get(0x1512c)==r.get(0x150fc));
    assert(r.get(sel)==(shared ? 0xc000:d.vacant));
    assert(d.cursor(nullptr,0,0,0,0,false) && d.restore());
    assert(r.get(0x1512c)==0x30000 && r.get(0x150fc)==0x30000);
    assert(r.get(sel)==d.vacant && r.get(sel-4)==0x300 && r.get(sel+4)==0x100);
    unsigned writes=r.writes;
    r.get(sel)=0xc001;
    assert(!d.inspect(0xb0000000,true) && !d.flip(1) && r.writes==writes);
    r.get(sel)=d.vacant;r.get(0x15130)=1;
    assert(!d.inspect(0xb0000000,true));
    r.get(0x15130)=3;r.get(0x1512c)=0x30001;
    assert(!d.inspect(0xb0000000,true) && r.writes==writes);
    r.get(0x1512c)=0x30000;assert(d.inspect(0xb0000000,true));
    r.get(0x1512c)|=4;
    assert(!d.flip(1) && !d.restore() && r.writes==writes);
    r.get(0x1512c)=0x30000;
    r.get(sel)=0xc004;
    assert(!d.flip(1) && !d.restore() && r.writes==writes);
}
// The colours: Night Shift's matrix from the system down to the registers.
// 27.3-0.2.1: long refreshes. Whatever is flushed ends them, in every way that there is, after the flush and not before it.
static void stillTest() {
    static Registers r;
    static uint8_t glyph[32*32*4];
    for (auto &b:glyph) b=0xff;
    SplitDisplay<Registers> d{r};
    assert(d.inspect(0xb0000000));
    d.first=0xc0000000;
    constexpr unsigned longer=0x39270;
    const auto rest=[&] {
        r.pause();r.pause();
        assert(d.stretch(true) && d.stretched && r.get(longer)==1);
    };
    const auto over=[&](unsigned flushes) {return !d.stretched && !r.get(longer) && r.flushes==flushes+1;};
    rest();
    unsigned n=r.flushes;
    assert(d.post(1) && over(n) && d.sent==1);              // a frame
    assert(!d.stretch(true) && !d.stretched);               // not while it is on its way
    while (!d.retire(false)) r.pause();
    rest();n=r.flushes;
    assert(d.cursor(glyph,100,100,32,32,true,true) && over(n));     // the pointer
    assert(!d.stretch(true));
    while (!d.poll()) r.pause();
    rest();n=r.flushes;
    const unsigned words[9]={0x8000,0,0,0,0x7000,0,0,0,0x6000};
    assert(d.tint(words,true)==1 && over(n) && !d.stretch(true));   // the colours
    while (!d.poll()) r.pause();
    rest();n=r.flushes;
    assert(d.flip(2) && over(n));
    r.get(0x15018)=1;assert(!d.stretch(true));r.get(0x15018)=0;     // somebody's flush under way
    rest();
    assert(d.stretch(false) && !r.get(longer));
    rest();
    assert(d.restore() && !d.stretched && !r.get(longer));          // back to the start's picture
    rest();
    r.powered=false;
    assert(!d.restore() && !d.stretched);                           // no clocks: nothing is written
    r.powered=true;
}
// 27.3-1.1.2: the colour filters of Accessibility. The matrices are those that MediaAccessibility makes on a Mac for full strength, in WindowServer's form.
static void filterTest() {
    using surface6::PanelColor;
    constexpr double one=4294967296.0;
    struct Filter {const char *name;double m[3][3];};
    static const Filter gray={"greyscale",{{0.30,0.59,0.11},{0.30,0.59,0.11},{0.30,0.59,0.11}}},none={"none",{{1,0,0},{0,1,0},{0,0,1}}},
        red={"red",{{1.1233,-0.1233,0},{-0.12,1.12,0},{0.7325,-0.7325,1}}},green={"green",{{0.7643,0.9881,-0.7524},{-0.072,1.1307,-0.0587},{0.8301,-0.8926,1.0625}}},
        blue={"blue",{{1.1333,0,-0.1333},{0,1.5245,-0.5245},{0,0,1}}};
    const auto fixed=[](const Filter &f) {PanelColor::Fixed x{};for (unsigned r=0;r<3;r++) for (unsigned c=0;c<3;c++) x.m[r][c]=int64_t(float(f.m[r][c])*one);return x;};
    const auto number=[](unsigned w) {return int32_t(w<<14)>>14;};
    // What comes out for numbers IN, by the words in the order of the registers.
    const auto shown=[&](const unsigned (&w)[9],const double (&in)[3],unsigned to) {double v=0;for (unsigned i=0;i<3;i++) v+=in[i]*number(w[3*i+to])/32768.0;return v;};
    unsigned w[9],v[9];bool on=false,use=false;
    // Without a filter every number is that of Night Shift alone, whether WindowServer has said "no filter" before, after, or not at all; and it is no news.
    unsigned dice=7;const auto roll=[&](unsigned n) {dice=dice*1103515245+12345;return (dice>>8)%n;};
    for (unsigned k=0;k<20000;k++) {
        uint64_t m[3][3];uint32_t made[3][3];
        for (unsigned r=0;r<3;r++) for (unsigned c=0;c<3;c++) m[r][c]=uint64_t(int64_t((k ? r==c ? 0.2+roll(1000)/1000.0:(int(roll(400))-200)/2000.0:double(r==c))*one));
        const bool plain=x1e_pcc::linearToGamma22Pcc(m,true,true,made);
        PanelColor c{};
        const PanelColor::Fixed no=fixed(none);
        if (k&1) assert(c.takeFilter(&no) && c.takeFactor(65536) && !c.newer(0));
        if (!c.take(m)) {assert(k);continue;}
        const unsigned was=c.read(w,on);
        assert(was==2 && on==!plain);
        for (unsigned in=0;in<3;in++) for (unsigned to=0;to<3;to++) assert(w[3*in+to]==made[to][in]);
        assert(c.takeFilter(&no) && c.takeFactor(65536) && c.takeFilter(nullptr) && !c.newer(was));
        // A filter that comes and goes leaves nothing behind.
        const PanelColor::Fixed some=fixed(k%3 ? k%3==1 ? green:gray:blue);
        assert(c.takeFilter(&some) && c.newer(was) && c.read(v,use) && use && c.takeFilter(k&2 ? &no:nullptr) && c.read(v,use)==was+4 && use==on);
        for (unsigned i=0;i<9;i++) assert(v[i]==w[i]);
    }
    for (const Filter &f:{gray,red,green,blue}) {
        PanelColor c{};
        const PanelColor::Fixed x=fixed(f);
        assert(c.takeFilter(&x) && c.read(w,on)==2 && on);
        for (unsigned r=0;r<3;r++) for (unsigned i=0;i<3;i++) assert(__builtin_fabs(number(w[3*i+r])/32768.0-f.m[r][i])<0.0001);
        // Every grey stays: 256 of them, to less than half a step of 8 bits.
        for (unsigned g=0;g<256;g++) for (unsigned to=0;to<3;to++) assert(__builtin_fabs(shown(w,{double(g),double(g),double(g)},to)-g)<0.5);
        // With Night Shift: the filter first, and then white is as warm as without a filter.
        uint64_t warm[3][3]={{1ull<<32,0,0},{0,3ull<<30,0},{0,0,(1ull<<32)/3}};
        PanelColor alone{};
        assert(alone.take(warm) && alone.read(v,use) && c.take(warm) && c.read(w,on)==4 && on);
        for (unsigned to=0;to<3;to++) {
            assert(__builtin_fabs(shown(w,{255,255,255},to)-shown(v,{255,255,255},to))<0.05);
            const double in[3]={200,40,90};double mid[3];
            for (unsigned r=0;r<3;r++) mid[r]=f.m[r][0]*in[0]+f.m[r][1]*in[1]+f.m[r][2]*in[2];
            assert(__builtin_fabs(shown(w,in,to)-shown(v,mid,to))<0.1);
        }
    }
    {
        // Greyscale leaves no colour, to the last bit; and half the light is half the light, whichever of the two comes first.
        PanelColor c{},o{};
        const PanelColor::Fixed x=fixed(gray);
        assert(c.takeFilter(&x) && c.read(w,on));
        for (unsigned i=0;i<3;i++) assert(w[3*i]==w[3*i+1] && w[3*i]==w[3*i+2]);
        assert(c.takeFactor(32768) && c.read(w,on) && o.takeFactor(32768) && o.takeFilter(&x) && o.read(v,use));
        for (unsigned i=0;i<9;i++) assert(w[i]==v[i]);
        assert(__builtin_fabs(__builtin_pow(shown(w,{1,1,1},1),2.2)-0.5)<0.001);
        assert(c.takeFilter(nullptr) && c.takeFactor(65536) && c.read(w,on) && !on && w[0]==0x8000 && !w[1] && w[4]==0x8000 && w[8]==0x8000);
        // What cannot be had: no filter then, and it is said.
        PanelColor::Fixed dark{},shifted=x,huge=x;
        shifted.after[1]=1;huge.m[0][0]=INT64_MAX;
        for (const auto *bad:{&dark,&shifted,&huge}) assert(c.takeFilter(&x) && !c.takeFilter(bad) && c.read(w,on) && !on && w[0]==0x8000 && !w[3]);
        assert(!c.takeFactor(0) && !c.takeFactor(~0ull) && c.read(w,on) && !on && w[4]==0x8000);
    }
}
static void colourTest() {
    using surface6::PanelColor;
    PanelColor c{};
    unsigned w[9];
    bool on=true;
    assert(!c.read(w,on) && !c.newer(0));
    constexpr uint64_t one=1ull<<32;
    uint64_t plain[3][3]={{one,0,0},{0,one,0},{0,0,one}};
    assert(c.take(plain) && c.newer(0) && c.read(w,on)==2 && !on && w[0]==0x8000 && !w[1] && w[4]==0x8000 && w[8]==0x8000);
    // Warm: white keeps its red, loses some green and most blue. As the display applies it, light is the number to the power of 2.2.
    uint64_t warm[3][3]={{one,0,0},{0,one*3/4,0},{0,0,one/3}};
    assert(c.take(warm) && c.read(w,on)==4 && on && w[0]==0x8000);
    const auto light=[](unsigned v) {return __builtin_pow(v/32768.0,2.2);};
    assert(__builtin_fabs(light(w[4])-0.75)<0.001 && __builtin_fabs(light(w[8])-1.0/3)<0.001 && !w[3] && !w[5]);
    // The same in the older form of the numbers.
    uint64_t old[3][3]={{65536,0,0},{0,49152,0},{0,0,21845}};
    unsigned v[9];
    PanelColor o{};
    assert(o.take(old) && o.read(v,on)==2 && on && v[4]==w[4] && (v[8]>w[8] ? v[8]-w[8]:w[8]-v[8])<=1);
    // Nothing that leaves no picture, and the one before stays.
    uint64_t dark[3][3]={},bright[3][3]={{3*one,0,0},{0,one,0},{0,0,one}},minus[3][3]={{one,0,0},{0,0-one,0},{0,0,one}},half[3][3]={{one,0,0},{0,one,0},{0,0,0}};
    assert(!c.take(dark) && !c.take(bright) && !c.take(minus) && !c.take(half) && c.read(v,on)==4 && on && v[8]==w[8]);
    // Red into green goes to the register of red's second output.
    uint64_t mixed[3][3]={{one,0,0},{one/4,one*3/4,0},{0,0,one}};
    assert(c.take(mixed) && c.read(v,on)==6 && v[1] && !v[3] && v[4]<0x8000);

    static Registers r;
    SplitDisplay<Registers> d{r};
    r.get(0x15130)=3;r.get(0x1512c)=0x30000;
    r.get(0x15000)=r.get(0x15004)=0;
    for (unsigned i=0;i<2;i++) {
        for (unsigned j=0;j<=11;j++) r.get(d.selector(i,j))=d.vacant;
        r.get(d.selector(i,4))=0x4140;
    }
    assert(d.inspect(0xb0000000,true));
    d.first=0x94020000;
    static uint8_t output[4],desktop[4],sprite[SurfaceScanout::cursorBytes];
    static Broker b;
    static PresentationLog::Data data{};
    static SurfaceScanout s{1,1,4,output,desktop,sprite,true,0,0,0,0};
    b.trace.data=&data;
    b.dpu.board=&d;
    b.dpu.poll=[](void *p) {return static_cast<SplitDisplay<Registers> *>(p)->poll();};
    data.pointer.tint=[](void *p,const unsigned *words,bool use) {return static_cast<SplitDisplay<Registers> *>(p)->tint(words,use);};
    s.broker=&b;
    static PanelColor system{};
    s.recolour();                                       // nobody asked for colours
    s.colour=&system;
    s.recolour();
    assert(!r.writes);
    assert(system.take(plain));
    s.recolour();
    assert(!r.writes && !s.tinted);                     // the display's hardware is not ours yet
    b.dpu.enabled=1;b.dpu.tries=1;
    b.powered(true,false);
    s.recolour();
    assert(!r.writes && !s.tinted);                     // nor while the display is out
    b.powered(true,true);
    s.recolour();
    assert(!r.writes && s.tinted==2 && !s.tintOn);      // a matrix that changes nothing, where nothing is changed
    {const PanelColor::Fixed no={{},{{1ll<<32,0,0},{0,1ll<<32,0},{0,0,1ll<<32}},{}};assert(system.takeFilter(&no) && system.takeFactor(65536));}
    s.recolour();
    assert(!r.writes && s.tinted==2 && !s.tintOn);      // nor does WindowServer's "no filter", which comes at every start
    assert(system.take(warm) && system.read(w,on)==4);
    s.recolour();
    for (unsigned side:{0x55700u,0x57700u}) {
        for (unsigned i=0;i<9;i++) assert(r.get(side+0x10+4*i)==w[i]);
        assert(r.get(side)==1 && !r.get(side+4) && !r.get(side+8) && !r.get(side+12));
    }
    assert(r.get(0x1513c)==16 && r.get(0x15140)==16 && r.last==1u<<29 && s.pending && s.tinting && s.tintOn && s.tinted==4);
    unsigned writes=r.writes;
    s.recolour();
    assert(r.writes==writes);                           // once
    s.serviceCursor();
    assert(s.pending);                                  // not before the refresh
    r.pause();
    s.serviceCursor();
    assert(!s.pending && !s.tinting && r.writes==writes && b.dpu.enabled && !b.dpu.moves && !b.dpu.hidden);
    // While the pointer's flush is under way nothing is written; and a flip takes over a flush of colours that has not landed.
    uint8_t glyph[16*16*4]={255};
    assert(d.cursor(glyph,100,1,16,16,true,true) && system.take(mixed) && system.read(w,on)==6);
    writes=r.writes;
    s.recolour();
    assert(r.writes==writes && s.tinted==4);
    r.pause();
    assert(d.poll()==1);
    s.recolour();
    assert(s.tinted==6 && s.pending && d.pending==1u<<29 && d.post(1) && r.last==(3|1u<<29) && !d.retire(false));
    r.pause();
    assert(d.retire(false)==1);
    s.serviceCursor();
    assert(!s.pending && b.dpu.enabled);
    // In the flip's own flush: with frames at every refresh there is no other moment.
    r.aim=&s;
    r.carrier=[](void *p) {auto &x=*static_cast<SurfaceScanout *>(p);x.carrying=true;x.recolour();x.recolour();x.carrying=false;};
    assert(system.take(warm));
    const unsigned flushes=r.flushes;
    assert(d.post(2) && r.flushes==flushes+1 && r.last==(3|1u<<29) && s.tinted==8 && !s.pending);
    r.pause();
    assert(d.retire(false)==1 && d.owns());
    // Off again: only the switch.
    r.carrier=nullptr;
    assert(system.take(plain));
    s.recolour();
    assert(!r.get(0x55700) && !r.get(0x57700) && r.last==1u<<29 && !s.tintOn);
    r.pause();
    s.serviceCursor();
    // The route was lost and is back: written again, but only colours that change something.
    writes=r.writes;
    b.dpu.tries=2;
    s.recolour();
    assert(r.writes==writes && s.tintedAt==2);
    assert(system.take(warm));
    s.recolour();r.pause();s.serviceCursor();
    writes=r.writes;
    b.dpu.tries=3;
    s.recolour();r.pause();s.serviceCursor();
    assert(r.writes>writes && s.tintedAt==3 && r.get(0x55700)==1);
    // Hardware that does not keep the numbers: switched off, and never asked again.
    r.forgets=true;
    assert(system.take(mixed));
    s.recolour();
    assert(s.tintless && !s.tintOn && !r.get(0x55700) && s.pending);
    r.pause();
    s.serviceCursor();
    writes=r.writes;
    assert(system.take(warm));
    s.recolour();
    assert(r.writes==writes && !s.pending && b.dpu.enabled && d.owns());
    puts("PASS colours: light and numbers, one flush, with the pointer and with flips, nothing without need, hardware that refuses");
}
int main() {
    colourTest();
    filterTest();
    stillTest();
    mendTest(false);mendTest(true);deadTest(false);deadTest(true);
    crossbarTest(true);crossbarTest(false);
    puts("PASS asynchronous DPU frame edge, cursor overlap, stalled flush and address takeover");
    puts("PASS v12.2 mixer ownership, shared and paired cursor across seam, untouched foreign layer");
    counterTest();
    static Registers regs;
    SplitDisplay<Registers> d{regs};
    for (unsigned a:{0x150fc,0x15000,0x15004,0x15018,0x44004,0x45004,0x4014,0x6030,0x6024,0x24038}) {
        regs.get(a)^=1;
        assert(!d.inspect(0xb0000000) && !regs.writes);
        regs.get(a)^=1;
    }
    assert(d.inspect(0xb0000000) && !d.flip(1));
    d.first=0x90020000;
    assert(!d.flip(3) && d.flip(1) && regs.get(0x4014)==d.first);
    assert(d.flip(2) && regs.get(0x6014)==d.first+panelBytes);
    uint8_t glyph[128*128*4]{};
    assert(d.sourceSplit && d.cursor(glyph,1420,-4,64,64,true));
    assert(regs.get(0x150fc)==0x30001 && regs.get(0x24000)==((60u<<16)|64));
    assert((regs.get(0x15004)&(7u<<18))==(6u<<18) && !regs.get(0x26000));
    assert(d.cursor(glyph,2870,1918,64,64,true));
    assert(regs.get(0x24010)==((1918u<<16)|2870));
    assert(d.restore() && regs.get(0x150fc)==0x30000);
    regs.get(0x15000)=5;regs.get(0x15004)=40;regs.uploads=0;
    assert(d.inspect(0xb0000000) && !d.sourceSplit && d.flip(2));
    assert(d.cursor(glyph,1420,-4,64,64,true));
    assert(regs.get(0x150fc)==0x30003 && regs.uploads==1);
    assert(regs.get(0x24000)==((60u<<16)|20) && regs.get(0x26008)==((4u<<16)|20));
    assert(d.cursor(glyph,2870,1918,64,64,true));
    assert(regs.get(0x150fc)==0x30002 && regs.get(0x26000)==((2u<<16)|10));
    assert(d.cursor(glyph,-7,18,128,128,true) && regs.get(0x150fc)==0x30001);
    assert(d.cursor(glyph,INT32_MAX,INT32_MIN,128,128,true) && regs.get(0x150fc)==0x30000);
    assert(!d.cursor(glyph,0,0,257,64,true) && !d.cursor(nullptr,2,3,64,64,true));
    static uint8_t padded[256*256*4]{};
    padded[(10*256+20)*4+3]=255;
    padded[(21*256+49)*4+3]=255;
    assert(d.cursor(padded,1410,-10,256,256,true));
    assert(regs.get(0x24000)==((12u<<16)|10) && regs.get(0x26008)==10);
    padded[(10*256+200)*4+3]=255;
    assert(!d.cursor(padded,1410,-10,256,256,true));
    assert(d.cursor(nullptr,0,0,256,256,false));
    assert(d.cursor(glyph,1429,100,64,64,true,true));
    assert(!d.poll() && !d.cursor(glyph,120,10,64,64,true,true));
    regs.pause();
    assert(d.poll()==1 && d.cursor(glyph,127,20,64,64,true,true));
    assert(d.flip(1) && d.poll()==1);
    regs.ticking=false;
    assert(!d.flip(1));
    regs.ticking=true;
    assert(d.restore() && regs.get(0x4014)==0xb0000000 && !regs.get(0x44080));
    regs.stuck=true;
    assert(!d.flip(2));
    regs.stuck=false;
    assert(d.restore());
    regs.powered=false;
    auto before=regs.writes;
    assert(!d.flip(1) && !d.restore() && regs.writes==before);
    puts("PASS split scanout, all 10800 guarded pages, edge clipping, timeout, restore and address isolation");
}

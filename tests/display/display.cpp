// SPDX-License-Identifier: MIT
// State, geometry and memory-isolation tests. No device mappings.
#define SURFACE_M7 1
#define M6_TABLET 1
#include "../../drivers/display/SurfaceScanout.h"
#include "../../drivers/display/DisplayEngine.h"
#include "../../drivers/display/DisplayMap.h"
#include "../../drivers/gpu/GpuMemory.h"
#include <cassert>
#include <cstdio>
#include <vector>

using namespace m7;
struct Registers {
    unsigned regs[0x46000/4]{};
    bool stuck=false, ticking=true, powered=true, arm=false, frozenLine=false;
    unsigned writes=0,uploads=0,flushes=0,last=0;
    unsigned &get(unsigned i) {assert(i<sizeof(regs) && surface6::DisplayMap::covers(surface6::DisplayMap::dpu+i));return regs[i/4];}
    bool live() {return powered;}
    void (*carrier)(void *)=nullptr;
    void *aim=nullptr;
    void carry() {if (carrier) carrier(aim);}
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
        get(off)=off==0x15018 && !stuck ? 0:val;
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
struct Memory {
    std::vector<uint64_t> buf;
    bool allocate(unsigned bytes) {buf.resize(bytes/8);return true;}
    uint64_t phys(unsigned n) {return 0x108000000ULL+n;}
    void *ptr(unsigned n) {return reinterpret_cast<uint8_t *>(buf.data())+n;}
};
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
    assert(d.edgeIn()==500*16667/2000+1);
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
int main() {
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
    Memory pool{};
    Tables<Memory> t{pool};
    assert(!t.build(0x90000000,0x90001000));
    assert(!t.build(0x90000000,0xfffff000));
    assert(t.build(0xb0000000,d.first) && t.verify() && t.mapped==28263);
    FrameSource layer{};
    layer.memory=&pool;
    layer.segment=[](void *,uint64_t offset,unsigned &size)->uint64_t {
        size=16384;
        return 0x200000000ULL+offset*2;
    };
    unsigned segments=0;
    assert(!t.mapSource(layer,&segments) && segments==panelBytes/16384);
    for (unsigned i=0;i<rootPages;i++) {
        auto a=t.root(i);
        assert(t.overlapsTable(a,page) && t.overlapsTable(a-page,2*page));
        if (i) assert(t.protectedPages[i]>t.protectedPages[i-1]);
    }
    // Compare against the original exhaustive guard at both ends of
    // each protected interval and for a fragmented range spanning it.
    for (unsigned i=0;i<rootPages;i++) for (int delta=-3;delta<=3;delta++) {
        uint64_t pa=t.root(i)+int64_t(delta)*page;
        for (unsigned len:{page,2*page,8*page}) {
            bool alias=false;
            for (unsigned k=0;k<rootPages;k++) alias|=t.root(k)>=pa && t.root(k)-pa<len;
            assert(t.overlapsTable(pa,len)==alias);
        }
    }
    assert(!t.descriptor(Gfx,importVA-page) && !t.descriptor(Gfx,importVA+panelBytes));
    for (unsigned i=0;i<panelBytes;i+=page) {
        const uint64_t pa=0x200000000ULL+2*(i&~16383u)+(i&16383u);
        assert(t.descriptor(Gfx,importVA+i)==(pa|panelXN|metalReadOnly));
        assert(!t.descriptor(Micro,importVA+i));
    }
    assert(t.mapSource(layer)==2);
    t.clearSource();
    layer.offset=1;
    assert(t.mapSource(layer)==1);
    layer.offset=0;
    layer.segment=[](void *,uint64_t,unsigned &n)->uint64_t {n=4096;return 0x90000000;};
    assert(t.mapSource(layer)==3);
    t.clearSource();
    assert(t.verify() && !t.descriptor(Gfx,importVA));
    unsigned data[148]{};
    for (unsigned i=0;i<2;i++) {
        const unsigned va=flipVA+i*flipStep;
        assert(!t.descriptor(Micro,va) && !t.descriptor(Gfx,va-page));
        assert(t.descriptor(Gfx,va)==((d.first+panelBytes*i)|panelXN|sharedPage));
        BlitStream command{data,148};
        assert(!command.build(RenderA+i,37,{panelWidth,16}));
        assert(command.build(RenderA+i,37,{panelWidth,panelHeight})==90);
        unsigned hits=0;
        for (unsigned j=0;j<90;j++) hits+=data[j]==va;
        assert(hits==1);
        BlitStream direct{data,148};
        assert(!direct.build(RestorePanel,37,{256,256,0,0,256,256},0,true));
        assert(direct.build(RenderA+i,37,{panelWidth,panelHeight},0,true)==90);
        hits=0;
        for (unsigned j=0;j<90;j++) {
            assert(data[j]!=sourceVA);
            hits+=data[j]==importVA;
        }
        assert(hits==1);
    }
    Broker b{};
    std::vector<uint8_t> src(panelBytes,55),back(panelBytes),in(panelBytes),out(panelBytes);
    b.context=&b;b.console=0xb0000000;b.input=in.data();b.state=Broker::Open;
    b.run=[](void *p,Job job,Shape shape) {
        auto &q=*static_cast<Broker *>(p);
        assert((job==ScanA || job==ScanB) && shape.bytes()==panelBytes);
        ++q.p.count;
        return true;
    };
    b.dpu.board=&regs;b.dpu.base=d.first;b.dpu.enabled=2;
    b.dpu.flip=[](void *,unsigned id) {return id==1;};
    b.dpu.restore=[](void *) {return true;};
    assert(b.present(src.data(),packedRow,back.data(),out.data(),panelWidth,panelHeight,packedRow,false));
    assert(src==back && b.p.targets==1 && b.p.flips==1 && !b.p.published);
    assert(!b.present(src.data(),packedRow,back.data(),out.data(),panelWidth,panelHeight,packedRow,true));
    assert(!b.dpu.enabled && b.dpu.restored==1 && b.p.targets==2 && b.p.flips==1);
    b.p.verifiedSource=1;
    b.pin=[](void *,const FrameSource &,const uint8_t *) {return true;};
    b.unpin=[](void *) {return true;};
    b.dpu.recover=[](void *,unsigned,uint8_t *) {};
    b.dpu.enabled=2;
    src[3]^=1;in[1]^=1;
    b.surfaceID=81;b.noteStore(81,0);
    assert(b.present(src.data(),packedRow,back.data(),out.data(),panelWidth,panelHeight,packedRow,true,false,&layer));
    assert(b.p.direct==1 && b.p.wsMatch==1 && b.p.wsDirect==1 && back!=src && in!=src);
    puts("PASS fragmented IOSurface, guarded read-only PTEs, direct flip, no CPU staging or shadow");
    puts("PASS split scanout, all 10800 guarded pages, edge clipping, timeout, restore and address isolation");
}

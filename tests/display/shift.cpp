// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The picture a little beside its place (PanelShift.h): the way through the places, the copy that puts it there, pixel by pixel on a model of the GPU's 2D
// engine that reads the command words, the pointer that goes along, and the way back when the processor takes over.
#undef NDEBUG
#define SURFACE_M7 1
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <set>
#include <utility>
#include <vector>
#include "../../drivers/display/SurfaceScanout.h"
#include "../../drivers/gpu/turnip/RingChecks.h"
using namespace m7;

// Reads what frameWords writes: registers, and a blit for each CP_BLIT, on memory of four bytes a pixel. Whatever it does not know ends the test.
struct Engine {
    std::map<uint32_t,uint32_t> reg;
    std::map<uint64_t,std::vector<uint32_t> *> memory;
    unsigned blits=0, waited=0;
    uint32_t &at(uint64_t address) {
        auto it=memory.upper_bound(address);
        assert(it!=memory.begin());--it;
        const uint64_t i=(address-it->first)/4;
        assert(!(address&3) && i<it->second->size());
        return (*it->second)[i];
    }
    uint64_t wide(uint32_t r) {return reg.at(r)|uint64_t(reg.at(r+1))<<32;}
    void blit() {
        ++blits;
        assert(waited);                                 // the engine is idle before each
        waited=0;
        const bool solid=reg.at(0x8c00)>>7&1;
        assert(reg.at(0x8c00)==reg.at(0x8500) && reg.at(0x8c17)==0x30);
        const uint64_t to=wide(0x8c18);
        const uint32_t row=reg.at(0x8c1a)*64,tl=reg.at(0x8505),br=reg.at(0x8506);
        const uint32_t x0=tl&0xffff,y0=tl>>16,x1=br&0xffff,y1=br>>16;
        assert(x0<=x1 && y0<=y1);
        if (!solid) assert(((reg.at(0x8502)-reg.at(0x8501))>>8)==x1-x0 && ((reg.at(0x8504)-reg.at(0x8503))>>8)==y1-y0);      // never scaled
        for (uint32_t y=y0;y<=y1;y++) for (uint32_t x=x0;x<=x1;x++) {
            uint32_t v;
            if (solid) v=reg.at(0x8c2c)|reg.at(0x8c2d)<<8|reg.at(0x8c2e)<<16|reg.at(0x8c2f)<<24;
            else {
                const uint32_t sx=(reg.at(0x8501)>>8)+x-x0,sy=(reg.at(0x8503)>>8)+y-y0,size=reg.at(0xb2c1);
                assert(sx<(size&0x7fff) && sy<(size>>15));
                v=at(wide(0xb2c2)+uint64_t(sy)*(reg.at(0xb2c4)>>3)+4*sx);
            }
            at(to+uint64_t(y)*row+4*x)=v;
        }
    }
    void run(const uint32_t *w,uint32_t n) {
        for (uint32_t i=0;i<n;) {
            const uint32_t h=w[i++];
            if (h>>28==4) {const uint32_t first=h>>8&0x3ffff,count=h&0x7f;for (uint32_t k=0;k<count;k++) reg[first+k]=w[i++];continue;}
            assert(h>>28==7);
            const uint32_t op=h>>16&0x7f,count=h&0x3fff;
            if (op==0x26) ++waited;
            else if (op==0x2c) {assert(count==1 && w[i]==3);blit();}
            else assert(op==0x17 || op==0x46 || op==0x12);
            i+=count;
        }
    }
};

static uint32_t pixel(uint32_t x,uint32_t y) {return 0xff000000u|(y+1)<<12|(x+1);}
static constexpr uint32_t black=0xff000000u;

static void copies() {
    constexpr uint32_t w=48,h=20,row=w*4,guard=0x5a5a5a5a;
    uint32_t plain[256],words[256];
    const uint32_t n=turnip::frameWords(plain,256,0x19000000,0x17000000,w,h,row,7);
    assert(turnip::frameWords(words,256,0x19000000,0x17000000,w,h,row,7,0,0)==n && !memcmp(plain,words,n*4));        // at its place: nothing else
    uint32_t most=0;
    for (unsigned p=0;p<PanelShift::places;p++) {
        int right,down;
        PanelShift::place(p,right,down);
        std::vector<uint32_t> from(w*h),to(w*h+2*w,guard);
        for (uint32_t y=0;y<h;y++) for (uint32_t x=0;x<w;x++) from[y*w+x]=pixel(x,y);
        const auto kept=from;
        Engine e;
        e.memory[0x19000000]=&from;e.memory[0x17000000-4*w]=&to;
        const uint32_t count=turnip::frameWords(words,256,0x19000000,0x17000000,w,h,row,7,right,down);
        assert(count<=256);
        most=count>most ? count:most;
        e.run(words,count);
        assert(from==kept && e.blits==1u+!!right+!!down);
        for (uint32_t i=0;i<w;i++) assert(to[i]==guard && to[w+w*h+i]==guard);
        for (int y=0;y<int(h);y++) for (int x=0;x<int(w);x++) {
            const int sx=x-right,sy=y-down;
            assert(to[w+y*w+x]==(sx>=0 && sx<int(w) && sy>=0 && sy<int(h) ? pixel(sx,sy):black));
        }
        // And back, for the processor: all that was on the panel is at its place again.
        PanelShift::undo(reinterpret_cast<uint8_t *>(to.data()+w),w,h,row,right,down);
        for (int y=0;y<int(h);y++) for (int x=0;x<int(w);x++)
            if (x+right>=0 && x+right<int(w) && y+down>=0 && y+down<int(h)) assert(to[w+y*w+x]==pixel(x,y));
        for (uint32_t i=0;i<w;i++) assert(to[i]==guard && to[w+w*h+i]==guard);
    }
    // For the panel's own size there is room for the commands twice in a page (SurfaceTurnip.cpp, show).
    assert(turnip::frameWords(words,256,0x19000000,0x17000000,panelWidth,panelHeight,packedRow,7,-3,3)==most && most<4096/8);
}

static void places() {
    std::set<std::pair<int,int>> seen;
    int x=0,y=0,px,py;
    unsigned corners=0;
    PanelShift::place(PanelShift::places-1,px,py);
    for (unsigned n=0;n<PanelShift::places;n++,px=x,py=y) {
        PanelShift::place(n,x,y);
        assert(abs(x)<=3 && abs(y)<=3 && abs(x-px)<=1 && abs(y-py)<=1 && (x!=px || y!=py));
        corners+=x!=px && y!=py;
        seen.insert({x,y});
    }
    assert(seen.size()==49 && corners==1);
    PanelShift s;
    s.take(1,180*5);assert(!s.x[1] && !s.y[1] && !s.right());      // off: at its place, whatever the time
    s.on=1;s.take(1,180*5);s.take(2,180*5+180);
    PanelShift::place(5,x,y);assert(s.x[1]==x && s.y[1]==y && !s.right() && !s.down());      // nothing posted yet
    s.posted=1;assert(s.right()==x && s.down()==y);
    PanelShift::place(6,x,y);s.posted=2;assert(s.right()==x && s.down()==y);
    s.take(0,180*9);s.take(3,180*9);assert(!s.x[0] && !s.y[0]);
    s.take(2,(1ull<<40)*180+17);                                    // any time
    s.on=0;s.take(2,180*6);assert(!s.right() && !s.down());
}

static void pointer() {
    static int at[2],loads,sends;
    static bool shown;
    const auto log=std::make_unique<PresentationLog::Data>();
    *log={};
    Broker b{};
    static const FrameGate gate{};
    b.trace.data=log.get();log->gate=&gate;b.context=&b;
    b.console=0xb0000000;b.dpu.base=0x94020000;b.dpu.slot=1;
    Broker::store(b.state,Broker::Open);Broker::store(b.dpu.enabled,2);b.powered(true,true);
    b.dpu.restore=[](void *) {return true;};
    log->pointer.load=[](void *,const uint8_t *,int x,int y,unsigned,unsigned,bool show) {at[0]=x;at[1]=y;shown=show;++loads;return true;};
    b.dpu.pointer=[](void *,const uint8_t *,int x,int y,unsigned,unsigned,bool show) {at[0]=x;at[1]=y;shown=show;++sends;return true;};
    std::vector<uint8_t> desktop(panelBytes),output(panelBytes),glyphs(SurfaceScanout::cursorBytes,255);
    SurfaceScanout scan{};
    scan.width=panelWidth;scan.height=panelHeight;scan.row=packedRow;scan.desktop=desktop.data();scan.output=output.data();scan.cursor=glyphs.data();scan.broker=&b;
    scan.ready=true;scan.hwCursor=true;scan.cw=scan.ch=32;scan.x=500;scan.y=400;
    // A frame at its place: the pointer has not moved, and nothing is written for it.
    b.shift.posted=1;scan.carry();assert(!loads && !sends);
    // The next one stands elsewhere: the pointer goes with its flush, though nobody has moved it.
    b.shift.on=1;b.shift.take(2,180*20);b.shift.posted=2;
    int x,y;
    PanelShift::place(20,x,y);
    assert(x || y);
    scan.carry();assert(loads==1 && at[0]==500+x && at[1]==400+y && shown);
    scan.carry();assert(loads==1);
    // By itself, without a frame: with the distance of the picture that is there. What the system knows of it stays as it was.
    scan.moveCursor(600,410,true);assert(sends==1 && at[0]==600+x && at[1]==410+y && scan.x==600 && scan.y==410);
    // The processor takes over: the panel's picture goes back to its place, and the pointer with it.
    static std::vector<uint32_t> panel;
    panel.assign(panelWidth*panelHeight,black);
    for (int j=0;j<int(panelHeight);j++) for (int i=0;i<int(panelWidth);i++) {
        const int sx=i-x,sy=j-y;
        if (sx>=0 && sx<int(panelWidth) && sy>=0 && sy<int(panelHeight)) panel[j*panelWidth+i]=0xff000000u|uint32_t(sy*4096+sx);
    }
    b.dpu.recover=[](void *,unsigned slot,uint8_t *dst) {assert(slot==2);memcpy(dst,panel.data(),panelBytes);};
    b.dpu.slot=2;scan.pending=false;
    scan.leaveHardware(5);
    const auto *now=reinterpret_cast<const uint32_t *>(output.data());
    for (int j=3;j<int(panelHeight)-3;j+=7) for (int i=3;i<int(panelWidth)-3;i+=5) assert(now[j*panelWidth+i]==(0xff000000u|uint32_t(j*4096+i)));
    assert(!b.shift.posted && !b.shift.right() && !b.dpu.slot);
}

int main() {
    places();copies();pointer();
    puts("PASS the picture beside its place: 49 places one pixel apart, each copy right in every pixel, the pointer with it, and back for the processor");
}

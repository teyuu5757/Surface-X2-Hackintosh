// SPDX-License-Identifier: MIT
// Exercise the actual display-side handoff independently of the PM4 model.
#define M6_TABLET 1
#define SURFACE_M7 1
#include "../../drivers/display/SurfaceScanout.h"
#include "../../drivers/gpu/GpuBlit.h"
#include "../../drivers/gpu/CompactKernel.h"
#include <cassert>
#include <cstring>
#include <vector>

int main() {
    using namespace m7;
    DesktopProgress stuck{}, live{}, late{}, few{};
    for (unsigned i=1;i<=75;i++) {
        assert(!stuck.sample(2));
        assert(!few.sample(i<65 ? 2:10));
        assert(late.sample(i<74 ? 33:33+i)==(i==75));
        if (i<=17) assert(live.sample(i)==(i==17));
    }
    assert(!stuck.sample(50) && !stuck.sample(99));
    std::vector<unsigned char> input(3+4096,0x75), output(3*4096+1,0x11);
    input[0]=0;input[1]=1;input[2]=0;
    auto expand=[&]() {return M7ExpandPages(input.data(),input.size(),output.data(),output.size()-1);};
    assert(expand());
    for (unsigned i=0;i<3*4096;i++) assert(output[i]==(i/4096==1 ? 0x75:0));
    assert(output.back()==0x11);
    for (unsigned char invalid:{1,2,255}) {input[2]=invalid;assert(!expand());}
    input[2]=0;input[1]=0;assert(!expand());
    input[1]=1;input.pop_back();assert(!expand());
    assert(!M7ExpandPages(input.data(),2,output.data(),3*4096));
    unsigned stream[maxPacketWords+1]{};
    for (unsigned op=1;op<=6;op++) {
        unsigned n=op==1 ? 117:op==5 ? 123:90;
        for (unsigned cap=0;cap<=n;cap++) {
            stream[cap]=0xfeedface;
            BlitStream out{stream,cap};
            assert(out.build(op,1)==(cap==n ? n:0));
            assert(stream[cap]==0xfeedface);
        }
    }
    BlitStream bad{stream,maxPacketWords};
    assert(!bad.build(0,1) && !bad.build(4,0) && !bad.build(7,1));
    constexpr unsigned w=260,h=259,row=w+4;
    std::vector<unsigned> bg(w*h,0xff3a4b5c), frame(row*h,0x12345678), sprite(256*256);
    SurfaceScanout s{};
    s.width=w;s.height=h;s.row=row*4;
    s.desktop=reinterpret_cast<uint8_t *>(bg.data());
    s.cursor=reinterpret_cast<uint8_t *>(sprite.data());
    s.output=reinterpret_cast<uint8_t *>(frame.data());
    s.ready=true;s.x=4;s.y=3;s.cw=256;s.ch=256;
    CursorLayer a{};
    s.layer=&a;
    auto draw=[&]() {
        a.publish(CursorLayer::Wanted);
        a.capture(s);
        assert(a.get()==CursorLayer::Ready);
        for (unsigned i=0;i<tileCount;i++) a.image[i]=CursorLayer::over(a.fg[i],a.bg[i]);
        a.publish(CursorLayer::Rendered);
    };
    sprite[0]=0x80223f77;sprite[256+1]=0xff00ff51;
    s.drawCursor(false);
    auto reference=frame;
    frame.assign(row*h,0x12345678);
    s.output=reinterpret_cast<uint8_t *>(frame.data());
    draw();
    s.drawCursor(false);
    assert(a.get()==CursorLayer::Used && frame[3*row+4]==reference[3*row+4] && frame[4*row+5]==sprite[257]);
    assert(frame[3*row+68]==0x12345678 && frame[3*row+w]==0x12345678);
    draw();s.x++;
    assert(!a.present(s) && a.get()==CursorLayer::Stale);
    draw();bg[3*w+5]^=2;
    assert(!a.present(s) && a.get()==CursorLayer::Stale);
    draw();sprite[256+1]^=2;
    assert(!a.present(s) && a.get()==CursorLayer::Stale);
    draw();sprite[128]=0xff111222;
    assert(!a.present(s));sprite[128]=0;
    draw();s.cursorVisible=false;assert(!a.present(s));s.cursorVisible=true;
    draw();s.turns=1;assert(!a.present(s));s.turns=0;
    draw();s.x=INT32_MIN;assert(!a.present(s));
    s.x=INT32_MAX;a.publish(CursorLayer::Wanted);a.capture(s);assert(a.get()==CursorLayer::Wanted);
    s.x=4;s.cw=s.ch=32;sprite[128]=0;
    draw();assert(a.present(s));
    a.publish(CursorLayer::Cached);
    assert(a.present(s));s.x+=40;assert(!a.present(s));
    bg[3*w+5]^=2;s.x=4;draw();assert(a.present(s));
    a.publish(CursorLayer::Cached);s.x=90;assert(a.present(s));
    sprite[0]=0xffce5a45;
    s.drawCursor(false);
    assert(frame[3*row+90]==sprite[0]); // changed cursor falls back immediately
    std::memset(sprite.data(),0,sprite.size()*4);
    a.publish(CursorLayer::Wanted);a.capture(s);assert(a.get()==CursorLayer::Wanted);
    assert(a.rejected&CursorLayer::Empty);
    s.cw=s.ch=256;s.x=-112;s.y=-101;
    sprite[100*256+111]=0xff00ff00; // outside the top and left edges
    sprite[101*256+112]=0xff141516;
    sprite[104*256+114]=0xff876543;
    draw();assert(a.cropX==112 && a.cropY==101 && a.width==3 && a.height==4);
    assert(a.present(s) && frame[0]==0xff141516 && frame[row*3+2]==0xff876543);
    assert(frame[w]==0x12345678);
    draw();s.x++;s.y++;assert(!a.present(s));
    sprite[101*256+200]=0xff123456;
    a.publish(CursorLayer::Wanted);a.capture(s);
    assert(a.get()==CursorLayer::Wanted && (a.rejected&CursorLayer::TooLarge));
    s.x=INT32_MAX;s.y=INT32_MIN;a.capture(s);assert(a.get()==CursorLayer::Wanted);
    a.publish(CursorLayer::Closed);assert(!a.present(s));
    // Motion before image, a negative origin, and hide followed by a new swap.
    a.advertised=1;
    assert(!a.applyMotion(s));
    a.motion(100,120,true);a.motion(0xffff,11,false);
    assert(a.applyMotion(s) && s.x==-1 && s.y==11 && !s.cursorVisible);
    unsigned icon[]={0xff123456,0xff765432};
    SurfaceScanout::Pixels ptr{reinterpret_cast<uint8_t *>(icon),8,2,1},empty{};
    a.recordSwap(true,true);
    s.present(nullptr,&ptr,-2,-1);
    assert(s.cursorVisible && s.x==-3 && s.y==10);
    a.publish(CursorLayer::Wanted);
    a.motion(12,9,true);
    assert(a.applyMotion(s) && s.x==10 && s.y==8 && frame[row*8+10]==icon[0]);
    assert(a.get()==CursorLayer::Ready && a.width==2 && a.height==1);
    a.publish(CursorLayer::Rendered);
    a.motion(20,10,true);
    auto shown=a.shown,cpu=a.cpu;
    s.drawCursor(false);
    assert(a.get()==CursorLayer::Stale && a.shown==shown && a.cpu==cpu+1);
    assert(a.applyMotion(s) && s.x==18 && s.y==9);
    assert(frame[row*8+10]==bg[w*8+10] && frame[row*9+18]==icon[0]);
    a.recordSwap(false,true);
    s.present(nullptr,&empty,0,0);
    assert(!s.cursorVisible && !s.cw && frame[row*9+18]==bg[w*9+18]);
    a.recordSwap(true,false);
    assert(a.swaps==3 && a.clears==1 && a.maps==1 && a.failures==1 && a.motions==4);
    assert(a.add(INT32_MIN,-1)==INT32_MIN && a.add(INT32_MAX,1)==INT32_MAX);
}

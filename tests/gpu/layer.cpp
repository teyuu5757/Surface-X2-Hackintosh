// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The pointer as WindowServer sends it, by images and by moves, drawn on the CPU's picture: SurfaceScanout.h with CursorLayer.h, without
// the display engine.
#define M6_TABLET 1
#define SURFACE_M7 1
#include "../../drivers/display/SurfaceScanout.h"
#include "../../drivers/gpu/CompactKernel.h"
#include <cassert>
#include <vector>

int main() {
    using namespace m7;
    // The recovery image of the loader (boot/patches/surface-recovery): pages with and without content.
    {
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
    }
    constexpr unsigned w=260,h=259,row=w+4;
    std::vector<unsigned> bg(w*h,0xff3a4b5c), frame(row*h,0x12345678), sprite(256*256);
    SurfaceScanout s{};
    s.width=w;s.height=h;s.row=row*4;
    s.desktop=reinterpret_cast<uint8_t *>(bg.data());
    s.cursor=reinterpret_cast<uint8_t *>(sprite.data());
    s.output=reinterpret_cast<uint8_t *>(frame.data());
    s.ready=true;
    CursorLayer a{};
    s.layer=&a;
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
    a.motion(12,9,true);
    assert(a.applyMotion(s) && s.x==10 && s.y==8 && frame[row*8+10]==icon[0]);
    a.motion(20,10,true);
    const auto cpu=a.cpu;
    s.drawCursor(false);
    assert(a.cpu==cpu+1);
    assert(a.applyMotion(s) && s.x==18 && s.y==9);
    assert(frame[row*8+10]==bg[w*8+10] && frame[row*9+18]==icon[0]);
    a.recordSwap(false,true);
    s.present(nullptr,&empty,0,0);
    assert(!s.cursorVisible && !s.cw && frame[row*9+18]==bg[w*9+18]);
    a.recordSwap(true,false);
    assert(a.swaps==3 && a.clears==1 && a.maps==1 && a.failures==1 && a.motions==4);
    assert(a.add(INT32_MIN,-1)==INT32_MIN && a.add(INT32_MAX,1)==INT32_MAX);
}

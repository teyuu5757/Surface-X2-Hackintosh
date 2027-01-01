// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// A fill and a copy by the GPU's 2D engine on two pages, and what has to be on them afterwards. SurfaceTurnip.cpp runs them at the start
// of the GPU, on one ring after the other and with one thing changed at a time.
//
// 27.3-0.0.17 on the Surface: every fill and copy of a program landed in exactly the right place and wrote 0, while the command
// processor's own writes were right. The registers at the blit were those of the Surface's own copies before, which are correct on the same GPU. So
// what differs is around them: the switch of rings, what the CP puts back after one, or the packets around a submission. These checks
// tell which. The answer (27.3-0.0.18, measured): right on ring 0 until the first switch, 0 on every ring from there on, with or without
// the GMEM's save and restore and with an empty list of registers; the switch had left 41 registers of the list with other values.
// Their commands are the ones the Surface's driver has filled and copied with since its bring-up (deprecated/gpu/replay/GpuBlit.h).
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace turnip {
// A page is a picture of 64 by 16 pixels, 4 bytes each. Every row starts as guard, but for the four of the source.
enum : uint32_t {CanvasWidth=64, CanvasHeight=16, CanvasWords=CanvasWidth*CanvasHeight,
                 FillRow=1, SourceRow=5, CopyRow=9, CheckRows=2, CheckWords=128};
constexpr uint32_t checkGuard=0x11111111, checkColor=0x22222222;
constexpr uint32_t checkSource(uint32_t i) {return 0xff000000u|((i*0x9e3779b1u)>>8);}
constexpr bool inRows(uint32_t word,uint32_t first) {return word/CanvasWidth>=first && word/CanvasWidth<first+CheckRows;}
constexpr uint32_t checkBefore(uint32_t i) {return i/CanvasWidth>=4 && i/CanvasWidth<8 ? checkSource(i):checkGuard;}
// COPIED: the page has the copy as well as the fill.
constexpr uint32_t checkAfter(uint32_t i,bool copied) {
    return inRows(i,FillRow) ? checkColor:copied && inRows(i,CopyRow) ? checkSource(i-(CopyRow-SourceRow)*CanvasWidth):checkBefore(i);
}

struct Check {
    uint32_t which;                     // CheckKind
    uint32_t status;                    // 0, or the IOReturn it ended with: then nothing below was read
    uint32_t fill,low,copy;             // a pixel of the fill, of the fill on the low page, and of the copy
    uint32_t wrong;                     // words of both pages that are not what they should be
    bool good() const {return !status && !wrong;}
};
// Each says what is new against the one before.
enum CheckKind : uint32_t {
    CheckPlain,                         // ring 0 as the Surface's own ring was: nothing of a switch is set up
    CheckSaves,                         // RB_CONTEXT_SWITCH_GMEM_SAVE_RESTORE_ENABLE is 1
    CheckBegun,                         // the list of registers is written, and a8xx_preempt_start ran
    CheckOther,                         // ring 1, behind the first switch
    CheckFramed,                        // ring 1 again, with the packets around a program's submission
    CheckBack,                          // ring 0, behind a second switch
    // 6 to 8 were ways around it that 27.3-0.0.18 tried in vain. Only if one of the last three is wrong and CheckBegun is right:
    CheckRepaired=9,                    // ring 0 without another switch, every register of the list written back by the CPU
    CheckAlone,                         // the same as a program's submission, now that the CP stays on ring 0
    CheckMost=8                         // so many run in one start
};

// Where in the picture a frame goes, its own size, the bytes of its rows, and its size in the picture.
struct Place {uint32_t left,top,width,height,row,shownWidth,shownHeight;};

namespace detail {
constexpr uint32_t oddOnes(uint32_t v) {v^=v>>16;v^=v>>8;v^=v>>4;return ~0x6996u>>(v&15)&1;}
struct Words {
    uint32_t *to,room,n;
    void word(uint32_t v) {if(n<room)to[n]=v;++n;}
    void packet(uint32_t opcode,uint32_t count) {word(0x70000000u|oddOnes(opcode)<<23|opcode<<16|oddOnes(count)<<15|count);}
    void regs(uint32_t first,uint32_t count) {word(0x40000000u|oddOnes(first)<<27|first<<8|oddOnes(count)<<7|count);}
    void reg(uint32_t at,uint32_t v) {regs(at,1);word(v);}
    void event(uint32_t v) {packet(0x46,1);word(v);}
    void idle() {packet(0x26,0);}
    void blit(uint32_t row) {
        regs(0x8505,2);word(row<<16);word((row+CheckRows-1)<<16|(CanvasWidth-1));
        idle();
        packet(0x2c,1);word(3);                         // CP_BLIT, BLIT_OP_SCALE
    }
    // What every stream of blits begins and ends with, as there.
    void open(uint32_t caches) {
        packet(0x17,1);word(1u<<27|1);                  // BR alone, no binning
        idle();
        event(0x19);event(0x18);event(0x33);            // both CCUs and the caches forget what they have
        idle();
        reg(0xab1f,0x3f);                               // SP_UPDATE_CNTL: nothing pending is loaded
        idle();
        reg(0xab02,0);reg(0xb182,4);reg(0xb183,0);
        reg(0x88f1,1);reg(0x8c34,0);reg(0xb2d1,0);
        reg(0x88e5,caches);
        reg(0x8c01,0);
    }
    void close() {
        event(0x21);                                    // the colour cache to the caches behind it, and those to memory
        idle();
        event(0x31);
        packet(0x12,0);
        idle();
    }
    void target(uint64_t page,bool solid,uint32_t row=CanvasWidth*4) {
        constexpr uint32_t rgba8=0x30,all=15;
        const uint32_t control=all<<20|rgba8<<8|(solid ? 128u:0u);
        reg(0x8c00,control);reg(0x8500,control);        // RB_A2D_BLT_CNTL, GRAS_A2D_BLT_CNTL
        reg(0xb2d2,1u<<29);reg(0xa9bf,all<<12|rgba8<<3);
        regs(0x8c17,4);word(rgba8);word(uint32_t(page));word(uint32_t(page>>32));word(row/64);
    }
    // All of a picture of four bytes a pixel, to one of the same size and rows.
    void picture(uint64_t from,uint64_t to,uint32_t width,uint32_t height,uint32_t row) {
        target(to,false,row);
        regs(0xb2c0,5);word(0x30|1u<<20|1u<<22);word(width|height<<15);word(uint32_t(from));word(uint32_t(from>>32));word(row<<3);
        regs(0x8501,4);word(0);word((width-1)<<8);word(0);word((height-1)<<8);
        regs(0x8505,2);word(0);word((height-1)<<16|(width-1));
        idle();
        packet(0x2c,1);word(3);
    }
    void part(uint32_t left,uint32_t top,uint32_t right,uint32_t bottom) {
        regs(0x8505,2);word(top<<16|left);word((bottom-1)<<16|(right-1));
        idle();
        packet(0x2c,1);word(3);
    }
    // The same, RIGHT and DOWN pixels beside its place (drivers/display/PanelShift.h): what is uncovered is black, and as much is cut off on the other
    // side. Few pixels, and less than the picture has. Without them it is picture(), word for word.
    // 27.3-1.1.4: a frame smaller than the picture goes to its place the same way, and a whole one is a smaller one that has the picture's size.
    void picture(uint64_t from,uint64_t to,uint32_t width,uint32_t height,uint32_t row,int right,int down,const Place &f) {
        const bool scaled=f.shownWidth!=f.width || f.shownHeight!=f.height;
        if(!right && !down && !scaled && f.width==width && f.height==height && f.row==row) {picture(from,to,width,height,row);return;}
        const int x=int(f.left)+right,y=int(f.top)+down,endX=x+int(f.shownWidth),endY=y+int(f.shownHeight);
        const uint32_t l=x>0?uint32_t(x):0,t=y>0?uint32_t(y):0,cutL=uint32_t(int(l)-x),cutT=uint32_t(int(t)-y);
        const uint32_t r=endX<int(width)?uint32_t(endX):width,b=endY<int(height)?uint32_t(endY):height;     // of the part that is still seen: L to R, T to B
        target(to,true,row);
        regs(0x8c2c,4);word(0);word(0);word(0);word(255);
        if(l)part(0,0,l,height);
        if(r<width)part(r,0,width,height);
        if(t)part(l,0,r,t);
        if(b<height)part(l,b,r,height);
        idle();
        target(to,false,row);
        // Of what is seen, the place in the frame: in whole pixels, as Mesa describes these registers. Where the shift cuts some off, that moves the rest by half a pixel at most.
        const auto inX=[&](uint32_t v) {return uint32_t((uint64_t(v)*f.width+f.shownWidth/2)/f.shownWidth);};
        const auto inY=[&](uint32_t v) {return uint32_t((uint64_t(v)*f.height+f.shownHeight/2)/f.shownHeight);};
        regs(0xb2c0,5);word(0x30|1u<<20|1u<<22|(scaled ? 1u<<16:0));word(f.width|f.height<<15);word(uint32_t(from));word(uint32_t(from>>32));word(f.row<<3);
        regs(0x8501,4);word(inX(cutL)<<8);word((inX(cutL+r-l)-1)<<8);word(inY(cutT)<<8);word((inY(cutT+b-t)-1)<<8);
        part(l,t,r,b);
    }
    void fill(uint64_t page) {
        target(page,true);
        regs(0x8c2c,4);
        for(uint32_t i=0;i<4;++i)word(checkColor>>(8*i)&255);
        blit(FillRow);
    }
    void copy(uint64_t page) {
        target(page,false);
        regs(0xb2c0,5);word(0x30|1u<<20|1u<<22);word(CanvasWidth|CanvasHeight<<15);word(uint32_t(page));word(uint32_t(page>>32));
        word(CanvasWidth*4<<3);
        regs(0x8501,4);word(0);word((CanvasWidth-1)<<8);word(SourceRow<<8);word((SourceRow+CheckRows-1)<<8);
        blit(CopyRow);
    }
};
}
// The fill on both pages and the copy on the first; ends with the results in memory. CACHES: RB_CCU_CACHE_CNTL as the Surface's
// driver has it. The number of words, more than ROOM if they did not fit.
inline uint32_t checkWords(uint32_t *to,uint32_t room,uint64_t page,uint64_t low,uint32_t caches)
{
    detail::Words w={to,room,0};
    w.open(caches);
    w.fill(page);
    w.fill(low);
    w.copy(page);
    w.close();
    return w.n;
}
// The copy of a frame of the desktop to a picture that the display shows: those of GpuBlit.h (RenderA and
// RenderB), without its stamps. The number of words, more than ROOM if they did not fit.
inline uint32_t frameWords(uint32_t *to,uint32_t room,uint64_t from,uint64_t into,uint32_t width,uint32_t height,uint32_t row,uint32_t caches,
    int right,int down,const Place &place)
{
    detail::Words w={to,room,0};
    w.open(caches);
    w.picture(from,into,width,height,row,right,down,place);
    w.close();
    return w.n;
}
inline uint32_t frameWords(uint32_t *to,uint32_t room,uint64_t from,uint64_t into,uint32_t width,uint32_t height,uint32_t row,uint32_t caches,
    int right=0,int down=0)
{
    return frameWords(to,room,from,into,width,height,row,caches,right,down,{0,0,width,height,row,width,height});
}
inline void checkPaint(volatile uint32_t *page) {for(uint32_t i=0;i<CanvasWords;++i)page[i]=checkBefore(i);}
inline void checkJudge(const volatile uint32_t *page,const volatile uint32_t *low,Check &c)
{
    c.fill=page[FillRow*CanvasWidth+5];c.low=low[FillRow*CanvasWidth+5];c.copy=page[CopyRow*CanvasWidth+5];
    c.wrong=0;
    for(uint32_t i=0;i<CanvasWords;++i)c.wrong+=(page[i]!=checkAfter(i,true))+(low[i]!=checkAfter(i,false));
}
}

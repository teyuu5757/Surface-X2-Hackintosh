// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// A picture that has another size than the panel (drivers/display/FramePlace.h), and the commands that copy it (RingChecks.h). The commands for the panel's own size are
// those of 27.3-1.1.3, word for word, at every distance of the pixel shift. All of them are also carried out here, on a model of the blitter, and every pixel is looked at.
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <cstring>
#include <map>
#include <vector>
#include "../../drivers/display/FramePlace.h"
#include "../../drivers/display/PanelShift.h"
#include "../../drivers/gpu/turnip/RingChecks.h"
using surface6::FramePlace;
using turnip::Place;

// The copy as it was in 27.3-1.1.3.
struct Was : turnip::detail::Words {
    void was(uint64_t from,uint64_t to,uint32_t width,uint32_t height,uint32_t row,int right,int down) {
        if(!right && !down) {picture(from,to,width,height,row);return;}
        const uint32_t l=right>0?uint32_t(right):0,t=down>0?uint32_t(down):0,cutL=right<0?uint32_t(-right):0,cutT=down<0?uint32_t(-down):0;
        const uint32_t r=width-cutL,b=height-cutT;
        target(to,true,row);
        regs(0x8c2c,4);word(0);word(0);word(0);word(255);
        if(l)part(0,0,l,height);
        if(r<width)part(r,0,width,height);
        if(t)part(l,0,r,t);
        if(b<height)part(l,b,r,height);
        idle();
        target(to,false,row);
        regs(0xb2c0,5);word(0x30|1u<<20|1u<<22);word(width|height<<15);word(uint32_t(from));word(uint32_t(from>>32));word(row<<3);
        regs(0x8501,4);word(cutL<<8);word((width-l-1)<<8);word(cutT<<8);word((height-t-1)<<8);
        part(l,t,r,b);
    }
};

constexpr uint64_t From=0x19000000, Into=0x17000000;
struct Blitter {
    std::vector<uint32_t> from,into;
    uint32_t outside=0,blits=0,filtered=0;
    uint32_t part[8]={};            // of the last one that reads: the source's L, T, R, B, then the target's
    void run(const uint32_t *w,uint32_t n) {
        std::map<uint32_t,uint32_t> r;
        for(uint32_t i=0;i<n;) {
            const uint32_t h=w[i++];
            if(h>>28==4) {const uint32_t at=h>>8&0x3ffff,c=h&127;for(uint32_t k=0;k<c;++k)r[at+k]=w[i++];continue;}
            assert(h>>28==7);
            const uint32_t op=h>>16&127,c=h&0x3fff;
            if(op==0x2c) {
                assert(c==1 && w[i]==3);
                ++blits;
                const uint32_t l=r[0x8505]&0xffff,t=r[0x8505]>>16,right=r[0x8506]&0xffff,bottom=r[0x8506]>>16;
                assert(l<=right && t<=bottom);
                const uint32_t pitch=r[0x8c1a]*16;                  // in pixels
                assert((uint64_t(r[0x8c19])<<32|r[0x8c18])==Into && r[0x8c00]==r[0x8500]);
                const bool solid=r[0x8c00]>>7&1;
                uint32_t sl=0,st=0;
                if(!solid) {
                    assert((uint64_t(r[0xb2c3])<<32|r[0xb2c2])==From);
                    sl=r[0x8501]>>8;st=r[0x8503]>>8;
                    for(uint32_t k=0x8501;k<0x8505;++k)assert(!(r[k]&255) && r[k]<1u<<22);
                    assert((r[0x8502]>>8)<(r[0xb2c1]&0x7fff) && (r[0x8504]>>8)<(r[0xb2c1]>>15) && sl<=(r[0x8502]>>8) && st<=(r[0x8504]>>8));
                    const uint32_t sr=r[0x8502]>>8,sb=r[0x8504]>>8,now[]={sl,st,sr,sb,l,t,right,bottom};
                    memcpy(part,now,sizeof now);
                    assert((r[0xb2c0]&~(1u<<16))==(0x30|1u<<20|1u<<22));
                    // With the filter it is another size. The model takes the nearest pixel, which is enough to see where everything goes.
                    if(r[0xb2c0]>>16&1) {
                        ++filtered;
                        for(uint32_t y=t;y<=bottom;++y)for(uint32_t x=l;x<=right;++x) {
                            const uint32_t sx=sl+(2*(x-l)+1)*(sr-sl+1)/(2*(right-l+1)),sy=st+(2*(y-t)+1)*(sb-st+1)/(2*(bottom-t+1));
                            into.at(uint64_t(y)*pitch+x)=from.at(uint64_t(sy)*(r[0xb2c4]>>3)/4+sx);
                        }
                        i+=c;
                        continue;
                    }
                    // Pixel for pixel: as many of them on both sides, all inside the source.
                    assert(sr-sl==right-l && sb-st==bottom-t);
                }
                for(uint32_t y=t;y<=bottom;++y)for(uint32_t x=l;x<=right;++x) {
                    const uint64_t at=uint64_t(y)*pitch+x;
                    if(at>=into.size() || x>=pitch) {++outside;continue;}
                    into[at]=solid ? r[0x8c2f]<<24|r[0x8c2e]<<16|r[0x8c2d]<<8|r[0x8c2c]:from.at(uint64_t(y-t+st)*(r[0xb2c4]>>3)/4+(x-l+sl));
                }
            }
            i+=c;
        }
    }
};
static uint32_t pixel(uint32_t x,uint32_t y) {return 0x01000000u+y*4099+x;}

int main()
{
    // The panel's own size: as before, at every distance that the pixel shift may ask for.
    unsigned same=0;
    for(int right=-63;right<64;++right)for(int down=-63;down<64;down+=(right&7) ? 9:1) {
        uint32_t a[512],b[512];
        Was w={a,512,0};
        w.open(0x1234);w.was(From,Into,2880,1920,11520,right,down);w.close();
        const uint32_t n=turnip::frameWords(b,512,From,Into,2880,1920,11520,0x1234,right,down);
        const Place whole={0,0,2880,1920,11520,2880,1920};
        assert(n==w.n && n<512 && !memcmp(a,b,n*4) && turnip::frameWords(b,512,From,Into,2880,1920,11520,0x1234,right,down,whole)==n && !memcmp(a,b,n*4));
        ++same;
    }
    // Which sizes are taken for a smaller desktop, and where they go.
    assert(FramePlace::smaller(2868,1792,2880,1920) && FramePlace::smaller(1440,960,2880,1920) && FramePlace::smaller(2880,1919,2880,1920));
    assert(!FramePlace::smaller(2880,1920,2880,1920) && !FramePlace::smaller(2881,1792,2880,1920) && !FramePlace::smaller(2868,1921,2880,1920));
    assert(!FramePlace::smaller(1439,1000,2880,1920) && !FramePlace::smaller(2868,959,2880,1920) && !FramePlace::smaller(0,0,2880,1920) && !FramePlace::smaller(~0ull,~0ull,2880,1920));
    constexpr FramePlace::Box corner{0,0,2868,1792},below{6,128,2868,1792},whole{0,0,2880,1920},wrong{-5,0,2868,1792},far{100,0,2868,1792},none{};
    const auto at=[](const FramePlace::Box &told) {return FramePlace::middle(2868,1792,2880,1920,told);};
    assert(at(corner).left==6 && at(corner).top==64);
    // The pointer keeps its distance to the picture's corner, whatever the system says of that; and nothing changes for the panel's own size.
    assert(at(corner).x(10)==16 && at(corner).y(10)==74 && at(below).x(16)==16 && at(below).y(138)==74);
    for(const auto &b:{wrong,far,none}) assert(at(b)==at(corner));
    assert(at(whole).x(0)==6 && at(whole).x(2880)==2874 && at(whole).y(0)==64 && at(whole).y(1920)==1856 && at(whole).y(-60)==8);
    constexpr FramePlace own{};
    for(const int v:{INT32_MIN,-1,0,7,INT32_MAX}) assert(own.x(v)==v && own.y(v)==v && at(corner).x(v)>=v);
    // Every pixel, on a small panel: all sizes that are taken, at every place of the pixel shift, with the padding of the rows, over what an older picture left.
    constexpr uint32_t W=80,H=60,Row=5*64;
    unsigned looked=0;
    for(uint32_t w=W/2;w<=W;w+=w<W-9 ? 7:1)for(uint32_t h=H/2;h<=H;h+=h<H-9 ? 7:1)for(unsigned n=0;n<=49;++n) {
        int right=0,down=0;
        if(n)m7::PanelShift::place(n-1,right,down);
        const uint32_t row=w==W ? Row:(w*4+63)/64*64;
        const bool full=w==W && h==H;
        const auto p=full ? FramePlace{}:FramePlace::middle(w,h,W,H,{0,0,int(w),int(h)});
        assert(full || (p.left==int(W-w)/2 && p.top==int(H-h)/2));
        Blitter g;
        g.from.assign(row/4*h,0xbad0bad0);g.into.assign(Row/4*H,0xffffffff);
        for(uint32_t y=0;y<h;++y)for(uint32_t x=0;x<w;++x)g.from[y*row/4+x]=pixel(x,y);
        uint32_t words[512];
        const uint32_t c=turnip::frameWords(words,512,From,Into,W,H,Row,0,right,down,{uint32_t(p.left),uint32_t(p.top),w,h,row,w,h});
        assert(c<=512);
        g.run(words,c);
        assert(!g.outside && !g.filtered);
        for(int y=0;y<int(H);++y)for(int x=0;x<int(W);++x) {
            const int sx=x-p.left-right,sy=y-p.top-down;
            const uint32_t want=sx>=0 && sy>=0 && sx<int(w) && sy<int(h) ? pixel(uint32_t(sx),uint32_t(sy)):0xff000000u;
            assert(g.into[uint32_t(y)*(Row/4)+uint32_t(x)]==want);
        }
        ++looked;
    }
    // Scaled. The sizes that a Mac of this shape would offer (1.125 to 0.625 of the usual one), for the whole panel; and a 16:10 one that the system puts a little lower.
    struct Case {uint32_t w,h;FramePlace::Box told;};
    constexpr Case cases[]={{3240,2160,whole},{2520,1680,whole},{2160,1440,whole},{1800,1200,whole},{3240,2024,{0,121,2880,1799}},{2868,1792,{0,121,2880,1799}},{5760,3840,whole}};
    unsigned scaled=0;
    for(const auto &k:cases)for(unsigned n=0;n<=49;++n) {
        int right=0,down=0;
        if(n)m7::PanelShift::place(n-1,right,down);
        const auto p=FramePlace::of(k.w,k.h,2880,1920,k.told);
        assert(p.scaled && p.left==k.told.x && p.top==k.told.y && p.width==k.told.w && p.height==k.told.h && p.x(1234)==1234 && p.y(777)==777);
        const uint32_t row=(k.w*4+63)/64*64;
        uint32_t words[512];
        const uint32_t c=turnip::frameWords(words,512,From,Into,2880,1920,11520,0,right,down,{uint32_t(p.left),uint32_t(p.top),k.w,k.h,row,uint32_t(p.width),uint32_t(p.height)});
        assert(c<=512);
        // Only the edges here, for the whole panel has 5.5 million pixels: what is read and what is written belong together to half a pixel of the source.
        Blitter g;
        static std::vector<uint32_t> from(5760*3840+5760,0x11223344),into(2880*1920);
        ++scaled;
        if(n>1)continue;
        g.from.swap(from);g.into.swap(into);
        g.run(words,c);
        assert(g.filtered==1 && !g.outside);
        const auto near=[](double a,double b) {return a-b<=0.5001 && b-a<=0.5001;};
        const double fx=double(k.w)/p.width,fy=double(k.h)/p.height;
        assert(near(g.part[0],(int(g.part[4])-p.left-right)*fx) && near(g.part[2]+1,(int(g.part[6])+1-p.left-right)*fx));
        assert(near(g.part[1],(int(g.part[5])-p.top-down)*fy) && near(g.part[3]+1,(int(g.part[7])+1-p.top-down)*fy));
        for(const uint32_t at:{0u,2879u,2880u*960,2880u*1919,2880u*1920-1}) {
            const int x=int(at%2880)-p.left-right,y=int(at/2880)-p.top-down;
            assert(g.into[at]==(x>=0 && y>=0 && x<p.width && y<p.height ? 0x11223344u:0xff000000u));
        }
        g.from.swap(from);g.into.swap(into);
    }
    // On a small panel every pixel, with every distance: the nearest one of the source to half a pixel and the shift's rounding.
    for(const uint32_t w:{52u,70u,80u,90u,110u,160u})for(const uint32_t h:{40u,60u,68u,120u})for(unsigned n=0;n<=49;++n) {
        if(w==W && h==H)continue;
        int right=0,down=0;
        if(n)m7::PanelShift::place(n-1,right,down);
        const auto p=FramePlace::of(w,h,W,H,{0,0,int(W),int(H)});
        assert(p.scaled && p.width==int(W) && p.height==int(H));
        const uint32_t row=(w*4+63)/64*64;
        Blitter g;
        g.from.assign(row/4*h,0xbad0bad0);g.into.assign(Row/4*H,0xffffffff);
        for(uint32_t y=0;y<h;++y)for(uint32_t x=0;x<w;++x)g.from[y*row/4+x]=x|y<<16;
        uint32_t words[512];
        g.run(words,turnip::frameWords(words,512,From,Into,W,H,Row,0,right,down,{0,0,w,h,row,W,H}));
        for(int y=0;y<int(H);++y)for(int x=0;x<int(W);++x) {
            const uint32_t v=g.into[uint32_t(y)*(Row/4)+uint32_t(x)];
            const int px=x-right,py=y-down;
            if(px<0 || py<0 || px>=int(W) || py>=int(H)) {assert(v==0xff000000u);continue;}
            const double ex=(px+0.5)*w/W-0.5-(v&0xffff),ey=(py+0.5)*h/H-0.5-(v>>16);
            assert(ex>-1.51 && ex<1.51 && ey>-1.51 && ey<1.51);
        }
        ++scaled;
    }
    // A frame of the picture's own size that is to be smaller there is no whole one.
    {
        uint32_t words[512];
        Blitter g;
        g.from.assign(W*H,5);g.into.assign(W*H,0xffffffff);
        g.run(words,turnip::frameWords(words,512,From,Into,W,H,W*4,0,0,0,{10,5,W,H,W*4,60,50}));
        for(uint32_t i=0;i<W*H;++i)assert(g.into[i]==(i%W>=10 && i%W<70 && i/W>=5 && i/W<55 ? 5u:0xff000000u));
    }
    // Larger than the panel without a word of where: as large as it can be, with its proportions. And what is not taken at all.
    const auto fit=FramePlace::of(3000,1920,2880,1920,none),high=FramePlace::of(2880,3000,2880,1920,none);
    assert(fit.scaled && fit.left==0 && fit.width==2880 && fit.height==1843 && fit.top==38 && fit.x(3000)==2880 && fit.y(0)==38);
    assert(high.scaled && high.top==0 && high.height==1920 && high.width==1843);
    assert(FramePlace::of(2868,1792,2880,1920,corner)==at(corner) && FramePlace::of(2868,1792,2880,1920,none)==at(corner) && FramePlace::of(2868,1792,2880,1920,below)==at(below));
    for(const Case &k:{Case{5761,1920,whole},Case{2880,3841,whole},Case{0,0,whole},Case{719,480,whole},Case{720,479,whole},Case{256,256,none},Case{1000,1000,{0,0,1439,960}},Case{2880,1920*2,{0,0,2880,959}},
                       Case{~0ull>>40,1920,whole},Case{3240,2160,{0,0,1500,1000}},Case{3240,1200,{0,0,1500,1000}},Case{2000,2160,{0,0,1500,1000}}})
        assert(!FramePlace::of(k.w,k.h,2880,1920,k.told).width);
    assert(FramePlace::of(720,480,2880,1920,whole).scaled && !FramePlace::of(~0ull,~0ull,2880,1920,whole).width);
    printf("PASS %u scaled\n",scaled);
    printf("PASS %u distances word for word as before, %u placements pixel by pixel\n",same,looked);
}

// SPDX-License-Identifier: MIT
// Private display-to-worker mailbox. Only the gated display code accesses
// scanout buffers. Never put pixels or kernel pointers in the registry.
#pragma once
#include <stdint.h>

namespace m7 {
constexpr unsigned tileSide=64, tileCount=tileSide*tileSide;
// Only the worker sleeps. A static early boot image must never arm the GPU.
// Count completed main swaps, independently of the throttled IORegistry stats.
struct DesktopProgress {
    unsigned seconds=0, frames=0, updates=0;
    bool sample(unsigned current) {
        ++seconds;
        if (seconds>15 && current>frames) ++updates;
        frames=current;
        return seconds<=75 && frames>=12 && updates>=2;
    }
};
struct CursorLayer {
    enum State : unsigned { Closed, Wanted, Capturing, Ready, Rendered, Presenting, Used, Stale, Cached };
    unsigned state=Closed;
    unsigned bg[tileCount], fg[tileCount], image[tileCount];
    unsigned width=0, height=0, stride=0, rows=0, cropX=0, cropY=0;
    unsigned rejected=0;
    int32_t left=0, top=0;
    // WindowServer sends layer-1 swaps and separate signed pointer moves.
    // Only the workloop changes scanout. Coalesce pending moves, including
    // visibility, in one atomic word. Keep all positions out of the log.
    unsigned advertised=0, swaps=0, clears=0, maps=0, failures=0, motions=0;
    unsigned captures=0, shown=0, cpu=0, warmup=0, frames=0;
    uint64_t pending=0;
    int32_t hotX=0,hotY=0,originX=0,originY=0;
    static unsigned read(const unsigned &v) {return __atomic_load_n(&v,__ATOMIC_ACQUIRE);}
    static void count(unsigned &v) {__atomic_fetch_add(&v,1u,__ATOMIC_RELAXED);}
    void recordSwap(bool image,bool mapped) {
        count(swaps);
        if (!image) count(clears);
        else if (mapped) count(maps);
        else count(failures);
    }
    // rc26. SINCE: when the oldest move not taken yet came, TAKEN: of those that
    // the scanout has. ASLEEP: nobody looks before the next refresh, so whoever
    // moves the pointer wakes the display's thread. GAPS: between two moves, up
    // to 2, 6, 12, 20 and 50 ms; longer is a hand at rest.
    unsigned since=0,taken=0,asleep=0,last=0,gaps[5]{};
    // Says whether to wake the display's thread.
    bool motion(uint64_t x,uint64_t y,bool visible,unsigned at=0) {
        count(motions);
        if (at) {
            static constexpr unsigned most[]={2000,6000,12000,20000,50000};
            const unsigned gap=at-last;
            for (unsigned i=0;last && i<5;i++) if (gap<=most[i]) {count(gaps[i]);break;}
            last=at;
            if (!__atomic_load_n(&pending,__ATOMIC_ACQUIRE)) __atomic_store_n(&since,at,__ATOMIC_RELEASE);
        }
        uint64_t v=(1ull<<33)|(uint64_t(visible)<<32)|((y&65535)<<16)|(x&65535);
        __atomic_store_n(&pending,v,__ATOMIC_SEQ_CST);
        return __atomic_exchange_n(&asleep,0u,__ATOMIC_SEQ_CST);
    }
    static int32_t add(int32_t a,int32_t b) {
        int64_t v=int64_t(a)+b;
        return v<INT32_MIN ? INT32_MIN:v>INT32_MAX ? INT32_MAX:int32_t(v);
    }
    // Match the X1E GOP convention. The layer origin includes the
    // hotspot offset. A move may arrive before the first image.
    template<class Scan> bool applyMotion(Scan &s) {
        uint64_t v=__atomic_exchange_n(&pending,0,__ATOMIC_ACQ_REL);
        if (!v) return false;
        if (!taken) taken=read(since);
        hotX=int16_t(v);hotY=int16_t(v>>16);
        s.moveCursor(add(hotX,originX),add(hotY,originY),bool((v>>32)&1));
        return true;
    }
    void place(int32_t &x,int32_t &y) {
        originX=x;originY=y;
        x=add(hotX,originX);y=add(hotY,originY);
    }
    unsigned get() const {return __atomic_load_n(&state,__ATOMIC_ACQUIRE);}
    void publish(unsigned next) {__atomic_store_n(&state,next,__ATOMIC_RELEASE);}
    bool take(unsigned prev,unsigned next) {
        return __atomic_compare_exchange_n(&state,&prev,next,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
    }
    // Desktop BGRA and pointer BGRA are both little endian. Treat both
    // buffers as linear RGBA8 with the same channel order throughout.
    static unsigned over(unsigned src,unsigned dst) {
        unsigned v=0xff000000, scale=255-(src>>24);
        for (unsigned b=0;b<24;b+=8) {
            unsigned c=((src>>b)&255)+(((dst>>b)&255)*scale+127)/255;
            v|=(c<255 ? c:255)<<b;
        }
        return v;
    }
    enum Reject : unsigned { Unavailable=1, Empty=2, TooLarge=4, Hidden=8, NoImage=16,
                             Rotated=32, Outside=64, BadGeometry=128 };
    struct Bounds { unsigned x,y,w,h; };
    // A large IOSurface may have transparent padding on *all* sides.
    // Use only the visible intersection. Keep coordinates signed until
    // clipping is complete, including negative pointer hot spots.
    template<class Scan> static unsigned bounds(const Scan &s,Bounds &b) {
        if (!s.ready || !s.desktop || !s.output) return Unavailable;
        if (!s.cursor || !s.cw || !s.ch) return NoImage;
        if (!s.cursorVisible) return Hidden;
        if (s.turns) return Rotated;
        if (s.cw>256 || s.ch>256 || s.row/4<s.width) return BadGeometry;
        if (int64_t(s.x)>=s.width || int64_t(s.y)>=s.height ||
            int64_t(s.x)+s.cw<=0 || int64_t(s.y)+s.ch<=0) return Outside;
        unsigned x0=s.cw,y0=s.ch,x1=0,y1=0;
        for (unsigned j=0;j<s.ch;j++) {
            auto y=int64_t(s.y)+j;
            if (y<0 || y>=s.height) continue;
            for (unsigned i=0;i<s.cw;i++) {
                auto x=int64_t(s.x)+i;
                if (x<0 || x>=s.width || !s.cursor[(j*s.cw+i)*4+3]) continue;
                if (i<x0) x0=i;
                if (j<y0) y0=j;
                if (i>=x1) x1=i+1;
                y1=j+1;
            }
        }
        if (!x1) return Empty;
        b={x0,y0,x1-x0,y1-y0};
        return b.w<=tileSide && b.h<=tileSide ? 0u:TooLarge;
    }
    template<class Scan> void capture(const Scan &s) {
        if (!take(Wanted,Capturing)) return;
        left=s.x;top=s.y;stride=s.cw;rows=s.ch;
        Bounds b{};
        if (unsigned reason=bounds(s,b)) {
            __atomic_fetch_or(&rejected,reason,__ATOMIC_RELAXED);
            take(Capturing,Wanted);return;
        }
        width=b.w;height=b.h;cropX=b.x;cropY=b.y;
        unsigned x=unsigned(int64_t(left)+cropX), y=unsigned(int64_t(top)+cropY);
        for (unsigned j=0;j<tileSide;j++) for (unsigned i=0;i<tileSide;i++) {
            unsigned k=j*tileSide+i;
            bg[k]=0xff000000;fg[k]=0;
            if (i>=width || j>=height) continue;
            __builtin_memcpy(&bg[k],s.desktop+((y+j)*s.width+x+i)*4,4);
            bg[k]|=0xff000000;
            __builtin_memcpy(&fg[k],s.cursor+((cropY+j)*stride+cropX+i)*4,4);
        }
        count(captures);
        take(Capturing,Ready);
    }
    // First presentation requires the original position. After a successful
    // shutdown a move can reuse this tile only with identical layer pixels.
    template<class Scan> bool present(const Scan &s) {
        unsigned from=get();
        if ((from!=Rendered && from!=Cached) || !take(from,Presenting)) return false;
        int32_t px=s.x,py=s.y;
        Bounds b{};
        bool same=(from==Cached || (px==left && py==top)) && s.cw==stride && s.ch==rows &&
            !bounds(s,b) && b.x==cropX && b.y==cropY && b.w==width && b.h==height;
        unsigned x=unsigned(int64_t(px)+cropX), y=unsigned(int64_t(py)+cropY);
        for (unsigned j=0;same && j<height;j++) {
            auto *row=s.desktop+((y+j)*s.width+x)*4;
            if (__builtin_memcmp(s.cursor+((cropY+j)*stride+cropX)*4,fg+j*tileSide,width*4)) same=false;
            for (unsigned i=0;same && i<width;i++) {
                unsigned pixel;
                __builtin_memcpy(&pixel,row+i*4,4);
                same=(pixel|0xff000000)==bg[j*tileSide+i];
            }
        }
        same=same && px==s.x && py==s.y && s.cursorVisible && !s.turns &&
             !__atomic_load_n(&pending,__ATOMIC_ACQUIRE);
        if (same) for (unsigned j=0;j<height;j++)
            __builtin_memcpy(s.output+(y+j)*s.row+x*4,image+j*tileSide,width*4);
        if (same && from==Rendered) count(shown);
        take(Presenting,from==Cached ? Cached:(same ? Used:Stale));
        return same;
    }
};
} // namespace m7

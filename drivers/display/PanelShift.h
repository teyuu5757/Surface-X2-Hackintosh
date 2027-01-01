// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-1.0.20. The whole picture a little to the side from time to time, so that the edges of what always stands in one place (the menu bar, the Dock, a
// window's frame) do not wear the same pixels of the OLED all the time.
//
// No register of the display engine is written for it. Each frame of the desktop is copied by the GPU to one of the two pictures that the panel is fed
// from (drivers/gpu/turnip/RingChecks.h, frameWords), and there it is put up to three pixels beside its place; what is uncovered is black, and as much is
// cut off on the other side. So a step comes with a frame, between two refreshes. The pointer, which is a plane of its own, is placed with the same
// distance, in the flush of the same frame (SurfaceScanout.h, carry()).
//
// A picture that is copied by the CPU is not shifted, nor is the external display. Touch is not told: a finger is a hundred times as wide. While no frame
// comes at all nothing moves; the clock in the menu bar makes one each minute.
//
// Where it is depends on the time alone, so nothing has to be kept over a start. 49 places, each for three minutes, one pixel from each to the next: two and
// a half hours for a round, in which each pixel of an edge is spread evenly over seven.
#pragma once
#include <stdint.h>

namespace m7 {
struct PanelShift {
    static constexpr int reach=3, side=2*reach+1;
    static constexpr unsigned places=side*side, seconds=180;
    unsigned on=0;                                      // debug.surface_shift, 0 at every start
    int8_t x[3]{}, y[3]{};                              // of the pictures 1 and 2; 0 is the firmware's, which never is
    unsigned posted=0;                                  // the picture that the panel has, or is getting with the flush under way
    static_assert(side==7,"the way below is made for seven");
    // A round through all places: five rows to and fro in the columns 1 to 6, the last two rows together in a zigzag, and back along column 0. One step of
    // it goes across a corner, for no round over an odd number of places is without one.
    static void place(unsigned n,int &right,int &down) {
        int c,r;
        n%=places;
        if (n<30) {r=int(n/6);c=r&1 ? 6-int(n%6):1+int(n%6);}
        else if (n<42) {const int k=int(n-30);c=6-k/2;r=((k+1)>>1&1) ? 6:5;}
        else {c=0;r=6-int(n-42);}
        right=c-reach;down=r-reach;
    }
    void take(unsigned picture,uint64_t now) {
        int right=0,down=0;
        if (__atomic_load_n(&on,__ATOMIC_RELAXED)) place(unsigned(now/seconds%places),right,down);
        if (picture && picture<3) {x[picture]=int8_t(right);y[picture]=int8_t(down);}
    }
    int right() const {return x[posted<3 ? posted:0];}
    int down() const {return y[posted<3 ? posted:0];}
    // PIXELS as they are on the panel, ROW bytes for each line of WIDTH: back to where they belong. What was cut off is not known any more; a frame brings it.
    static void undo(uint8_t *pixels,uint32_t width,uint32_t height,uint32_t row,int right,int down) {
        if (!pixels || (!right && !down)) return;
        const uint32_t w=width-uint32_t(right<0 ? -right:right),h=height-uint32_t(down<0 ? -down:down);
        for (uint32_t i=0;i<h;i++) {
            const uint32_t k=down>0 ? i:h-1-i;          // from the side that the lines go to
            __builtin_memmove(pixels+(k+uint32_t(down<0 ? -down:0))*row+(right<0 ? -right:0)*4,
                pixels+(k+uint32_t(down>0 ? down:0))*row+(right>0 ? right:0)*4,w*4);
        }
    }
};
} // namespace m7

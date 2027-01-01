// SPDX-License-Identifier: MIT
// rc22. The GPU's frequency by its load, held down by its temperature.
//
// Until rc20 the GPU ran at 310 MHz and in rc21 at 572 MHz, whatever it had to
// do. Specifications read, nothing copied: Linux msm_gpu_devfreq.c (a window
// of 50 ms, up above half busy) and Snapintosh 940eeb9 compat/gpu-dvfs.h
// (MIT), whose rule for a desktop is kept: the GPU time of a frame sets the
// frame rate, so the highest row is held for a while after real work and not
// left between two frames of a drag.
//
// Temperature: the sensors of the GPU. mahua.dtsi, which is this chip (X2E80),
// has them on the sixth controller, sensors 1 to 14, throttles at 90 C and
// shuts down at 115 C (platform/Tsens.h). Without a reading that can be trusted
// the GPU stays at the row that rc21 ran on the Surface.
#pragma once
#include "../../platform/Tsens.h"

namespace m7 {
struct Heat : surface6::Tsens {
    static constexpr unsigned block=5, first=1, last=14, tm=tmOf(block), srot=srotOf(block);
};
struct Governor {
    static constexpr unsigned rows=9, safe=3;       // of Votes::points: 310 410 572 760 820 915 1070 1185 1350 MHz
    // rc23: the highest row that is used without the adaptive clock. On the Surface rc22 hung at 915 MHz in
    // the middle of WindowServer's commands, after 33 seconds there; rc21 had run
    // 1499 submissions at 572 MHz. Linux's table for this chip gives each row
    // from 572 MHz up a setting of the adaptive clock (qcom,opp-acd-level). Since
    // 27.3-0.0.3 it is sent, and GpuLadder.h opens the rows above one by one.
    static constexpr unsigned trusted=3;
    // The GPU's work until now: what has ended, and what it has been at SINCE.
    static unsigned worked(unsigned ended,unsigned since,unsigned now) {
        const unsigned more=since && int(now-since)>0 ? now-since:0;
        return ended+more;
    }
    static constexpr unsigned window=50000;
    // The performance mode (platform/Shared.h, debug.surface_mode). Balanced is the rule as it has been since 27.3-1.0.12. The saver has the same rule and
    // 572 MHz as its top (most(), below). Performance has the top of balanced; it is there sooner, also for the desktop's own work, and stays longer, so that
    // work which comes in bursts finds it. What the temperature allows counts in all three, and a still desktop rests at the lowest row.
    // SHARE: percent of a window that hold the highest row; SOON: microseconds of work in a window that is not over, which is enough to go up; HOLD: for how
    // long after that.
    enum Mode : unsigned {Balanced,Saver,Performance,Modes};
    struct Pace {unsigned share,soon,hold;};
    static constexpr Pace paces[Modes]={{15,5000,1500000},{15,5000,1500000},{5,1500,5000000}};
    static constexpr unsigned saving=3;             // 572 MHz
    static unsigned most(unsigned mode) {return mode==Saver ? unsigned(saving):unsigned(rows);}
    unsigned mode=Balanced;
    // What held the row before says nothing of the new mode: the next window decides.
    void set(unsigned to) {
        if (to>=Modes) to=Balanced;
        if (to!=mode) {mode=to;held=false;}
    }
    // 27.3-0.10.18. After a pause the first pictures were drawn at the lowest row until a window was over, and at 310 MHz one takes longer than the panel
    // has for it. So work of SOON microseconds within a window that is not over yet is enough. Less is what a blinking cursor or a clock takes.
    bool roused(unsigned worked,unsigned most) const { return !held && worked>=paces[mode].soon && level<(cap<most ? cap:most); }
    // 27.3-1.0.12. A program's job after a rest found the lowest row, and a short one was over before the work above was enough: one of 0.5 or 2 ms took 5
    // times as long as at full clock, one of 8 ms 2 to 2.5 times (measured on 27.3-1.0.10). So such a job lifts the clock as it is handed in
    // (SurfaceTurnip.cpp, handed), and a window begins. At its end the work decides as ever: after a single short job the row falls again, 50 ms later, as
    // in Guoguang's driver. Before, one of 2 ms every 300 ms was enough to hold the highest row for good, by the rule for what takes 5 ms at the lowest.
    // Jobs of the desktop's own do not lift: a clock in the menu bar or a blinking cursor is no reason.
    bool lifts(unsigned most) const { return !held && level<(cap<most ? cap:most); }
    // Up to and with this temperature a row is allowed, in tenths of a degree.
    // All but the lowest two below the 90 C at which Linux begins to throttle the
    // GPU, the second at Snapintosh's 95 C.
    static constexpr int limits[rows+1]={0,10000,950,900,850,800,750,720,690,660};
    static constexpr int back=30;                   // cooler by this much before a row comes back
    unsigned level=safe, cap=safe, until=0;
    bool held=false;
    unsigned allowed(int heat) const {
        if (heat==Heat::none) return safe;
        unsigned n=1;
        while (n<rows && heat<=limits[n+1]) ++n;
        return n;
    }
    // What the row should be after a window of WALL microseconds of which the
    // GPU worked BUSY. NOW is any clock in microseconds.
    unsigned next(unsigned busy,unsigned wall,unsigned now,int heat,unsigned most,const unsigned *khz,bool rouse=false,bool lift=false) {
        const unsigned hot=allowed(heat);
        if (hot<cap || heat==Heat::none) cap=hot;
        else if (allowed(heat+back)>cap) cap=allowed(heat+back);
        const unsigned top=cap<most ? cap:most;
        if (!top || !wall) return level;
        const unsigned share=busy>=wall ? 100:unsigned(uint64_t(busy)*100/wall);
        // At a lift the time since the last look may be a millisecond, of which the job has a part already: that says nothing.
        if (lift) {}
        else if (share>=paces[mode].share || rouse) {held=true;until=now+paces[mode].hold;}
        else if (held && int(now-until)>=0) held=false;
        unsigned want=top;
        if (!held) {
            // The lowest row at which this load would keep the GPU at most half busy.
            const uint64_t need=uint64_t(khz[level<=most ? level:most])*share/50;
            for (want=1;want<top && khz[want]<need;) ++want;
        }
        return lift ? top:want;
    }
};
static_assert(Governor::trusted==Governor::safe && Governor::saving==Governor::safe);
static_assert(Heat::tm==0x0c231000 && Heat::srot==0x0c227000);
} // namespace m7

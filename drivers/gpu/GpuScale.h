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
// The desktop's own work, as debug.surface_gpu_desk has it: 0 at every start, and then none of this counts. By the rule below a window that is dragged, or a
// film, holds the highest row nearly all the time, although each picture would be done soon enough at less. Here the row follows what the pictures need: the
// lowest at which the longest job takes so many microseconds at the most (the number that was written) and the GPU is busy for half of the time at the most.
// Both are counted in cycles, which are the same at every row, so the answer does not depend on the row it was measured at.
// It holds its row as long as the rule below holds the highest, and for the same kind of work, and a job after a rest is helped as there. It counts only
// while no program has had a job for that long. With a program's job everything is as without it.
struct Desk {
    static constexpr unsigned share=50, slack=10, mean=200000, crowded=75;
    // Of a window: how long a job may take, or 0: the rule below; and the cycles of the longest, in thousandths (microseconds times kHz).
    struct Seen {unsigned aim;uint64_t longest;};
    unsigned need[2]={}, from=0, until=0;           // MHz, of this stretch and of the one before, each as long as a row is held: so it is not forgotten sooner
    // How busy it is, is the mean of MEAN microseconds: a window of 50 ms has sometimes one picture more than it should, and by the fullest window alone the lit lock
    // screen (2.9 ms for each of 100 pictures a second) kept 1350 MHz (measured, 27.3-1.1.3). One that is CROWDED, in percent at the row that is set, counts by itself.
    uint64_t sum=0;
    unsigned gone=0;
    bool known=false;
    // BUSY of WALL microseconds at KHZ. LOWEST: of the table. WORTH: percent of a window at the lowest row, and HOLD: microseconds, as the rule below has them.
    void note(const Seen &seen,unsigned busy,unsigned wall,unsigned khz,unsigned lowest,unsigned worth,unsigned hold,bool rouse,unsigned now) {
        const uint64_t cycles=uint64_t(busy<wall ? busy:wall)*khz;
        bool first=false;
        if (rouse || cycles*100>=uint64_t(wall)*lowest*worth) {
            if (!known) {known=first=true;from=now;need[0]=need[1]=0;sum=gone=0;}
            until=now+hold;
        } else if (known && int(now-until)>=0) known=false;
        if (!known) return;
        if (now-from>=hold) {need[1]=now-from>=2*hold ? 0:need[0];need[0]=0;from=now;}
        sum+=cycles;gone+=wall;
        uint64_t b=0;
        if (first || uint64_t(busy)*100>=uint64_t(wall)*crowded) b=(cycles/wall*100/share+999)/1000;
        else if (gone>=mean) {b=(sum/gone*100/share+999)/1000;sum=gone=0;}
        const uint64_t a=(seen.longest/seen.aim+999)/1000;
        const unsigned most=unsigned(a<b ? b:a<1000000 ? a:1000000);
        if (need[0]<most) need[0]=most;
    }
    // Down only with some room, so that it does not go to and fro between two.
    unsigned row(const unsigned *khz,unsigned level,unsigned top) const {
        const uint64_t mhz=need[0]<need[1] ? need[1]:need[0];
        unsigned want=1;
        while (want<top && uint64_t(khz[want])*100<mhz*1000*(want<level ? 100+slack:100)) ++want;
        return want;
    }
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
        if (to!=mode) {mode=to;held=desk.known=false;}
    }
    // 27.3-0.10.18. After a pause the first pictures were drawn at the lowest row until a window was over, and at 310 MHz one takes longer than the panel
    // has for it. So work of SOON microseconds within a window that is not over yet is enough. Less is what a blinking cursor or a clock takes.
    bool roused(unsigned worked,unsigned most) const { return !held && worked>=paces[mode].soon && level<(cap<most ? cap:most); }
    // The same for the desktop's own work by its own rule: as above while nothing is known of it, and then only for a job that is not like the ones before,
    // which has RUN for that long already. Small ones, one after the other, are no reason.
    bool roused(unsigned worked,unsigned run,unsigned most) const {return roused(desk.known ? run:worked,most);}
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
    Desk desk;
    unsigned allowed(int heat) const {
        if (heat==Heat::none) return safe;
        unsigned n=1;
        while (n<rows && heat<=limits[n+1]) ++n;
        return n;
    }
    // What the row should be after a window of WALL microseconds of which the
    // GPU worked BUSY. NOW is any clock in microseconds.
    unsigned next(unsigned busy,unsigned wall,unsigned now,int heat,unsigned most,const unsigned *khz,bool rouse=false,bool lift=false,
        const Desk::Seen *seen=nullptr) {
        const unsigned hot=allowed(heat);
        if (hot<cap || heat==Heat::none) cap=hot;
        else if (allowed(heat+back)>cap) cap=allowed(heat+back);
        const unsigned top=cap<most ? cap:most;
        if (!top || !wall) return level;
        if (!seen || !seen->aim || lift) desk.known=false;
        else {
            desk.note(*seen,busy,wall,khz[level],khz[1],paces[mode].share,paces[mode].hold,rouse,now);
            if (desk.known) {held=false;return rouse ? top:desk.row(khz,level,top);}
        }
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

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
// shuts down at 115 C. The registers, the valid bit and the unit are those of
// Snapintosh's survey of the same controllers on an X2E94/96 (a16-thermal-
// survey.py). Nothing is written to a controller. Without a reading that can
// be trusted the GPU stays at the row that rc21 ran on the Surface.
#pragma once

namespace m7 {
struct Heat {
    static constexpr unsigned block=5, first=1, last=14;
    static constexpr unsigned tm=0x0c22c000+0x1000*block, srot=0x0c222000+0x1000*block;
    static constexpr unsigned version=0, control=4, status=0xa0;    // the first two of SROT, the last of TM
    static constexpr int none=-10000;
    static bool known(unsigned v) {return v!=~0u && (v>>28==2 || v>>16==0x3002);}
    // Tenths of a degree, or NONE.
    static int decode(unsigned control,unsigned sensor,unsigned word) {
        if (control==~0u || word==~0u || !(control&1) || (control&2) || !(control>>(sensor+3)&1) || !(control>>21&1) || !(word>>21&1)) return none;
        int code=int(word&0xfff);
        if (code&0x800) code-=4096;
        return code<-200 || code>1500 ? none:code;
    }
};
struct Governor {
    static constexpr unsigned rows=6, safe=3;       // of Votes::points: 310 410 572 760 820 915 MHz
    // rc23: the highest row that is used. On the Surface rc22 hung at 915 MHz in
    // the middle of WindowServer's commands, after 33 seconds there; rc21 had run
    // 1499 submissions at 572 MHz. Linux's table for this chip gives each row
    // from 572 MHz up a setting of the adaptive clock (qcom,opp-acd-level), which
    // this driver does not send. The rows above wait for that, or for a proof
    // that they were not the cause.
    static constexpr unsigned trusted=3;
    // The GPU's work until now: what has ended, and what it has been at SINCE.
    static unsigned worked(unsigned ended,unsigned since,unsigned now) {
        const unsigned more=since && int(now-since)>0 ? now-since:0;
        return ended+more;
    }
    static constexpr unsigned window=50000, hold=1500000;
    // Up to and with this temperature a row is allowed, in tenths of a degree.
    // Five steps below the 90 C at which Linux begins to throttle the GPU, the
    // last one at Snapintosh's 95 C.
    static constexpr int limits[rows+1]={0,10000,950,900,850,800,750};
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
    unsigned next(unsigned busy,unsigned wall,unsigned now,int heat,unsigned most,const unsigned *khz) {
        const unsigned hot=allowed(heat);
        if (hot<cap || heat==Heat::none) cap=hot;
        else if (allowed(heat+back)>cap) cap=allowed(heat+back);
        const unsigned top=cap<most ? cap:most;
        if (!top || !wall) return level;
        const unsigned share=busy>=wall ? 100:unsigned(uint64_t(busy)*100/wall);
        if (share>=15) {held=true;until=now+hold;}
        else if (held && int(now-until)>=0) held=false;
        unsigned want=top;
        if (!held) {
            // The lowest row at which this load would keep the GPU at most half busy.
            const uint64_t need=uint64_t(khz[level<=most ? level:most])*share/50;
            for (want=1;want<top && khz[want]<need;) ++want;
        }
        return want;
    }
};
static_assert(Governor::trusted==Governor::safe);
static_assert(Heat::tm==0x0c231000 && Heat::srot==0x0c227000);
} // namespace m7

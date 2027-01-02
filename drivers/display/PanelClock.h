// SPDX-License-Identifier: BSD-2-Clause-Patent
// rc26. The system's tick at the pace of the panel. Until rc25 a timer of its
// own ran at 60 Hz beside a panel at 59.865 Hz, and about every 7.5 s the frames
// slipped by a whole refresh. After XnuDisplay::dpuNextVBL and PeriodEstimator
// (X1EGopDisplay.cpp, X1EDisplayPacing.h, sqlsec eaa3489): the tick falls on
// the end of the visible lines, and the period told to the family is measured.
// 27.3-0.0.2: a refresh is as long as its lines, 3904 at 60 Hz and 1952 at 120.
#pragma once
namespace m7 {
struct PanelClock {
    static constexpr unsigned lineNs=4279;          // [measured, Surface] 16704288 ns for 3904 lines
    static constexpr unsigned unknown=16666667;     // ns, of a panel that does not say
    // 27.3-0.9.13. A refresh of this panel in ns, by the name of its mode: 119.730 and 59.865 Hz [measured, Surface: 8352144 or 8352145 over 4096
    // refreshes in every journal]. The system makes its pictures by this. Until 27.3-0.9.12 it was told 120 and 60, made one picture
    // too many every 3.7 s, and one of them was never seen.
    // 27.3-1.1.8: 90 has 2602 lines instead of 1952 (PanelRate.h), 89.82 Hz.
    static constexpr unsigned refresh(unsigned hz) {return hz==120 ? 8352144:hz==90 ? unsigned(8352144ull*2602/1952):hz==60 ? 2*8352144:0;}
    static constexpr unsigned span=64,most=4096;    // refreshes to measure over
    unsigned baseFrame,baseAt,period;               // period in ns, 0: not measured yet
    unsigned total,start;                           // lines of a refresh, and the first visible one
    unsigned locked,rebased;
    unsigned edge;                                  // 27.3-1.1.7. The system's next beat, in microseconds of trace.stamp; 0: nobody knows. The display's thread has both
    // Microseconds from NOW to the next beat, as long as the last one that was told is not more than four ago; or 0.
    unsigned left(unsigned now) const {
        const int beat=int(ns()/1000);
        int to=int(edge-now);
        if (!edge || to>2*beat || to<-4*beat) return 0;
        while (to<=0) to+=beat;
        return unsigned(to>beat ? to-beat:to);
    }
    unsigned expected() const {return total ? total*lineNs:unknown;}
    unsigned ns() const {return period ? period:expected();}
    // The panel's refresh got another length: what was measured is not of it.
    void restart(unsigned lines) {total=lines;period=baseAt=baseFrame=0;}
    // LINES of the panel in microseconds.
    unsigned us(unsigned lines) const {return total ? unsigned(uint64_t(lines)*ns()/total/1000):0;}
    // At AT microseconds the panel was in FRAME, at LINE.
    void observe(unsigned at,unsigned frame,unsigned line) {
        const unsigned began=at-us(line),frames=frame-baseFrame;
        if (baseAt && frames<span) return;
        if (baseAt && frames<=2*most) {
            const uint64_t got=uint64_t(began-baseAt)*1000/frames;
            // Within 2 % as upstream: a display that was off meanwhile is not a period.
            const unsigned want=expected();
            if (got>=want-want/50 && got<=want+want/50) {
                period=unsigned(got);
                if (frames<most) return;
            } else ++rebased;
        }
        baseFrame=frame;baseAt=began ? began:1;
    }
    // Microseconds from LINE to the next end of the visible lines, 0 if not
    // known. Close to one it is the one after that: this tick was for it.
    unsigned next(unsigned line,unsigned height) const {
        if (!total || line>=total || start+height>total) return 0;
        unsigned lines=(start+height+total-line)%total;
        if (lines<total/4) lines+=total;
        return us(lines)+1;
    }
};
} // namespace m7

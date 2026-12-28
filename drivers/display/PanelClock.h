// SPDX-License-Identifier: BSD-2-Clause-Patent
// rc26. The system's tick at the pace of the panel. Until rc25 a timer of its
// own ran at 60 Hz beside a panel at 59.865 Hz, and about every 7.5 s the frames
// slipped by a whole refresh. After XnuDisplay::dpuNextVBL and PeriodEstimator
// (X1EGopDisplay.cpp, X1EDisplayPacing.h, sqlsec eaa3489): the tick falls on
// the end of the visible lines, and the period told to the family is measured.
#pragma once
namespace m7 {
struct PanelClock {
    static constexpr unsigned nominal=16666667;     // ns, the mode that the driver publishes
    static constexpr unsigned span=64,most=4096;    // refreshes to measure over
    unsigned baseFrame,baseAt,period;               // period in ns, 0: not measured yet
    unsigned total,start;                           // lines of a refresh, and the first visible one
    unsigned locked,rebased;
    unsigned ns() const {return period ? period:nominal;}
    // LINES of the panel in microseconds.
    unsigned us(unsigned lines) const {return total ? unsigned(uint64_t(lines)*ns()/total/1000):0;}
    // At AT microseconds the panel was in FRAME, at LINE.
    void observe(unsigned at,unsigned frame,unsigned line) {
        const unsigned began=at-us(line),frames=frame-baseFrame;
        if (baseAt && frames<span) return;
        if (baseAt && frames<=2*most) {
            const uint64_t got=uint64_t(began-baseAt)*1000/frames;
            // Within 2 % as upstream: a display that was off meanwhile is not a period.
            if (got>=nominal-nominal/50 && got<=nominal+nominal/50) {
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

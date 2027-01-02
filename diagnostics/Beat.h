// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-1.1.10. When the journal goes to the disk. It is written through to it each time, and a line came every 1.4 seconds (27.3-1.1.4, counted in its journals), so
// that the disk, which rests deeply after a second without work, never did so for long while the first file lasted.
//
// Lines that come again and again at their own pace wait for a beat of ten seconds, which the GPU's journal keeps, too. Everything else is written at once, as
// before, and takes along what waits: whatever happens once, a fault among it. So is all of the first three minutes. What waits when the kernel stops is put behind
// its last words (SurfaceNVMe.cpp); a reset without a word loses it, and so does the end in order, for the volume is gone before a driver hears of that: ten seconds of figures
// at the most, and never an event.
#pragma once
#include <stdint.h>
#include "Thin.h"

namespace sam {
struct Beat {
    static constexpr unsigned start = 180000, every = 10000;       // milliseconds
    // Besides the lines that Thin.h knows.
    static constexpr const char *figures = " powerdata cpumoves cputime memclock cpugov ";
    unsigned last;

    // Whether all these lines may wait. What is not a whole line of ours may not.
    static bool calm(const char *text, unsigned n)
    {
        static constexpr char head[] = "Surface M61 ";
        constexpr unsigned begin = sizeof(head) - 1;
        for (unsigned at = 0, end; at < n; at = end) {
            for (end = at; end < n && text[end++] != '\n';) {}
            unsigned i = 0;
            while (i < begin && at + i < end && text[at + i] == head[i]) ++i;
            unsigned stop = at + begin;
            while (stop < end && text[stop] != ' ' && text[stop] != '\n') ++stop;
            if (i < begin || stop == at + begin || (!Thin::word(Thin::fixed, text + at + begin, stop - at - begin) && !Thin::word(figures, text + at + begin, stop - at - begin))) return false;
        }
        return true;
    }
    // At a look, with something to write. CALM: all of it may wait.
    bool due(unsigned now, bool calm)
    {
        const unsigned beat = now / every;
        if (now >= start && calm && beat == last) return false;
        last = beat;
        return true;
    }
    // For who has a journal of his own: in the first half second of a beat.
    static constexpr bool together(unsigned now) { return now % every < 500; }
};
} // namespace sam

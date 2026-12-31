// SPDX-License-Identifier: BSD-2-Clause-Patent
// What is ours of the touches, and what is macOS's: one finger that slides up or down along the right edge of the picture sets the
// brightness. Everything else goes to the system, however many fingers.
//
// Until 27.3-0.3 a finger that came down there was ours at once, and so was one in the upper left corner, where a long hold turned the
// picture. Neither ever reached macOS: the Apple menu did not open, and nothing within 35 points of the right edge could be tapped or
// dragged. The hold is gone (the picture turns by itself), and at the edge the finger is only watched until it is clear what it does. If it
// does not slide, the system hears of it from the moment and the place at which it came down.
#pragma once
#include <stdint.h>

namespace surface6 {
struct Gestures {
    // Late: the system's as well, but it has to hear first where the finger came down.
    enum Owner { System, Late, Kept, Bright };
    // On 0 to 32767 both ways; one point of the desktop is 22.8 across and 34.1 down.
    static constexpr unsigned edge = 31967, top = 3277, bottom = 29490;     // 35 points wide, without the upper and the lower tenth
    static constexpr unsigned slide = 1638;                                 // 48 points up or down
    static constexpr unsigned still = 273, stillDown = 410;                 // 12 points
    static constexpr unsigned patience = 250000;                            // us, for a finger that rests

    enum State { Free, Watched, Sliding, Passed } state = Free;
    unsigned turns = 0;             // how the picture stands, in quarter turns clockwise, since the panel was last untouched
    unsigned x0 = 0, y0 = 0, across = 0, down = 0, previous = 0;
    uint64_t since = 0;

    // A place on the panel to the one in the picture. Only for the gesture: the system converts the touches that it gets itself, and wants
    // them in the panel's own directions (measured by lenzhang/UniXNU-xiaomipad8pro, docs/drivers/touch.md, 18.7).
    static void place(unsigned turns, unsigned &x, unsigned &y)
    {
        const unsigned a = x, b = y;
        if (turns == 1) { x = 32767 - b; y = a; }
        if (turns == 2) { x = 32767 - a; y = 32767 - b; }
        if (turns == 3) { x = b; y = 32767 - a; }
    }
    // SHOWN: how the picture stands now. It counts from the first finger on. PCT: the brightness, with Bright.
    Owner take(unsigned count, unsigned x, unsigned y, uint64_t us, unsigned &pct, unsigned shown = 0)
    {
        pct = 0;
        if (state == Free) turns = shown & 3;
        place(turns, x, y);
        if (!count) {
            const State was = state;
            state = Free;
            return was == Watched ? Late : was == Sliding ? Kept : System;
        }
        if (state == Free) {
            if (count > 1 || x < edge || y < top || y > bottom) { state = Passed; return System; }
            state = Watched;
            x0 = x; y0 = y; since = us; across = down = previous = 0;
            return Kept;
        }
        if (state == Passed) return System;
        if (state == Watched) {
            across = x > x0 ? x - x0 : x0 - x;
            down = y > y0 ? y - y0 : y0 - y;
            // A second finger, or a way that is more across than along the edge: a scroll, a window, whatever comes in from the side.
            if (count > 1 || (across >= still && across * 3 > down * 2)) { state = Passed; return Late; }
            if (down < slide) return Kept;
            state = Sliding;
        }
        const unsigned next = 15 + ((32767 - y) * 75 + 16383) / 32767;
        if (next == previous) return Kept;
        pct = previous = next;
        return Bright;
    }
    bool rests(uint64_t us) const { return us - since >= patience && across < still && down < stillDown; }
    // After every look at the panel, for it may say nothing while a finger rests: true, once, when the system is to hear of it.
    bool due(uint64_t us)
    {
        if (state != Watched || !rests(us)) return false;
        state = Passed;
        return true;
    }
};
} // namespace surface6

// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// What is ours of the touches, and what is macOS's: one finger that slides up or down along the right edge of the picture sets the
// brightness, and since 27.3-0.9.15 one that comes in over the lower edge brings the Dock. Everything else goes to the system, however many
// fingers.
//
// Until 27.3-0.3 a finger that came down there was ours at once, and so was one in the upper left corner, where a long hold turned the
// picture. Neither ever reached macOS: the Apple menu did not open, and nothing within 35 points of the right edge could be tapped or
// dragged. The hold is gone (the picture turns by itself), and at the edge the finger is only watched until it is clear what it does. If it
// does not slide, the system hears of it from the moment and the place at which it came down.
//
// The Dock, when it hides, comes by a swipe that macOS 27 knows itself (DockSystemGesture.show). [measured, Surface, 27.3-0.9.14 with fingers
// made by the driver, the same result each time] It takes only a finger that comes down 4 to 25 points above the lower edge, is not faster than
// about 1300 points a second at first, and is up again within half a second. A real finger comes in over the frame faster, or slower, or is first
// seen higher up, and nothing happened. So here it is only found out that a finger comes from there, and the system gets a swipe that it takes: Rise.
#pragma once
#include <stdint.h>

namespace surface6 {
struct Gestures {
    // Late: the system's as well, but it has to hear first where the finger came down.
    // Dock: ours, and the system gets a Rise instead.
    enum Owner { System, Late, Kept, Bright, Dock };
    // On 0 to 32767 both ways; one point of the desktop is 22.8 across and 34.1 down.
    static constexpr unsigned edge = 31967, top = 3277, bottom = 29490;     // 35 points wide, without the upper and the lower tenth
    static constexpr unsigned slide = 1638;                                 // 48 points up or down
    static constexpr unsigned still = 273, stillDown = 410;                 // 12 points
    static constexpr unsigned patience = 250000;                            // us, for a finger that rests

    // The lower edge, in points. A finger that comes down in the lowest 26 (5 mm) and goes up is meant for the Dock, however slowly. Up to 48 it is
    // if it was below the edge one report earlier, going by its way since: a quick one is seen late.
    static constexpr unsigned low = 26, lowQuick = 48, up = 12;
    static constexpr unsigned patienceQuick = 25000;                        // us, for the next report of a quick one
    static constexpr unsigned point(unsigned turns) { return turns & 1 ? 23 : 34; }     // the picture's height is 960 points, or 1440 on end

    enum State { Free, Watched, Sliding, Passed, Low, Risen } state = Free;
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
    static void back(unsigned turns, unsigned &x, unsigned &y) { place((4 - turns) & 3, x, y); }
    // SHOWN: how the picture stands now. It counts from the first finger on. PCT: the brightness, with Bright.
    Owner take(unsigned count, unsigned x, unsigned y, uint64_t us, unsigned &pct, unsigned shown = 0)
    {
        pct = 0;
        if (state == Free) turns = shown & 3;
        place(turns, x, y);
        if (!count) {
            const State was = state;
            state = Free;
            return was == Watched || was == Low ? Late : was == Sliding || was == Risen ? Kept : System;
        }
        if (state == Free) {
            const bool lowest = y > 32767 - lowQuick * point(turns);
            if (count > 1 || (!lowest && (x < edge || y < top || y > bottom))) { state = Passed; return System; }
            state = lowest ? Low : Watched;
            x0 = x; y0 = y; since = us; across = down = previous = 0;
            return Kept;
        }
        if (state == Passed) return System;
        if (state == Risen) return Kept;
        if (state == Low) {
            const unsigned p = point(turns), side = turns & 1 ? 34 : 23, from = (32767 - y0) / p, rose = y < y0 ? (y0 - y) / p : 0;
            const unsigned aside = (x > x0 ? x - x0 : x0 - x) / side, sank = y > y0 ? (y - y0) / p : 0;
            if (count == 1 && aside <= rose && (from <= low ? rose >= up : rose * 3 >= from * 2)) { state = Risen; return Dock; }
            if (count == 1 && from <= low && aside < up && sank < up) return Kept;
            state = Passed;
            return Late;
        }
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
        if (state == Low ? us - since < ((32767 - y0) / point(turns) <= low ? patience : patienceQuick) : state != Watched || !rests(us)) return false;
        state = Passed;
        return true;
    }
};

// A swipe that the system takes for the Dock's: from 14 to 62 points above the lower edge in 8 steps of 7 ms or more, straight up, and gone. It does
// not wait for the real finger, for the Dock comes only when the swipe is over. [measured, as above: 13 of 13, from one corner to the other]
struct Rise {
    static constexpr unsigned steps = 8, from = 14, step = 6, every = 7000;
    unsigned left = 0, number = 0, x = 0, turns = 0;
    uint64_t at = 0;
    // WHO: the finger's number. ACROSS: where it came down, in a picture that is TURNED.
    void begin(unsigned who, unsigned across, unsigned turned, uint64_t us) { left = steps + 2; number = who; x = across; turns = turned; at = us; }
    // True: the system is to hear of COUNT fingers, one or none, at this place of the panel.
    bool next(uint64_t us, unsigned &count, unsigned &px, unsigned &py)
    {
        if (!left || us < at) return false;
        --left;
        at = us + every;
        count = left != 0;
        px = x;
        py = 32767 - Gestures::point(turns) * (from + step * (left ? steps + 1 - left : steps));
        Gestures::back(turns, px, py);
        return true;
    }
};
} // namespace surface6

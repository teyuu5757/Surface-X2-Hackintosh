// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>

namespace surface6 {
// A swipe along the right edge of the picture remains available if the system
// slider is absent. Do not capture drags that started elsewhere or corner taps.
struct EdgeSlider {
    bool active = false, edge = false, dragging = false;
    unsigned start = 0, previous = 0;
    bool feed(bool down, unsigned x, unsigned y, unsigned &pct)
    {
        pct = 0;
        if (!down) {
            bool consumed = edge;
            active = edge = dragging = false;
            previous = 0;
            return consumed;
        }
        if (!active) {
            active = true;
            edge = x >= 31967 && y >= 3277 && y <= 29490;
            start = y;
        }
        if (!edge) return false;
        if (!dragging && (y > start ? y-start : start-y) < 1638) return true;
        dragging = true;
        unsigned next = 15 + ((32767-y)*75+16383)/32767;
        if (next != previous) pct = previous = next;
        return true;
    }
};

// One finger held in the upper left corner for three to eight seconds and then lifted turns the picture by a quarter. Idle HID devices may only
// send the first contact and the lift.
struct CornerHold {
    bool active = false, corner = false;
    uint64_t start = 0;
    enum Event { Ignore, Pointer, Turn };
    Event gesture(bool down, unsigned x, unsigned y, uint64_t us)
    {
        if (down && !active) {
            corner = x <= 800 && y <= 800;
            start = us;
        }
        active = down;
        if (!corner) return Pointer;
        if (down && (x > 1050 || y > 1050)) { corner = false; return Pointer; }
        if (!down) {
            corner = false;
            if (us - start >= 3000000 && us - start <= 8000000) return Turn;
        }
        return Ignore;
    }
};

// 27.3-0.0.8. What is ours of the touches, and what is macOS's. One finger from
// the right edge sets the brightness, and one held in the corner turns the
// picture; each keeps its finger until the panel is untouched, whatever other
// fingers come. Everything else goes to the system, however many fingers.
struct Gestures {
    EdgeSlider slider{};
    CornerHold hold{};
    unsigned turns = 0;         // how the picture stands, in quarter turns clockwise, since the panel was last untouched
    bool several = false;       // more than one finger since the panel was last untouched
    enum Owner { System, Kept, Bright, Turn };
    // A place on the panel to the one in the picture. Only for the two gestures: the system converts the touches that it gets itself, and wants
    // them in the panel's own directions (measured by lenzhang/UniXNU-xiaomipad8pro, docs/drivers/touch.md, 18.7).
    static void place(unsigned turns, unsigned &x, unsigned &y)
    {
        const unsigned a = x, b = y;
        if (turns == 1) { x = 32767 - b; y = a; }
        if (turns == 2) { x = 32767 - a; y = 32767 - b; }
        if (turns == 3) { x = b; y = 32767 - a; }
    }
    // SHOWN: how the picture stands now. It counts from the first finger on.
    Owner take(unsigned count, unsigned x, unsigned y, uint64_t us, unsigned &pct, unsigned shown = 0)
    {
        pct = 0;
        if (!several && !slider.active && !hold.active) turns = shown & 3;
        place(turns, x, y);
        if (count > 1 && !slider.edge && !hold.corner) several = true;
        if (several && count) return System;
        several = false;
        if (slider.feed(count != 0, x, y, pct)) return pct ? Bright : Kept;
        const auto what = hold.gesture(count != 0, x, y, us);
        return what == CornerHold::Pointer ? System : what == CornerHold::Turn ? Turn : Kept;
    }
};
} // namespace surface6

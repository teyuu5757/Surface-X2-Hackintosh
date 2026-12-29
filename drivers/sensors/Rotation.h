// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>

namespace surface6 {
// A physical right-edge swipe remains available if the system slider is
// absent. Do not capture drags that started elsewhere or corner taps.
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

// The physical panel stays 2880 x 1920. Quarter turns fit the complete
// landscape desktop into the middle 1280 columns with black margins.
struct Rotation {
    static bool inverse(unsigned turns, unsigned &x, unsigned &y)
    {
        unsigned a = x, b = y;
        if (turns & 1) {
            if (a < 7282 || a > 25485) return false;
            a = ((a - 7282) * 32767 + 9101) / 18203;
            x = turns == 1 ? b : 32767 - b;
            y = turns == 1 ? 32767 - a : a;
        } else if (turns == 2) { x = 32767 - a; y = 32767 - b; }
        return true;
    }

    // Small physical corner reserved for a deliberate hold then release.
    // Idle HID devices may only send the initial contact and final lift.
    unsigned turn = 0;
    bool active = false, corner = false;
    uint64_t start = 0;
    enum Event { Ignore, Pointer, Rotate };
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
            if (us - start >= 3000000 && us - start <= 8000000) {
                turn = (turn + 1) & 3;
                return Rotate;
            }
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
    Rotation rotate{};
    bool several = false;       // more than one finger since the panel was last untouched
    enum Owner { System, Kept, Bright, Turn };
    Owner take(unsigned count, unsigned x, unsigned y, uint64_t us, unsigned &pct)
    {
        pct = 0;
        if (count > 1 && !slider.edge && !rotate.corner) several = true;
        if (several && count) return System;
        several = false;
        if (slider.feed(count != 0, x, y, pct)) return pct ? Bright : Kept;
        const auto what = rotate.gesture(count != 0, x, y, us);
        return what == Rotation::Pointer ? System : what == Rotation::Rotate ? Turn : Kept;
    }
};
} // namespace surface6

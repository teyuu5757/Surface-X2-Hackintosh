// SPDX-License-Identifier: MIT
// Which edge of the panel is up, from the accelerometer. The sensor part gives its readings in the machine's own directions, X to the right, Y to the
// top and Z out of the glass towards whoever looks at it, and at rest the part that points up is positive (qualcomm/sensinghub, sns_accel.proto).
// That these directions are those of the panel in landscape is inferred from Microsoft's settings of the chip [not measured yet].
//
// A reading counts when it is about as long as gravity: not while the machine is shaken or falls. Lying flat, or nearly, no edge is up, and what was
// there before stays. The leading direction has to lead clearly, so that nothing flutters around the diagonal, and has to do so for a while. The
// limits are those of yzddmr6/onepluspad-2pro-macos (7e6ee045, SensorsOrient.h, SensorsPolicy.h), which are in daily use there.
#pragma once
#include <stdint.h>

namespace surface8 {
struct Posture {
    enum Edge : int { None = -1, Top, Left, Bottom, Right };    // Left: the panel's left edge is up, the machine was turned clockwise
    static constexpr unsigned hold = 600;                       // ms
    int edge = None, next = None;
    uint64_t since = 0;

    // In thousandths of m/s².
    static int look(int64_t x, int64_t y, int64_t z)
    {
        const int64_t plane = x * x + y * y, all = plane + z * z;
        constexpr int64_t g = 9807, least = g * g * 36 / 100, most = g * g * 196 / 100;     // 0.6 to 1.4 g, squared
        if (all < least || all > most || plane * 100 < all * 16) return None;               // or flat: less than 0.4 of it in the panel's plane
        const int64_t a = x < 0 ? -x : x, b = y < 0 ? -y : y;
        if (b * 10 >= a * 13) return y > 0 ? Top : Bottom;
        if (a * 10 >= b * 13) return x > 0 ? Right : Left;
        return None;
    }
    // True when another edge is up now.
    bool feed(int64_t x, int64_t y, int64_t z, uint64_t ms)
    {
        const int now = look(x, y, z);
        if (now == None || now == edge) { next = None; return false; }
        if (now != next) { next = now; since = ms; return false; }
        if (ms - since < hold) return false;
        edge = now;
        next = None;
        return true;
    }
};
} // namespace surface8

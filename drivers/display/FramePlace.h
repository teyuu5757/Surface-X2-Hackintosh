// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-1.1.4. Where on the panel a picture goes that is smaller than it: in the middle, pixel for pixel, with black around it.
//
// The system offers 1434 x 896 beside the panel's own size, a picture of 2868 x 1792 pixels (measured, 27.3-1.1.3). Until now every picture of another size than the
// panel's was left out, so the desktop would have stood still in that mode, and the system remembers it over a restart.
//
// The pointer: a swap has a rectangle for each layer, where the system believes it to be on the panel (the upstream reads them at the same places, NativeGopDisplay.cpp
// of onepluspad-2pro-macos at 58fbb28c3de8, layerGeometry(), and takes the pointer's and the picture's for the same space). So the pointer keeps its distance to the picture's
// corner. Assumed, not measured: that this holds here too. Should the pointer be given in the picture itself, the rectangle begins at 0, 0, and it comes out the same.
#pragma once
#include <stdint.h>

namespace surface6 {
struct FramePlace {
    struct Box { int32_t x, y, w, h; };
    int32_t left = 0, top = 0, width = 0, height = 0;       // on the panel. No width: the whole of it, and everything is where it is said to be
    Box told{};                                             // where the system believes the picture to be

    // At least half the panel each way, so that nothing else than a desktop is taken for one.
    static constexpr bool smaller(uint64_t w, uint64_t h, uint32_t panelW, uint32_t panelH)
    {
        return w <= panelW && h <= panelH && (w != panelW || h != panelH) && w * 2 >= panelW && h * 2 >= panelH;
    }
    static constexpr FramePlace middle(uint32_t w, uint32_t h, uint32_t panelW, uint32_t panelH, const Box &told)
    {
        // A rectangle that makes no sense is none.
        const bool good = told.w > 0 && told.h > 0 && told.x >= 0 && told.y >= 0 && int64_t(told.x) + told.w <= panelW && int64_t(told.y) + told.h <= panelH;
        return {int32_t((panelW - w) / 2), int32_t((panelH - h) / 2), int32_t(w), int32_t(h), good ? told : Box{0, 0, int32_t(w), int32_t(h)}};
    }
    constexpr int32_t x(int32_t at) const { return width ? move(at, told.x, told.w, left, width) : at; }
    constexpr int32_t y(int32_t at) const { return width ? move(at, told.y, told.h, top, height) : at; }
    constexpr bool operator==(const FramePlace &o) const
    {
        return left == o.left && top == o.top && width == o.width && height == o.height && told.x == o.told.x && told.y == o.told.y && told.w == o.told.w && told.h == o.told.h;
    }
private:
    static constexpr int32_t move(int32_t at, int32_t from, int32_t fromLength, int32_t to, int32_t toLength)
    {
        int64_t v = int64_t(at) - from;
        if (fromLength != toLength) v = v * toLength / fromLength;
        v += to;
        return v < INT32_MIN ? INT32_MIN : v > INT32_MAX ? INT32_MAX : int32_t(v);
    }
};
} // namespace surface6

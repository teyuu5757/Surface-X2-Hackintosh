// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// A picture of four bytes a pixel at another size, by the processor: for the pointer, whose plane has no scaler, and for a desktop that the GPU does not copy. Each pixel is made of the
// four around its place in the source, in whole numbers. Up to half the size nothing of the source is left out.
#pragma once
#include <stdint.h>

namespace surface6 {
struct Stretch {
    struct Step { uint32_t at, next, weight; };         // two neighbours, and how much of 256 the second one counts
    static constexpr Step step(uint32_t i, uint32_t to, uint32_t from)
    {
        const int64_t p = int64_t(2 * uint64_t(i) + 1) * from * 128 / to - 128;
        if (p <= 0) return {0, 0, 0};
        const uint32_t at = uint32_t(p >> 8);
        return at + 1 >= from ? Step{from - 1, from - 1, 0} : Step{at, at + 1, uint32_t(p & 255)};
    }
    static constexpr uint32_t mix(uint32_t a, uint32_t b, uint32_t weight)
    {
        const uint32_t even = ((a & 0xff00ff) * (256 - weight) + (b & 0xff00ff) * weight + 0x800080) >> 8 & 0xff00ff;
        const uint32_t odd = ((a >> 8 & 0xff00ff) * (256 - weight) + (b >> 8 & 0xff00ff) * weight + 0x800080) & 0xff00ff00;
        return even | odd;
    }
    static uint32_t pixel(const uint8_t *row, uint32_t x) { uint32_t v; __builtin_memcpy(&v, row + uint64_t(x) * 4, 4); return v; }
    // Row Y of a picture of TOW x TOH.
    static void row(uint8_t *to, uint32_t y, uint32_t toW, uint32_t toH, const uint8_t *from, uint64_t stride, uint32_t w, uint32_t h)
    {
        const Step v = step(y, toH, h);
        const uint8_t *a = from + v.at * stride, *b = from + v.next * stride;
        for (uint32_t x = 0; x < toW; ++x) {
            const Step u = step(x, toW, w);
            const uint32_t p = mix(mix(pixel(a, u.at), pixel(a, u.next), u.weight), mix(pixel(b, u.at), pixel(b, u.next), u.weight), v.weight);
            __builtin_memcpy(to + uint64_t(x) * 4, &p, 4);
        }
    }
};
} // namespace surface6

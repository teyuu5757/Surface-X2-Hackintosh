// SPDX-License-Identifier: MIT
// The colour matrix that the system wants on the finished picture: Night Shift, and True Tone where there is a sensor for it. CoreBrightness
// gives it as set_matrix(9), for light; the display's hardware applies it to the picture's numbers, which are light to the power of 1/2.2.
// X1EDpuPcc.h (sqlsec eaa3489) makes the one from the other. Until 27.3-0.1.14 the matrix was accepted and dropped.
//
// 27.3-1.1.2. The colour filters of Accessibility come another way (WindowServer, IOMFBDisplay::set_framebuffer_ax_matrix): swap_set_color_matrix, function 2, and a factor for
// the light as parameter 3. The system puts both together as Night Shift * (factor * filter), rows for what comes out, and so does this. A filter's rows each add up to one (greyscale:
// 0.30, 0.59, 0.11 in all three). It is used on the picture's numbers as it is: so every grey stays the grey that it was, and greyscale leaves no colour at all. Brought from light
// to numbers as Night Shift's is, which is made for small shifts, greyscale would keep two thirds of the colour. Without a filter nothing is multiplied: the numbers are those of
// Night Shift alone, and if the same is given again the hardware is not told.
#pragma once
#include <stdint.h>
#include "X1EDpuPcc.h"

namespace surface6 {
struct PanelColor {
    static constexpr unsigned where = 9;
    unsigned serial = 0;        // even: whole; it grows with every matrix. 0: there was none yet
    unsigned words[9] = {};     // in the order of the registers: red in to red, green and blue, then green in, then blue in
    bool on = false;            // false: the matrix changes nothing
    // Only the writer's: Night Shift's part as the hardware has it, and the filter. One is 1 << 15 in both.
    static constexpr int32_t unit = x1e_pcc::kPccUnit;
    int32_t base[3][3] = {{unit, 0, 0}, {0, unit, 0}, {0, 0, unit}}, filter[3][3] = {{unit, 0, 0}, {0, unit, 0}, {0, 0, unit}};
    unsigned factor = 65536;    // 16.16, of light
    bool based = false, filters = false;

    // One writer at a time: the caller sees to that. False: not a matrix that leaves a picture, and the last one stays.
    bool take(const uint64_t (&m)[3][3])
    {
        // One is 1 << 32, or 1 << 16 from older callers (as upstream tells them apart).
        const bool wide = m[0][0] >= 1u << 24 || m[1][1] >= 1u << 24 || m[2][2] >= 1u << 24;
        const int64_t one = wide ? 1ll << 32 : 1ll << 16;
        for (unsigned r = 0; r < 3; ++r) {
            int64_t sum = 0;
            for (unsigned c = 0; c < 3; ++c) {
                const int64_t v = int64_t(m[r][c]);
                if (v > 2 * one || v < -2 * one) return false;
                sum += v;
            }
            // What white becomes. Never a black screen, and nothing much brighter than white.
            if (sum < one / 64 || sum > 2 * one) return false;
        }
        uint32_t made[3][3];
        const bool plain = x1e_pcc::linearToGamma22Pcc(m, wide, true, made);
        for (unsigned to = 0; to < 3; ++to) for (unsigned in = 0; in < 3; ++in) base[to][in] = int32_t(made[to][in] << 14) >> 14;      // 18 bits with a sign
        based = !plain;
        publish();
        return true;
    }
    // What the system hands over: three numbers before, the matrix, three after; one is 1 << 32. Null: no filter. False: one that cannot be had here, and then there is none.
    struct Fixed { int64_t before[3], m[3][3], after[3]; };
    bool takeFilter(const Fixed *f)
    {
        constexpr int64_t one = 1ll << 32;
        int32_t made[3][3] = {{unit, 0, 0}, {0, unit, 0}, {0, 0, unit}};
        bool fits = true;
        for (unsigned r = 0; f && r < 3; ++r) {
            int64_t sum = 0;
            fits &= !f->before[r] && !f->after[r];
            for (unsigned c = 0; c < 3; ++c) {
                const int64_t v = f->m[r][c];
                fits &= v <= 3 * one && v >= -3 * one;
                if (fits) { sum += v; made[r][c] = x1e_pcc::q32ToS15(v); }
            }
            fits &= sum >= one / 64 && sum <= 2 * one;     // what white becomes, as above
        }
        return change(fits ? made : nullptr, factor) && fits;
    }
    bool takeFactor(uint64_t f)
    {
        const bool fits = f >= 65536 / 64 && f <= 2 * 65536;
        return change(filter, fits ? unsigned(f) : 65536) && fits;
    }
    bool change(const int32_t (*to)[3], unsigned light)
    {
        bool same = light == factor, plain = light == 65536;
        for (unsigned r = 0; r < 3; ++r) for (unsigned c = 0; c < 3; ++c) {
            const int32_t v = to ? to[r][c] : r == c ? unit : 0;
            same &= v == filter[r][c];
            plain &= v == (r == c ? unit : 0);
            filter[r][c] = v;
        }
        factor = light;
        filters = !plain;
        if (!same) publish();
        return true;
    }
    void publish()
    {
        uint32_t made[3][3];
        const int64_t k = filters ? x1e_pcc::powInv22Q32ToS15(int64_t(factor) << 16) : unit;
        for (unsigned to = 0; to < 3; ++to) for (unsigned in = 0; in < 3; ++in) {
            int64_t v = base[to][in];
            if (filters) {
                v = 0;
                for (unsigned i = 0; i < 3; ++i) v += int64_t(base[to][i]) * filter[i][in];
                v = (v * k + (1ll << 29)) >> 30;
            }
            made[to][in] = x1e_pcc::clampPcc18(v);
        }
        const bool plain = !based && !filters;
        const unsigned next = __atomic_load_n(&serial, __ATOMIC_RELAXED) + 2;
        __atomic_store_n(&serial, next - 1, __ATOMIC_RELAXED);
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        for (unsigned in = 0; in < 3; ++in) for (unsigned to = 0; to < 3; ++to) __atomic_store_n(&words[3 * in + to], made[to][in], __ATOMIC_RELAXED);
        __atomic_store_n(&on, !plain, __ATOMIC_RELAXED);
        __atomic_store_n(&serial, next ? next : 2, __ATOMIC_RELEASE);
    }
    bool newer(unsigned than) const { return __atomic_load_n(&serial, __ATOMIC_ACQUIRE) != than; }
    // The number of the matrix that is copied; 0 while it is being written, or if there is none.
    unsigned read(unsigned (&to)[9], bool &use) const
    {
        const unsigned before = __atomic_load_n(&serial, __ATOMIC_ACQUIRE);
        if (!before || before & 1) return 0;
        for (unsigned i = 0; i < 9; ++i) to[i] = __atomic_load_n(&words[i], __ATOMIC_RELAXED);
        use = __atomic_load_n(&on, __ATOMIC_RELAXED);
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        return __atomic_load_n(&serial, __ATOMIC_RELAXED) == before ? before : 0;
    }
};
} // namespace surface6

// SPDX-License-Identifier: MIT
// The colour matrix that the system wants on the finished picture: Night Shift, and True Tone where there is a sensor for it. CoreBrightness
// gives it as set_matrix(9), for light; the display's hardware applies it to the picture's numbers, which are light to the power of 1/2.2.
// X1EDpuPcc.h (sqlsec eaa3489) makes the one from the other. Until 27.3-0.1.14 the matrix was accepted and dropped.
#pragma once
#include <stdint.h>
#include "X1EDpuPcc.h"

namespace surface6 {
struct PanelColor {
    static constexpr unsigned where = 9;
    unsigned serial = 0;        // even: whole; it grows with every matrix. 0: there was none yet
    unsigned words[9] = {};     // in the order of the registers: red in to red, green and blue, then green in, then blue in
    bool on = false;            // false: the matrix changes nothing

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
        const unsigned next = __atomic_load_n(&serial, __ATOMIC_RELAXED) + 2;
        __atomic_store_n(&serial, next - 1, __ATOMIC_RELAXED);
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        for (unsigned in = 0; in < 3; ++in) for (unsigned to = 0; to < 3; ++to) __atomic_store_n(&words[3 * in + to], made[to][in], __ATOMIC_RELAXED);
        __atomic_store_n(&on, !plain, __ATOMIC_RELAXED);
        __atomic_store_n(&serial, next ? next : 2, __ATOMIC_RELEASE);
        return true;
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

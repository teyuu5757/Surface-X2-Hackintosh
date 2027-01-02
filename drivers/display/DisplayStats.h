// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// rc32. What the display's driver counts of itself. It prints nothing of this and
// leaves nothing at the resource service: until rc31 it did both on the thread
// that shows the frames. The GPU's journal reads it (GpuDriver.h, "M7 screen").
// One writer, the display's thread; ON, OFF and REUSED may come from others.
#pragma once
#include <stdint.h>

namespace surface6 {
struct DisplayStats {
    unsigned ticks, frames, layers, compressed, empty, reused, on, off;
    unsigned slow, peak;        // frames that took 16.7 ms or more, and the longest, us
    uint64_t spent;             // on frames, us
    // 27.3-0.0.20: waits for the GPU to end a picture before it is read (part of the time of a frame), and those it did not end in time.
    unsigned waits, waitPeak, late;
    unsigned unqueued;          // 27.3-0.0.21: frames the GPU could have copied and did not take
    uint64_t waited;            // us
    // 27.3-1.1.4: pictures of another size than the panel, shown in its middle or scaled (FramePlace.h), and those that were not shown, for their size or their format;
    // of the last of them its size, width in the upper half, the format, and where the system believed it to be, x in the upper half.
    unsigned centred, scaled, refused, size, format, told;
    // HOW: 0 not shown, 1 pixel for pixel, 2 scaled.
    void other(unsigned how, uint64_t w, uint64_t h, unsigned code, int x, int y)
    {
        const auto half = [](uint64_t v) { return unsigned(v > 65535 ? 65535 : v); };
        __atomic_store_n(&size, half(w) << 16 | half(h), __ATOMIC_RELAXED);
        __atomic_store_n(&format, code, __ATOMIC_RELAXED);
        __atomic_store_n(&told, unsigned(x) << 16 | (unsigned(y) & 65535), __ATOMIC_RELAXED);
        add(how == 2 ? scaled : how ? centred : refused);
    }

    static unsigned read(const unsigned &v) { return __atomic_load_n(&v, __ATOMIC_RELAXED); }
    static void add(unsigned &v) { __atomic_fetch_add(&v, 1u, __ATOMIC_RELAXED); }
    // The combinations of layers that were swapped, a bit for each of the 16.
    void swapped(unsigned mask) { __atomic_fetch_or(&layers, 1u << (mask & 15u), __ATOMIC_RELAXED); }
    void frame(unsigned us, bool lossless)
    {
        __atomic_fetch_add(&spent, uint64_t(us), __ATOMIC_RELAXED);
        if (us >= 16667) add(slow);
        if (us > peak) __atomic_store_n(&peak, us, __ATOMIC_RELAXED);
        if (lossless) add(compressed);
        add(frames);
    }
    void wait(unsigned us, bool done)
    {
        __atomic_fetch_add(&waited, uint64_t(us), __ATOMIC_RELAXED);
        if (us > waitPeak) __atomic_store_n(&waitPeak, us, __ATOMIC_RELAXED);
        if (!done) add(late);
        add(waits);
    }
    unsigned meanWait() const
    {
        const unsigned n = read(waits);
        return n ? unsigned(__atomic_load_n(&waited, __ATOMIC_RELAXED) / n) : 0;
    }
    unsigned mean() const
    {
        const unsigned n = read(frames);
        return n ? unsigned(__atomic_load_n(&spent, __ATOMIC_RELAXED) / n) : 0;
    }
};
extern DisplayStats displayStats;       // SurfaceDisplay.cpp
// 27.3-0.0.4. What the platform's driver keeps for the clocks (platform/Shared.h);
// null until RateDriver.h has found it. SurfaceDisplay.cpp.
struct Shared;
extern Shared *shared;
} // namespace surface6

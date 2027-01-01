// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.1.9. The light around the machine, from the sensor part of the audio processor (SensorStream.h): how bright, and how warm. As measured on
// the Surface: this sensor only answers when it is asked for a steady stream, and only at certain rates.
#pragma once
#include "SensorStream.h"

namespace surface8 {
struct LightSensor : SensorStream {
    struct Reading { uint32_t centilux, kelvin, x, y; };        // x and y: the colour, in ten-thousandths
    static constexpr uint32_t steady = 0x40800000;              // 4.0 a second, as a float
    explicit LightSensor(x1e_qrtr::State &r) : SensorStream(r, "color", x1e_sns::kLocalPort, 7) {}
    // Until readings come, but no more often than every five seconds: the other side needs a while to find its sensors, and each request
    // starts the wait for the first reading anew (measured).
    void ask() { SensorStream::ask(steady); }

    // Microsoft's own order ("sns_surface_color", measured): the second value is the warmth in kelvin; the fifth, sixth and seventh are the
    // colour's X, Y and Z, and Y is the brightness in lux.
    static Reading work(const SensorStream &s)
    {
        const uint32_t *const raw = s.raw;
        const uint64_t X = x1e_sns::f32BitsToScaled(raw[4], 1000, 200000000), Y = x1e_sns::f32BitsToScaled(raw[5], 1000, 200000000),
                       Z = x1e_sns::f32BitsToScaled(raw[6], 1000, 200000000), sum = X + Y + Z;
        const uint32_t warm = x1e_sns::f32BitsToScaled(raw[1], 1, 100000);
        Reading r{uint32_t(Y / 10), warm >= 1500 && warm <= 25000 ? warm : 6500, 3127, 3290};
        if (sum < 300) return r;                                // too dark for a colour
        const uint32_t x = uint32_t(X * 10000 / sum), y = uint32_t(Y * 10000 / sum);
        if (x >= 1000 && x <= 8000 && y >= 1000 && y <= 8000) { r.x = x; r.y = y; }
        return r;
    }
};
} // namespace surface8

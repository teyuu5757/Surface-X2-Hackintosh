// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// How programs read the motion sensors: as one HID device of the standard's sensor page (0x20), a "sensor collection" (0x01) with five sensors in it,
// each with a report of its own. macOS has no function of its own for them on a Mac; whatever reads HID sensors can (IOHIDManager;
// diagnostics/motion.c shows how).
//
//   1  accelerometer   0x73   g; flat with the glass up Z is -1, as everywhere at Apple and Microsoft
//   2  gyrometer       0x76   degrees a second, right-handed around the same directions
//   3  compass         0x83   milligauss (1 microtesla is 10)
//   4  gravity         0x7b   g, the accelerometer without the movement
//   5  orientation     0x8f   1: as it stands on its support, 2, 3, 4: turned by 90, 180, 270 degrees counterclockwise, 5, 6: face up, down
//
// X to the right of the panel in landscape, Y to its top, Z out of the glass. Three numbers of 32 bits, in hundred-thousandths of the unit.
//
// The five are not devices of their own on purpose: the system's event driver takes every accelerometer (0x73) that stands alone, keeps it open, and
// makes events of it for which nothing on a Mac asks.
#pragma once
#include <stdint.h>

namespace surface8 {
struct MotionReport {
    enum Kind : unsigned { Accel, Gyro, Mag, Gravity, Orient, Count };
    static constexpr unsigned most = 13;
    uint8_t bytes[most]{};
    unsigned size = 0;

    static constexpr int32_t clip(int64_t v) { return int32_t(v > INT32_MAX ? INT32_MAX : v < -INT32_MAX ? -INT32_MAX : v); }
    // A float's bits in millionths, without floating point, and no more than ten thousand.
    static constexpr int64_t limit = 10000000000;
    static constexpr int64_t millionths(uint32_t bits)
    {
        const int e = int(bits >> 23 & 255) - 150;
        if (e < -45 || e > 0) return 0;         // smaller than that, not a number, or beyond anything a sensor says
        const int64_t v = int64_t((bits & 0x7fffff) | 0x800000) * 1000000;
        const int64_t r = e ? (v + (1ll << (-e - 1))) >> -e : v, all = r < limit ? r : limit;
        return bits >> 31 ? -all : all;
    }
    // As the sensor part says it: m/s², rad/s, µT.
    static constexpr int32_t work(Kind kind, uint32_t bits)
    {
        const int64_t v = millionths(bits);
        switch (kind) {
            case Accel: case Gravity: return clip(-v * 10000 / 980665);
            case Gyro: return clip(v * 1000000 / 174533);   // 180 / pi, and a tenth of it
            default: return clip(v);                        // 10 milligauss, and a tenth of it
        }
    }
    static MotionReport of(Kind kind, const uint32_t *raw)
    {
        MotionReport r;
        r.bytes[0] = uint8_t(kind + 1);
        for (unsigned i = 0; i < 3; ++i) {
            const uint32_t v = uint32_t(work(kind, raw[i]));
            for (unsigned k = 0; k < 4; ++k) r.bytes[1 + 4 * i + k] = uint8_t(v >> 8 * k);
        }
        r.size = 13;
        return r;
    }
    // From sns_device_orient.proto: 0 as it stands, 1 to 3 quarter turns counterclockwise.
    static MotionReport held(uint32_t state)
    {
        MotionReport r;
        r.bytes[0] = Orient + 1;
        r.bytes[1] = uint8_t(state < 4 ? state + 1 : 0);
        r.size = 2;
        return r;
    }
};

struct MotionDescriptor {
    uint8_t bytes[256]{};
    unsigned size = 0;
    constexpr void item(uint8_t tag, uint32_t v, unsigned n)
    {
        bytes[size++] = uint8_t(tag | (n == 4 ? 3 : n));
        for (unsigned i = 0; i < n; ++i) bytes[size++] = uint8_t(v >> 8 * i);
    }
    constexpr void axes(unsigned id, uint8_t kind, uint16_t first)
    {
        item(0x08, kind, 1); item(0xa0, 2, 1); item(0x84, id, 1);
        item(0x14, uint32_t(-INT32_MAX), 4); item(0x24, INT32_MAX, 4); item(0x64, 0, 1); item(0x54, 11, 1);     // 11: ten to the -5th
        item(0x74, 32, 1); item(0x94, 3, 1);
        for (unsigned i = 0; i < 3; ++i) item(0x08, first + i, 2);
        item(0x80, 2, 1); item(0xc0, 0, 0);
    }
    constexpr MotionDescriptor()
    {
        item(0x04, 0x20, 1); item(0x08, 1, 1); item(0xa0, 1, 1);
        axes(1, 0x73, 0x0453);
        axes(2, 0x76, 0x0457);
        axes(3, 0x83, 0x0485);
        axes(4, 0x7b, 0x0453);
        item(0x08, 0x8f, 1); item(0xa0, 2, 1); item(0x84, 5, 1);
        item(0x14, 1, 1); item(0x24, 6, 1); item(0x54, 0, 1); item(0x74, 8, 1); item(0x94, 1, 1);
        item(0x08, 0x0489, 2); item(0xa0, 2, 1);
        item(0x18, 0x08f0, 2); item(0x28, 0x08f5, 2); item(0x80, 0, 1);
        item(0xc0, 0, 0); item(0xc0, 0, 0); item(0xc0, 0, 0);
    }
};
inline constexpr MotionDescriptor motionDescriptor{};
} // namespace surface8

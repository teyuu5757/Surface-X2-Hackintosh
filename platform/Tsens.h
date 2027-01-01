// SPDX-License-Identifier: MIT
// 27.3-0.0.4. The temperature sensors of the chip, until 27.3-0.0.3 a part of
// drivers/gpu/GpuScale.h. mahua.dtsi, which is this chip (X2E80): the CPU's first six
// cores on controller 0, the other six on controller 2, sensors 1 to 12 each;
// the GPU on controller 5. The registers, the valid bit and the unit are those of
// Snapintosh's survey of the same controllers on an X2E94/96 (a16-thermal-
// survey.py). Nothing is written to a controller.
#pragma once

namespace surface6 {
struct Tsens {
    static constexpr unsigned tmOf(unsigned block) { return 0x0c22c000 + 0x1000 * block; }
    static constexpr unsigned srotOf(unsigned block) { return 0x0c222000 + 0x1000 * block; }
    static constexpr unsigned version = 0, control = 4, status = 0xa0;  // the first two of SROT, the last of TM
    static constexpr int none = -10000;
    static bool known(unsigned v) { return v != ~0u && (v >> 28 == 2 || v >> 16 == 0x3002); }
    // Tenths of a degree, or NONE.
    static int decode(unsigned control, unsigned sensor, unsigned word)
    {
        if (control == ~0u || word == ~0u || !(control & 1) || (control & 2) || !(control >> (sensor + 3) & 1) ||
            !(control >> 21 & 1) || !(word >> 21 & 1)) return none;
        int code = int(word & 0xfff);
        if (code & 0x800) code -= 4096;
        return code < -200 || code > 1500 ? none : code;
    }
    // The hottest of the sensors FIRST to LAST of a controller. TM, ROM: its two windows.
    template<class W> static int hottest(const W &tm, const W &rom, unsigned first, unsigned last)
    {
        if (!tm.data || !rom.data || !known(rom.get(version))) return none;
        const unsigned word = rom.get(control);
        int most = none;
        for (unsigned i = first; i <= last; ++i) {
            const int t = decode(word, i, tm.get(status + 4 * i));
            if (t > most) most = t;
        }
        return most;
    }
    // What a reader gets of COUNT such answers: the highest, -1 if none is known, and 0 for what is below zero.
    static int shown(const int *each, unsigned count)
    {
        int most = none;
        for (unsigned i = 0; i < count; ++i) if (each[i] > most) most = each[i];
        return most == none ? -1 : most < 0 ? 0 : most;
    }
};
} // namespace surface6

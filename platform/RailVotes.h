// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Three supplies of the chip that several drivers of ours need, and the parts that the firmware has left running as well. The power processor knows only
// one voice for all of macOS, and the last word counts: until 27.3-0.9.32 the NPU and the video unit each asked for the highest level, and never let go,
// for a lower word of one would have taken the other's away. So all three stood at their highest from the start of the machine to its end.
//
// Now everybody's wish is kept here, and the highest is what is asked for; but never less than REST, which is what the rest of the chip needs. That is
// from Linux's description of it (glymur.dtsi): the USB controllers want CX at "nominal", the internal disk's link at 16 GT/s less, the display's clock
// up to 532 MHz MMCX at "nominal". The video unit at 655 MHz wants MMCX at its highest and MXC at "nominal" (the OPP table of the iris patches), the NPU
// CX and MXC until it votes for itself.
//
// Shared.h has the one of them that counts; whoever writes here holds HardBoard::alone().
#pragma once
#include <stdint.h>

namespace surface6 {
struct RailWishes {
    enum Rail : unsigned { Cx, Mxc, Mmcx, Count };
    enum User : unsigned { Npu, Video, Users };
    static constexpr unsigned rest = 256, most = ~0u;       // RPMH_REGULATOR_LEVEL_NOM; and more than any level
    unsigned wish[Count][Users];
    unsigned least[Count];      // instead of REST, 0: that (SupplyStep.h)

    static unsigned find(const char *name)
    {
        static constexpr const char *names[Count] = {"cx.lvl", "mxc.lvl", "mmcx.lvl"};
        for (unsigned i = 0; i < Count; ++i) if (!__builtin_strcmp(name, names[i])) return i;
        return Count;
    }
    // What has to be asked for from now on.
    unsigned ask(unsigned rail, unsigned who, unsigned level)
    {
        wish[rail][who] = level;
        return now(rail);
    }
    unsigned now(unsigned rail) const
    {
        unsigned top = least[rail] ? least[rail] : rest;
        for (const unsigned w : wish[rail]) if (w > top) top = w;
        return top;
    }
};
} // namespace surface6

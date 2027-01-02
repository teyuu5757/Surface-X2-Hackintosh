// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// rc32. The panel behind the picture: its identity, its brightness, and what the
// touch driver asks of it at the edge of the glass. Until rc31 the display's
// driver did this in the tick that also shows the frames.
#pragma once
#include <IOKit/IOService.h>
#include "PanelColor.h"

namespace surface6 {
struct SurfacePanel {
    // Before WindowServer enumerates the display. Reads capabilities only, never
    // changes a level. True: the built-in panel, as this driver knows it.
    static bool probe();
    static void publish(IOService *display);    // the backlight's service, once
    static void close(IOService *display);
    static IOReturn nits(int value);
    // The brightness that a swap carries, 16.16 nits, 0: none. SET it once the swap is accepted.
    static uint64_t brightness(const void *swap);
    static void set(uint64_t nits);
    // The system puts the display out and on. The backlight's thread does it, and goes on until the panel is lit again.
    static void power(bool on);
    // The matrix for the colours (PanelColor.h), as the system gives it and asks for it. SHOWN: the number of the one on the panel, and whether
    // the hardware does not take any.
    static IOReturn matrix(unsigned where, const uint64_t (*m)[3][3]);
    static IOReturn matrix(unsigned where, uint64_t (*m)[3][3]);
    // The colour filters of Accessibility, and their factor for the light (PanelColor.h).
    static IOReturn filter(const void *fixed);
    static IOReturn filterFactor(uint64_t factor);
    static const PanelColor *colour();
    static void coloured(unsigned shown, bool refused);
    // For PanelStill.h: whether the panel follows refreshes that vary in length, telling it that they do, and what it says of the signal.
    static bool follows();
    static bool follow(bool on);
    static unsigned sink();
    // For PanelRest.h: the panel's own registers, and the level of its light now.
    static bool hear(unsigned at, uint8_t *bytes, unsigned n);
    static bool say(unsigned at, const uint8_t *bytes, unsigned n);
    static unsigned level();
};
} // namespace surface6

// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.10.2. An external display is the work of two drivers: SurfaceUSB4.cpp has the cable, the link and the timing (drivers/usb4/ScreenServe.h),
// SurfaceDisplay.cpp the pictures and what the system knows (drivers/display/ScreenHead.h). This is all that they say to each other. The first one asks,
// from a thread of its own; the second one does it on its display's thread and answers. SurfacePlatform.cpp keeps the words (Shared.h).
#pragma once
#include <stdint.h>

namespace surface6 {
struct ScreenMode {
    uint32_t kHz;                                               // of the pixels
    uint16_t width, hStart, hEnd, hTotal;                       // the picture, and where the sync begins and ends
    uint16_t height, vStart, vEnd, vTotal;
    bool hLow, vLow;                                            // the sync's sense
    unsigned milliHz() const { const uint64_t n = uint64_t(hTotal) * vTotal; return n ? unsigned((uint64_t(kHz) * 1000000 + n / 2) / n) : 0; }
    unsigned hz() const { return (milliHz() + 500) / 1000; }
};
struct ScreenOffer {
    static constexpr unsigned most = 8;
    ScreenMode mode[most];                                      // the first is the one that the system takes by itself
    unsigned count;
    unsigned intf;                                              // which interface of the display engine leads to the socket: 0 or 4
    // From the display's description. SERIAL is what the system knows it by, and is written nowhere else.
    char maker[4], name[14];
    uint16_t product, year;
    uint8_t week;
    uint32_t serial, widthMm, heightMm;
    uint32_t red[2], green[2], blue[2], white[2];               // 16.16; all 0: not said
};
struct ScreenShare {
    enum Why : int { Fine = 0, NoOne = -40, NoStore = -41, Busy = -42, NoRegisters = -43, Stands = -44, Refused = -45 };
    void *who;                                                  // there once the three below are
    int (*begin)(void *, const ScreenOffer *, unsigned mode);   // the link sends already: the engine runs with this mode, black at first
    int (*online)(void *, const ScreenOffer *, unsigned mode);  // the system hears of it, or that the mode has changed
    void (*end)(void *, bool gone);                             // the engine's part stands. GONE: and the system hears that the display is away
    unsigned wanted;                                            // the mode that the system asks for, plus 1
    // For the journal: pictures shown, how long the copy of one takes and took at most (microseconds), how often a picture waited for the one before,
    // and how often the engine had no pixels in time.
    unsigned pictures, copied, most, waited, late;

    bool there() const { return __atomic_load_n(&who, __ATOMIC_ACQUIRE); }
    unsigned asked() { return __atomic_exchange_n(&wanted, 0u, __ATOMIC_ACQ_REL); }
};
} // namespace surface6

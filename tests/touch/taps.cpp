// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// How many fingers were put down, as programs hear of it: the driver's own hand() (test_touch.py cuts it out of TouchDriver.h) over a router that counts.
#include "../../drivers/touch/i2c-hid/touch-native.h"
#include <cassert>
#include <cstdio>
#include <vector>
typedef int IOReturn;
static constexpr int kIOReturnSuccess = 0;
struct Shared { unsigned taps = 0; static void store(unsigned &to, unsigned v) { to = v; } };
struct Screen {
    std::vector<unsigned> told;
    bool refuses = false;
    unsigned shown = 0;
    int show(const uint8_t *, uint64_t) { ++shown; return refuses ? 1 : 0; }
    void tapped(unsigned downs) { told.push_back(downs); }
};
struct Driver {
    x1etouch::Router router{};
    x1etouch::Out out{};
    struct { unsigned contacts, lifts, sent, refused; } stats{};
    struct { Shared all; Shared *shared() { return &all; } } platform;
    Screen glass, *screen = &glass;
    bool pressed = false;
    struct { unsigned taps = 0; } rest;         // fingers that only woke the panel (TouchRest.h)
#include "touch_hand.inc"
    // Fingers by their number, all somewhere on the glass.
    void frame(const std::vector<unsigned> &fingers, unsigned x = 1000)
    {
        uint8_t slots[10 * x1etouch::kGoodixFingerBytes]{};
        for (unsigned i = 0; i < fingers.size(); ++i) {
            uint8_t *s = slots + i * x1etouch::kGoodixFingerBytes;
            s[0] = 1; s[1] = uint8_t(fingers[i]); s[2] = uint8_t(x); s[3] = uint8_t(x >> 8); s[5] = uint8_t(8 + i);
        }
        assert(x1etouch::updateSlots(router, slots, unsigned(fingers.size()), x1etouch::Axes{32767, 32767, 2743, 1829}, out));
        hand(0);
    }
};

int main()
{
    using V = std::vector<unsigned>;
    {   // A tap, a slide and a second tap: two fingers put down. Nothing is told while one moves or lifts.
        Driver d;
        d.frame({3}); d.frame({3}); d.frame({});
        assert((d.glass.told == V{1}) && !d.pressed && d.platform.all.taps == 1);
        d.frame({3}); for (unsigned i = 0; i < 100; ++i) d.frame({3}, 1000 + 50 * i); d.frame({});
        assert((d.glass.told == V{1, 2}) && d.stats.contacts == 2 && d.stats.lifts == 2);
    }
    {   // One that only woke the panel from its rest has been counted for the display's light, and the next one counts on from there.
        Driver d;
        d.frame({3}); d.frame({}); d.platform.all.taps = d.router.ups + ++d.rest.taps;
        d.frame({3}); assert(d.platform.all.taps == 2); d.frame({});
        assert(d.platform.all.taps == 3 && (d.glass.told == V{1, 2}));
    }
    {   // Two at once are told together, a third one while they rest by itself.
        Driver d;
        d.frame({1, 2}); d.frame({1, 2}); d.frame({1, 2, 5}); d.frame({5}); d.frame({});
        assert((d.glass.told == V{2, 3}));
    }
    {   // The panel goes away with a finger on it: no finger comes of that. A system that does not take the reports: they were put down all the same.
        Driver d;
        d.frame({1});
        x1etouch::cancelAll(d.router, d.out);
        d.hand(0);
        d.glass.refuses = true;
        d.frame({1}); d.frame({});
        assert((d.glass.told == V{1, 2}) && !d.pressed && d.stats.refused);
    }
    puts("PASS a finger that is put down is counted once, and nothing else is told of it");
}

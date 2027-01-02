// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-1.1.9. Who wants a USB controller in which state, and how it gets to rest although two of the wishes are its own.
//
// The kernel keeps a wish for each that has one and takes the highest (IOServicePM.cpp, computeDesiredState). A driver has two for itself, for old times' sake: changePowerStateTo() sets
// "DriverPowerState", changePowerStateToPriv() sets "DevicePowerState", and IOService.h says that whoever works with one has to take the other back, or it holds him up.
//
//   [measured, 27.3-1.1.8] both of ours say 3 on each controller, nothing below them asks for more than 2, and with the floor at 2 they stayed at 3
//   [measured, a Mac with macOS 27.2] an empty controller is at 2 with 0 and 0, held there by its ports alone ("ChildrenPowerState" 2)
//
// Ours starts with 3 because it says that this is its usual state (XHCI_DESIRED_POWER), as upstream's does. So the controller's own class, ours, takes both of its wishes down and up, by the
// two public calls.
//
// Why not with setPowerFloor() of macOS's driver, as until 27.3-1.1.22. It is no setting but a lock (read in macOS 27.3's driver): whoever calls it with a state owns it from then on, and only
// the same thread gives it back, by calling it with 0. Everybody else waits for that without an end and without a word. macOS takes it (with 2, and back to 0) for each device that it sets up
// and for each pipe that it opens. Our thread took it with 2 and with 3 and never with 0: after the first rest of a start, and the trial of ten seconds is one, nothing that was plugged into
// that socket could be set up any more [measured once, 27.3-1.1.22: the port's thread stood in there for good]. All else that it does is changePowerStateTo(), the first of the two wishes, and to wait
// for the state for half a second at most, which UsbRest.h does by itself. When macOS has given it back the first wish is 0; the second one is ours alone and holds the controller.
//
// Ours have no "ChildrenPowerState": their ports are children of the root of all power here and not of the controller, because our platform does not say otherwise. So nothing but
// these two starts a controller when something is plugged in, and that is what UsbRest.h does.
#pragma once

namespace surface6 {
// The wishes as the kernel prints them ("IOPowerManagement", what ioreg shows), for the journal: a digit each for the device's, the driver's, the ports' and what came of them; f: none.
struct UsbWishes {
    static constexpr unsigned none = 15;
    static unsigned of(const char *text, const char *key)
    {
        static constexpr char open[] = "<key>", close[] = "</key>";
        for (; *text; ++text) {
            const char *t = after(text, open);
            if (!t || !(t = after(t, key)) || !(t = after(t, close))) continue;
            while (*t && *t != '>') ++t;
            if (!(t = *t ? after(t + 1, "0x") : nullptr)) return none;
            unsigned v = 0, n = 0;
            for (; (*t >= '0' && *t <= '9') || (*t >= 'a' && *t <= 'f'); ++t, ++n) v = v << 4 | unsigned(*t <= '9' ? *t - '0' : *t - 'a' + 10);
            return !n || v > none ? none : v;
        }
        return none;
    }
    static unsigned all(const char *text)
    {
        const unsigned want = of(text, "DesiredPowerState"), is = of(text, "CurrentPowerState");     // the first is only there while they differ
        return of(text, "DevicePowerState") << 12 | of(text, "DriverPowerState") << 8 | of(text, "ChildrenPowerState") << 4 | (want == none ? is : want);
    }
private:
    static const char *after(const char *text, const char *what)
    {
        while (*what) if (*text++ != *what++) return nullptr;
        return text;
    }
};
} // namespace surface6

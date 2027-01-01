// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// What happens by itself when a USB4 or Thunderbolt device is plugged in, and when it does not work out. One port is served at a time. A device that has
// no disk for us, or whose link does not come up in three tries, is left alone until its plug is out; before the last try its connector is reset, so that
// both ends agree anew. It cannot be sent back to USB 3 (measured, 27.3-0.9.51): the firmware hears only once after a start whether the system takes
// tunnels, and then goes into every one that is offered.
//
// PLUGS: tunnels(i), there(i), renew(i), wantsPan (PlugLink.h). NOW: microseconds. One thread, but for what PlugLink.h says.
#pragma once
#include <stdint.h>

namespace surface_usb4 {
template<class Plugs> struct Cable {
    enum Outcome : unsigned { Served, Nothing, Failed };    // the disk was there, until it went; there is none for us; something went wrong on the way
    static constexpr unsigned ports = 2, tries = 3;
    static constexpr uint64_t pause = 1000000, settle = 12000000, away = 1500000;
    Plugs &p;
    explicit Cable(Plugs &plugs) : p(plugs) {}
    // FAILED: the tries that did not work; all of them: nothing more until the plug is out. SINCE: it seems to be. BLIND: until then a reset looks like that.
    struct Side { unsigned failed; uint64_t after, blind, since; } side[ports]{};

    void begin() { __atomic_store_n(&p.wantsPan, unsigned(Plugs::Allowed), __ATOMIC_RELEASE); }
    // The port that has to be served now, or -1. To be asked again and again, also while nobody has anything in.
    int due(uint64_t now)
    {
        for (unsigned i = 0; i < ports; ++i) {
            Side &s = side[i];
            if (!s.failed) continue;
            if (now < s.blind || p.there(i)) s.since = 0;
            else if (!s.since) s.since = now;
            else if (now - s.since >= away) s = {};
        }
        for (unsigned i = 0; i < ports; ++i) if (side[i].failed < tries && now >= side[i].after && p.tunnels(i)) return int(i);
        return -1;
    }
    // How it ended. True: that was all for this device.
    bool ended(unsigned i, Outcome how, uint64_t now)
    {
        Side &s = side[i];
        s.after = now + pause;
        if (how == Served || !p.tunnels(i)) { s.failed = 0; return false; }     // or it was pulled in the middle
        s.failed = how == Nothing ? tries : s.failed + 1;
        if (s.failed == tries - 1 && p.renew(i)) s.blind = now + settle;
        return s.failed == tries;
    }
};
} // namespace surface_usb4

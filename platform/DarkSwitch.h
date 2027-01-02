// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-1.1.8. Fewer wakeups while the display is dark, for root: sudo sysctl debug.surface_dark_calm=1. 0 after every start.
//
// [measured, 27.3-1.1.6, ktrace] With the display dark and nobody there a processor was woken some 600 times a second by our drivers' threads that look whether something has come.
// Four of them look more often than anything in the dark needs, and each is called at once when there is something to do:
//
//   sound                 100 a second   a player or a recorder calls it; what the sensors say meanwhile waits in 16 buffers, and they fill two at most
//   the display's beat    100            nobody sees a refresh; it begins again the moment that the display is lit
//   the processors' clock  60            the kernel calls it when a core has worked for 3 ms
//   the GPU's service      50            the first job ends its rest, and the interrupt tells of the last one's end (only while that is relied on)
//
// Left alone is what must be heard of at once and cannot call: the finger and the keys that light the display, the plugs, the cover and the radio.
// What it saves is little: 300 wakeups more in a second cost the chip 30 to 50 mW (measured on the same version).
#pragma once
#include <sys/errno.h>
#include <sys/sysctl.h>
#include "Shared.h"

namespace surface6 {
struct DarkSwitch {
    static inline Shared *shared = nullptr;
    static int serve(struct sysctl_oid *, void *, int, struct sysctl_req *req)
    {
        int now = shared ? int(Shared::read(shared->darkCalm)) : 0, to = 0, err = SYSCTL_OUT(req, &now, sizeof(now));
        if (err || !req->newptr) return err;
        if ((err = SYSCTL_IN(req, &to, sizeof(to)))) return err;
        if (!shared) return ENXIO;
        if (to != 0 && to != 1) return EINVAL;
        Shared::store(shared->darkCalm, unsigned(to));
        return 0;
    }
};
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_dark_calm, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED, nullptr, 0, DarkSwitch::serve, "I", "Surface: fewer wakeups while the display is dark");
} // namespace surface6

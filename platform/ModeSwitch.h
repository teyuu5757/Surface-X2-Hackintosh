// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-1.0.21. How the machine is to run, for everybody: no password is asked, as for the brightness. The platform's driver keeps it, and the drivers of the processors, the fan and
// the GPU look at it at their usual rounds (Shared.h, mode).
//
//   sysctl debug.surface_mode              v=1 wanted=N now=N external=N
//   sysctl debug.surface_mode=1            0 balanced, 1 saver, 2 performance; nothing else is taken
//
// WANTED is what was asked for, NOW what counts: performance only with external power. Every start begins balanced; who wants it otherwise asks again (the control center does).
#pragma once
#include <sys/errno.h>
#include <sys/sysctl.h>
#include "ModeWord.h"

namespace surface6 {
struct ModeSwitch {
    static inline Shared *shared = nullptr;
    static int serve(struct sysctl_oid *, void *, int, struct sysctl_req *req)
    {
        char text[ModeWord::room];
        const int n = ModeWord::print(shared, text, sizeof(text));
        int err = SYSCTL_OUT(req, text, size_t(n) + 1);
        if (err || !req->newptr) return err;
        char word[3]{};
        unsigned wanted;
        if (!shared) return ENXIO;
        if (!req->newlen || req->newlen >= sizeof(word)) return EINVAL;
        if ((err = SYSCTL_IN(req, word, req->newlen))) return err;
        if (!ModeWord::take(word, unsigned(req->newlen), wanted)) return EINVAL;
        Shared::store(shared->wantedMode, wanted);
        return 0;
    }
};
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_mode, CTLTYPE_STRING | CTLFLAG_RW | CTLFLAG_ANYBODY | CTLFLAG_LOCKED, nullptr, 0, ModeSwitch::serve, "A", "Surface: 0 balanced, 1 saver, 2 performance");
} // namespace surface6

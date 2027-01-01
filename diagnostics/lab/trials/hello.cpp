// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The state of the audio system, and what else the processor offers and asks for.
#include "../Trial.h"

extern "C" int trial(Bench &b, int, char **)
{
    auto &t = b.talk;
    const auto &r = t.router;
    printf("router: other side is %u, asked for places %u times, answered %u, failed %u, frames %u; services:", r.remoteNode, r.servlocReqs, r.servlocReplies,
           r.servlocFailed, r.rxPackets);
    for (unsigned i = 0; i < r.remoteCount; ++i) printf(" %u/%#x@%u", r.remote[i].service, r.remote[i].instance, r.remote[i].port);
    printf("\nit looks for:");
    for (unsigned i = 0; i < r.lookupCount; ++i) printf(" %u/%#x", r.lookups[i].service, r.lookups[i].instance);
    printf("\nchannels that nobody has taken: %s\n", t.glink.unknown_names);
    if (t.audio) { printf("audio system: %u already\n", t.state); return 0; }
    const double from = now();
    const int rc = t.openAudio();
    printf("audio system: %d after %.1f ms, state %u, odd answers %u\n", rc, now() - from, t.state, t.odd);
    return rc;
}

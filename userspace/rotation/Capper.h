/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
 * The most refreshes in a second that the panel may have. In the saver mode the display's driver says 90 (drivers/display/RateDriver.h), otherwise 0, no limit.
 * The system counts its pictures by the mode that it has set itself, so the mode is what has to be changed, and only a program in the session can ask for that.
 *
 * Only a faster mode is taken down; whoever has chosen 60 Hz keeps it. Whoever chooses another mode by hand while there is a limit keeps that, too, until the
 * limit has gone. The change holds only for as long as this program runs, and the user's own choice is never written over. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { kCapNothing, kCapLower, kCapBack };
enum { kCapSeenWithin = 4000, kCapTries = 3 };          /* ms; so often in a row, then not before the limit is another one */

typedef struct {
    int cap;                /* the limit that was heard last */
    int before;             /* the rate that was taken down, 0: none was */
    int asked;              /* what was asked for and is not seen yet: kCapLower or kCapBack */
    int tries;
    bool byHand;            /* somebody has chosen another mode since */
    uint64_t at;
} Capper;

static inline bool cap_is(int hz, int cap) { return hz > cap - 5 && hz < cap + 5; }

/* CAP is the limit, SHOWN the rate of the mode now. Returns what to ask for. */
static inline int capper_step(Capper *c, int cap, int shown, uint64_t now)
{
    if (shown <= 0) return kCapNothing;
    if (cap != c->cap) { c->cap = cap; c->tries = 0; c->asked = kCapNothing; c->byHand = false; }
    if (c->asked == kCapLower && cap_is(shown, 90)) c->asked = kCapNothing;
    if (c->asked == kCapBack && !cap_is(shown, 90)) { c->asked = kCapNothing; c->before = 0; }
    if (c->asked && now - c->at < kCapSeenWithin) return kCapNothing;
    const bool again = c->asked != kCapNothing;         /* it was not seen in time */
    c->asked = kCapNothing;
    if (cap) {
        if (c->byHand || shown <= cap + 5) return kCapNothing;
        if (c->before && !again) { c->byHand = true; c->before = 0; return kCapNothing; }       /* it was down already, and is up again */
        if (c->tries == kCapTries) return kCapNothing;
        c->before = shown;
        c->asked = kCapLower;
    } else {
        if (!c->before) return kCapNothing;
        if (!cap_is(shown, 90)) { c->before = 0; return kCapNothing; }
        if (c->tries == kCapTries) return kCapNothing;
        c->asked = kCapBack;
    }
    ++c->tries;
    c->at = now;
    return c->asked;
}

/* When to look again although nothing was heard, 0: not at all. */
static inline uint64_t capper_due(const Capper *c) { return c->asked ? c->at + kCapSeenWithin : 0; }

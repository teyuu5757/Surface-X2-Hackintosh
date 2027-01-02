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
enum { kCapSeenWithin = 4000, kCapDark = 60000, kCapTries = 3 };        /* ms; so often in a row, then not before the limit is another one */

typedef struct {
    int cap;                /* the limit that was heard last */
    int before;             /* the rate that was taken down, 0: none was */
    int asked;              /* what was asked for and is not seen yet: kCapLower or kCapBack */
    int tries;
    bool byHand;            /* somebody has chosen another mode since */
    uint64_t at;
    uint64_t retry;         /* the screen or its limit could not be read */
} Capper;

static inline bool cap_is(int hz, int cap) { return hz > cap - 5 && hz < cap + 5; }

/* A synchronous change can call back before the request returns. */
static inline void capper_seen(Capper *c, int shown, bool refused)
{
    if (refused && c->asked == kCapLower) c->before = 0;
    if (shown <= 0) return;
    if (c->asked == kCapLower && cap_is(shown, 90)) c->asked = kCapNothing;
    if (c->asked == kCapBack && !cap_is(shown, 90)) { c->asked = kCapNothing; c->before = 0; }
    if (cap_is(shown, 60)) { c->asked = kCapNothing; c->before = 0; }
    if (c->cap && !c->before && shown <= c->cap + 5) c->byHand = true;
}

/* CAP is the limit (-1 if unknown), SHOWN the rate of the mode now. Returns what to ask for. */
static inline int capper_step(Capper *c, int cap, int shown, uint64_t now)
{
    if (cap >= 0 && cap != c->cap) { c->cap = cap; c->tries = 0; c->byHand = false; }
    capper_seen(c, shown, false);
    c->retry = 0;
    if (cap < 0 || shown <= 0) {
        /* A screen that is dark says so itself when it is lit again; the long look is for one that does not. */
        if (cap || c->before || c->asked) c->retry = now + (cap < 0 || c->asked ? kCapSeenWithin : kCapDark);
        return kCapNothing;
    }
    if (c->asked && now - c->at < kCapSeenWithin) return kCapNothing;
    const bool again = c->asked != kCapNothing;         /* it was not seen in time */
    c->asked = kCapNothing;
    if (cap) {
        if (c->byHand || shown <= cap + 5) return kCapNothing;
        if ((c->before && !again) || c->tries == kCapTries) { c->byHand = true; c->before = 0; return kCapNothing; }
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
static inline uint64_t capper_due(const Capper *c) { return c->retry ? c->retry : c->asked ? c->at + kCapSeenWithin : 0; }

/* SPDX-License-Identifier: MIT
 * When the picture is turned. The kernel's driver says which edge of the panel is up, once that has held for a while (drivers/sensors/Posture.h);
 * this decides what follows from it. An edge is followed once: whoever turns the picture by hand (System Settings, the finger in the corner)
 * keeps it until the machine is held in another way. What was asked for has to be seen, or it is asked for again, ever more rarely. The rules are
 * those of yzddmr6/onepluspad-2pro-macos (7e6ee045, Sm8750Rotate/AutoRotate.h) without the keyboard cover.
 *
 * Degrees are CGDisplayRotation's: clockwise, 90 when the panel's left edge is up. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { kEdgeNone = -1, kEdgeTop, kEdgeLeft, kEdgeBottom, kEdgeRight };
enum { kSeenWithin = 2000, kFirstWait = 2000, kLongestWait = 60000 };   /* ms */

typedef struct {
    int map[4];             /* the degrees for each edge */
    int followed;           /* the edge that is settled: followed, or up when somebody else turned the picture */
    int shown;              /* degrees, -1 before the first look */
    int asked, askedFor;    /* degrees that are not seen yet, -1: none; and the edge they are for */
    int failed;             /* the edge that did not work */
    uint32_t wait;
    uint64_t at, next;
} Turner;

static inline bool turner_angle(int degrees) { return degrees == 0 || degrees == 90 || degrees == 180 || degrees == 270; }

static inline void turner_begin(Turner *t)
{
    *t = (Turner){{0, 90, 180, 270}, kEdgeNone, -1, -1, kEdgeNone, kEdgeNone, 0, 0, 0};
}

/* EDGE is up and SHOWN degrees are on the screen. Returns the degrees to ask for now, or -1. */
static inline int turner_step(Turner *t, int edge, int shown, bool locked, uint64_t now)
{
    if (!turner_angle(shown)) return -1;
    if (shown != t->shown) {
        if (t->asked == shown) { t->followed = t->askedFor; t->wait = 0; }
        else if (t->shown >= 0) t->followed = edge;
        t->asked = -1;
        t->shown = shown;
    }
    if (t->asked >= 0) {
        if (now - t->at < kSeenWithin) return -1;
        t->asked = -1;
        t->failed = t->askedFor;
        t->wait = !t->wait ? kFirstWait : t->wait < kLongestWait / 2 ? 2 * t->wait : kLongestWait;
        t->next = now + t->wait;
    }
    if (edge < kEdgeTop || edge > kEdgeRight || locked || edge == t->followed) return -1;
    if (edge != t->failed) { t->wait = 0; t->failed = kEdgeNone; }
    if (t->map[edge] == shown) { t->followed = edge; t->wait = 0; return -1; }
    if (t->wait && now < t->next) return -1;
    t->asked = t->map[edge];
    t->askedFor = edge;
    t->at = now;
    return t->asked;
}

/* When to look again although nothing was heard, 0: not at all. */
static inline uint64_t turner_due(const Turner *t, int edge, bool locked)
{
    if (t->asked >= 0) return t->at + kSeenWithin;
    return t->wait && edge >= 0 && !locked && edge != t->followed ? t->next : 0;
}

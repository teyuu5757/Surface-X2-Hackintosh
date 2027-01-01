// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// When the picture is turned (userspace/rotation/Turner.h), against a WindowServer made here.
#undef NDEBUG
#include "../../userspace/rotation/Turner.h"
#include <assert.h>
#include <stdio.h>

static struct { int shown, coming; uint64_t at, takes; bool deaf; unsigned asked; } w;
static uint64_t now;
static Turner t;
static bool locked;

// As the agent does it: a look after every change, and when one is due. FOR ms with this edge up.
static void hold(int edge, unsigned ms)
{
    const uint64_t end = now + ms;
    bool look = true;
    for (; now < end; now += 10) {
        if (w.coming >= 0 && now >= w.at) { w.shown = w.coming; w.coming = -1; look = true; }
        const uint64_t due = turner_due(&t, edge, locked);
        if (!look && !(due && now >= due)) continue;
        look = false;
        const int to = turner_step(&t, edge, w.shown, locked, now);
        if (to < 0) continue;
        assert(turner_angle(to));
        ++w.asked;
        if (!w.deaf) { w.coming = to; w.at = now + w.takes; }
    }
}

int main(void)
{
    static const int angle[] = {0, 90, 180, 270};
    w.coming = -1;
    w.takes = 300;
    turner_begin(&t);
    // Nothing is known yet, then as it stands anyway: nothing is asked.
    hold(kEdgeNone, 5000);
    hold(kEdgeTop, 5000);
    assert(!w.asked);
    for (unsigned i = 1; i < 20; ++i) { hold(i * 3 % 4, 1000); assert(w.shown == angle[i * 3 % 4] && w.asked == i); }
    hold(kEdgeNone, 5000);                              // laid flat
    assert(w.shown == angle[19 * 3 % 4] && w.asked == 19);
    hold(kEdgeTop, 1000);

    // Turned by hand: it stays, whatever time passes, until another edge is up.
    w.shown = 180;
    hold(kEdgeTop, 100000);
    assert(w.shown == 180);
    hold(kEdgeLeft, 1000);
    assert(w.shown == 90);
    hold(kEdgeTop, 1000);
    assert(w.shown == 0);

    // Locked: nothing. Then what is up.
    unsigned was = w.asked;
    locked = true;
    hold(kEdgeRight, 5000);
    assert(!w.shown && w.asked == was);
    locked = false;
    hold(kEdgeRight, 1000);
    assert(w.shown == 270);

    // Turned by hand while it was locked and held another way: that counts, also after unlocking.
    locked = true;
    hold(kEdgeLeft, 1000);
    w.shown = 180;
    hold(kEdgeLeft, 1000);
    locked = false;
    hold(kEdgeLeft, 5000);
    assert(w.shown == 180);
    hold(kEdgeRight, 1000);
    assert(w.shown == 270);

    // It turns while the last one is still coming.
    w.takes = 1500;
    hold(kEdgeTop, 500);
    hold(kEdgeLeft, 5000);
    assert(w.shown == 90);
    w.takes = 300;

    // WindowServer does nothing: asked ever more rarely; another edge is asked for at once.
    w.deaf = true;
    was = w.asked;
    hold(kEdgeBottom, 600000);
    assert(w.shown == 90 && w.asked - was >= 8 && w.asked - was <= 16);
    was = w.asked;
    hold(kEdgeTop, 1000);
    assert(w.asked == was + 1);
    w.deaf = false;
    hold(kEdgeTop, 5000);
    assert(!w.shown);
    was = w.asked;
    hold(kEdgeLeft, 1000);
    assert(w.shown == 90 && w.asked == was + 1);

    // The picture already stands on its side when the agent begins, and another order of the angles.
    turner_begin(&t);
    t.map[kEdgeLeft] = 270;
    t.map[kEdgeRight] = 90;
    hold(kEdgeLeft, 1000);
    assert(w.shown == 270);
    puts("PASS");
}

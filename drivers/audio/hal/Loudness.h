/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
 * 27.3-0.1.14. Makes quiet music loud on two small speakers without ever going beyond what they get anyway: the lowest tones, which they cannot
 * play and only move for, are taken out; everything else is raised; and whatever would then be too much is turned down smoothly, 5 ms before
 * it comes. Windows has Dolby's software for this; this is only the plain textbook way (a second-order high-pass, and a limiter that looks
 * ahead: the smallest gain within the window, averaged over the same window, never lets a peak through).
 *
 * For the sound service's real-time thread: no memory, no lock, no call. */
#pragma once
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

enum { kAhead = 240 };                          /* frames, 5 ms */
#define LOUD_LIFT 3.981072f                     /* 12 dB */
#define LOUD_CEILING 0.944061f                  /* -0.5 dB */

typedef struct {
    float b0, b1, b2, a1, a2, x[2][2], y[2][2]; /* the high-pass, and what it remembers of each side */
    float volume;                               /* follows the wanted one within some milliseconds */
    float late[kAhead][2];                      /* the frames that wait */
    float low[kAhead];                          /* candidates for the smallest gain in the window, rising */
    uint64_t lowAt[kAhead];
    uint32_t first, count;
    float held, past[kAhead];                   /* the gain with its slow return, and its last values */
    double sum;
    uint64_t at;                                /* frames so far. 64 bits: kAhead does not go into 2^32, and a day of sound has more */
} Loudness;

static inline void loudness_reset(Loudness *l)
{
    const double w = 2 * 3.14159265358979 * 120 / 48000, c = cos(w), alpha = sin(w) / (2 * 0.70710678), a0 = 1 + alpha;
    memset(l, 0, sizeof(*l));
    l->b0 = l->b2 = (float)((1 + c) / 2 / a0);
    l->b1 = (float)(-(1 + c) / a0);
    l->a1 = (float)(-2 * c / a0);
    l->a2 = (float)((1 - alpha) / a0);
    l->held = 1;
    for (unsigned i = 0; i < kAhead; ++i) l->past[i] = 1;
    l->sum = kAhead;
}

/* FRAMES of two sides, in place; what comes out was put in kAhead frames ago. VOLUME: from 0 to 1. */
static inline void loudness_run(Loudness *l, float *pcm, uint32_t frames, float volume)
{
    for (uint32_t i = 0; i < frames; ++i, ++l->at) {
        const uint32_t slot = (uint32_t)(l->at % kAhead);
        float peak = 0, now[2];
        l->volume += (volume - l->volume) * 0.004f;
        for (unsigned s = 0; s < 2; ++s) {
            float in = pcm[2 * i + s];
            if (!(in > -8.0f && in < 8.0f)) in = 0; /* also what is no number */
            const float out = l->b0 * in + l->b1 * l->x[s][0] + l->b2 * l->x[s][1] - l->a1 * l->y[s][0] - l->a2 * l->y[s][1];
            l->x[s][1] = l->x[s][0]; l->x[s][0] = in;
            l->y[s][1] = l->y[s][0]; l->y[s][0] = fabsf(out) < 1e-15f ? 0 : out;
            now[s] = out * l->volume * LOUD_LIFT;
            if (fabsf(now[s]) > peak) peak = fabsf(now[s]);
        }
        const float need = peak > LOUD_CEILING ? LOUD_CEILING / peak : 1;
        /* The smallest of the last kAhead: a queue in which each is smaller than all that came before and are still in it. */
        if (l->count && l->at - l->lowAt[l->first] >= kAhead) { l->first = (l->first + 1) % kAhead; --l->count; }
        while (l->count && l->low[(l->first + l->count - 1) % kAhead] >= need) --l->count;
        const uint32_t end = (l->first + l->count++) % kAhead;
        l->low[end] = need;
        l->lowAt[end] = l->at;
        /* Down at once, up again within a fifth of a second. */
        const float smallest = l->low[l->first], back = l->held + (1 - l->held) * 0.00015f;
        l->held = smallest < back ? smallest : back;
        l->sum += l->held - l->past[slot];
        l->past[slot] = l->held;
        const float gain = (float)(l->sum / kAhead);
        for (unsigned s = 0; s < 2; ++s) {
            const float v = l->late[slot][s] * gain;
            l->late[slot][s] = now[s];
            pcm[2 * i + s] = v > LOUD_CEILING ? LOUD_CEILING : v < -LOUD_CEILING ? -LOUD_CEILING : v;
        }
    }
}

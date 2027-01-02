/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
 * 27.3-1.2.0. What small speakers need besides Loudness.h: an equaliser, a limiter of its own for the low, the middle and the high tones, and samples that are rounded instead of cut off.
 * Textbook methods only (second-order sections after the usual bilinear formulas, Linkwitz-Riley crossovers of the fourth order, triangular dither).
 *
 * With one limiter for everything a drum turns the voices down with it, and louder music sits in it all the time. Here each of three bands is turned down by itself, 5 ms before it is too much, and only
 * what is still too much in the sum goes to one that turns down all. The bands add up to what came in: the crossovers change the phase, never the level.
 *
 * Which parts work is said by the driver (debug.surface_voice, VoiceBits in AudioAbi.h), also while something plays. With none of them nothing in here runs, and it sounds as before.
 * THE EQUALISER IS EMPTY and the bands' ceilings are a beginning: both wait for the measurement of the speakers. The high-pass is that of Loudness.h, which protects them.
 *
 * For the sound service's real-time thread: no memory, no lock, no call. Both sides are worked on at once. */
#pragma once
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "Loudness.h"

typedef double Pair __attribute__((vector_size(16)));           /* left, right */
typedef struct { Pair b0, b1, b2, a1, a2, x1, x2; } Section;    /* transposed form II */
enum SectionKind { SectionLow, SectionHigh, SectionAll, SectionPeak, SectionLowShelf, SectionHighShelf };
static inline Pair section_run(Section *s, Pair in)
{
    const Pair out = s->b0 * in + s->x1;
    s->x1 = s->b1 * in - s->a1 * out + s->x2;
    s->x2 = s->b2 * in - s->a2 * out;
    return out;
}
/* For one side or both (SIDES: 1 left, 2 right). GAIN in dB, for the last three. */
static inline void section_set(Section *s, unsigned sides, enum SectionKind kind, double hz, double q, double gain)
{
    const double w = 2 * 3.14159265358979 * hz / 48000, c = cos(w), al = sin(w) / (2 * q), a = pow(10, gain / 40), r = 2 * sqrt(a) * al;
    double b0, b1, b2, a0 = 1 + al, a1 = -2 * c, a2 = 1 - al;
    switch (kind) {
    case SectionLow: b0 = b2 = (1 - c) / 2; b1 = 1 - c; break;
    case SectionHigh: b0 = b2 = (1 + c) / 2; b1 = -1 - c; break;
    case SectionAll: b0 = a2; b1 = a1; b2 = a0; break;
    case SectionPeak: b0 = 1 + al * a; b1 = a1; b2 = 1 - al * a; a0 = 1 + al / a; a2 = 1 - al / a; break;
    case SectionLowShelf:
        b0 = a * (a + 1 - (a - 1) * c + r); b1 = 2 * a * (a - 1 - (a + 1) * c); b2 = a * (a + 1 - (a - 1) * c - r);
        a0 = a + 1 + (a - 1) * c + r; a1 = -2 * (a - 1 + (a + 1) * c); a2 = a + 1 + (a - 1) * c - r; break;
    default:
        b0 = a * (a + 1 + (a - 1) * c + r); b1 = -2 * a * (a - 1 + (a + 1) * c); b2 = a * (a + 1 + (a - 1) * c - r);
        a0 = a + 1 - (a - 1) * c + r; a1 = 2 * (a - 1 - (a + 1) * c); a2 = a + 1 - (a - 1) * c - r;
    }
    for (unsigned i = 0; i < 2; ++i) if (sides >> i & 1) { s->b0[i] = b0 / a0; s->b1[i] = b1 / a0; s->b2[i] = b2 / a0; s->a1[i] = a1 / a0; s->a2[i] = a2 / a0; }
}

/* The gain that keeps everything of the next kAhead frames under a ceiling: the smallest needed in the window, averaged over the same window (Loudness.h). */
typedef struct {
    float low[kAhead], past[kAhead], held, back;
    uint32_t lowAt[kAhead], first, count;
    double sum;
    Pair late[kAhead];
} Guard;
static inline void guard_reset(Guard *g, float back)
{
    memset(g, 0, sizeof(*g));
    g->held = 1; g->sum = kAhead; g->back = back;
    for (unsigned i = 0; i < kAhead; ++i) g->past[i] = 1;
}
static inline Pair guard_run(Guard *g, uint32_t at, Pair in, double ceiling)
{
    const uint32_t slot = at % kAhead;
    const double l = fabs(in[0]), r = fabs(in[1]), peak = l > r ? l : r;
    const float need = peak > ceiling ? (float)(ceiling / peak) : 1;
    if (g->count && at - g->lowAt[g->first] >= kAhead) { g->first = (g->first + 1) % kAhead; --g->count; }
    while (g->count && g->low[(g->first + g->count - 1) % kAhead] >= need) --g->count;
    const uint32_t end = (g->first + g->count++) % kAhead;
    g->low[end] = need; g->lowAt[end] = at;
    const float smallest = g->low[g->first], back = g->held + (1 - g->held) * g->back;
    g->held = smallest < back ? smallest : back;
    g->sum += g->held - g->past[slot];
    g->past[slot] = g->held;
    const double gain = g->sum / kAhead;
    const Pair out = g->late[slot] * gain;
    g->late[slot] = in;
    return out;
}

/* The equaliser of these speakers. EMPTY until they have been measured. Sides: 1 left, 2 right, 3 both. */
typedef struct { uint8_t sides, kind; float hz, q, db; } VoiceBend;
enum { kBends = 12, kBands = 3 };
static const VoiceBend voiceBends[kBends] = {{0}};
/* Where the bands meet, what each may have of full scale, and how fast it comes back (a part of the way for each frame: 0.3, 0.15 and 0.08 s). */
static const double voiceCross[kBands - 1] = {400, 2500};
static const double voiceCeiling[kBands] = {0.5, 0.63, 0.5};
static const float voiceBack[kBands] = {0.00007f, 0.00014f, 0.00026f};

typedef struct {
    Section high, bend[kBends], low1[2], high1[2], all2, low2[2], high2[2];
    unsigned bends;
    Guard band[kBands], all;
    double volume;
    uint32_t at, noise;
    unsigned parts;                     /* that work now */
    uint32_t fade;                      /* frames since they have changed */
} Voice;
enum { kFade = 480 };

static inline void voice_reset(Voice *v)
{
    memset(v, 0, sizeof(*v));
    v->noise = 0x9e3779b9u;
    section_set(&v->high, 3, SectionHigh, 120, 0.70710678, 0);                  /* as in Loudness.h */
    for (unsigned i = 0; i < kBends; ++i) if (voiceBends[i].sides) {
        Section *s = &v->bend[v->bends++];
        s->b0 = (Pair){1, 1};
        section_set(s, voiceBends[i].sides, (enum SectionKind)voiceBends[i].kind, voiceBends[i].hz, voiceBends[i].q, voiceBends[i].db);
    }
    for (unsigned i = 0; i < 2; ++i) {
        section_set(&v->low1[i], 3, SectionLow, voiceCross[0], 0.70710678, 0); section_set(&v->high1[i], 3, SectionHigh, voiceCross[0], 0.70710678, 0);
        section_set(&v->low2[i], 3, SectionLow, voiceCross[1], 0.70710678, 0); section_set(&v->high2[i], 3, SectionHigh, voiceCross[1], 0.70710678, 0);
    }
    section_set(&v->all2, 3, SectionAll, voiceCross[1], 0.70710678, 0);         /* what the second crossover does to the phase of the others */
    for (unsigned i = 0; i < kBands; ++i) guard_reset(&v->band[i], voiceBack[i]);
    guard_reset(&v->all, 0.00015f);
}
/* FRAMES of two sides, in place, instead of loudness_run(). What comes out was put in 2 * kAhead frames ago. */
static inline void voice_run(Voice *v, float *pcm, uint32_t frames, float volume, bool bends, bool bands)
{
    for (uint32_t i = 0; i < frames; ++i, ++v->at) {
        Pair x = {pcm[2 * i], pcm[2 * i + 1]};
        for (unsigned s = 0; s < 2; ++s) if (!(x[s] > -8 && x[s] < 8)) x[s] = 0;
        v->volume += (volume - v->volume) * 0.004;
        x = section_run(&v->high, x + 1e-20);                                    /* never so small that the processor becomes slow */
        for (unsigned k = 0; bends && k < v->bends; ++k) x = section_run(&v->bend[k], x);
        x *= v->volume * LOUD_LIFT;
        const Pair low = section_run(&v->all2, section_run(&v->low1[1], section_run(&v->low1[0], x))), rest = section_run(&v->high1[1], section_run(&v->high1[0], x)),
                   mid = section_run(&v->low2[1], section_run(&v->low2[0], rest)), top = section_run(&v->high2[1], section_run(&v->high2[0], rest));
        x = guard_run(&v->band[0], v->at, low, bands ? voiceCeiling[0] : 1e9) + guard_run(&v->band[1], v->at, mid, bands ? voiceCeiling[1] : 1e9) +
            guard_run(&v->band[2], v->at, top, bands ? voiceCeiling[2] : 1e9);
        x = guard_run(&v->all, v->at, x, LOUD_CEILING);
        for (unsigned s = 0; s < 2; ++s) pcm[2 * i + s] = (float)(x[s] > LOUD_CEILING ? LOUD_CEILING : x[s] < -LOUD_CEILING ? -LOUD_CEILING : x[s]);
    }
}
/* To 16 bits. Cut off, as until now, everything between -1 and 1 becomes 0 and what is quiet is distorted. Rounded after two random parts of a step have been added it is only a hiss of -93 dB. What
 * is silent stays silent. */
static inline int16_t voice_round(Voice *v, float in)
{
    if (!(in > -2 && in < 2) || fabsf(in) < 1e-7f) return 0;
    uint32_t r = v->noise;
    r ^= r << 13; r ^= r >> 17; r ^= r << 5;
    v->noise = r;
    const float y = floorf(in * 32767 + 0.5f + ((float)(r & 0xffff) - (float)(r >> 16)) / 65536);
    return (int16_t)(y > 32767 ? 32767 : y < -32768 ? -32768 : y);
}
/* A change begins with silence in the new way, and comes up within 10 ms. */
static inline bool voice_turn(Voice *v, unsigned parts)
{
    if (v->parts == parts) return false;
    voice_reset(v);
    v->parts = parts;
    return true;
}
static inline void voice_fade(Voice *v, float *pcm, uint32_t frames)
{
    for (uint32_t i = 0; i < frames && v->fade < kFade; ++i, ++v->fade) { const float g = (float)v->fade / kFade; pcm[2 * i] *= g; pcm[2 * i + 1] *= g; }
}

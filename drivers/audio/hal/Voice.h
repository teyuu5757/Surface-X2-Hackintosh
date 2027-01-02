/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
 * 27.3-1.2.0. What small speakers need besides Loudness.h: an equaliser, a limiter of its own for the low, the middle and the high tones, and samples that are rounded instead of cut off.
 * Textbook methods only (second-order sections after the usual bilinear formulas, Linkwitz-Riley crossovers of the fourth order, triangular dither).
 *
 * With one limiter for everything a drum turns the voices down with it, and louder music sits in it all the time. Here each of three bands is turned down by itself, 5 ms before it is too much, and only
 * what is still too much in the sum goes to one that turns down all. The bands add up to what came in: the crossovers change the phase, never the level.
 *
 * Which parts work, and with which values, is said by the driver (debug.surface_voice and debug.surface_voice_values, ../SoundVoice.h), also while something plays. Without any, nothing in here runs and
 * it sounds as before. The values are worked out from a measurement of the speakers (userspace/soundcheck) and looked at as a whole (voice_refuse): one that is not right and none is taken.
 *
 * WHAT KEEPS THE SPEAKERS WHOLE. Nothing tells us how far their cones move. So: the high-pass of Loudness.h at 120 Hz stays in front of everything; the values may lift nothing below 150 Hz and nothing
 * anywhere by more than 6 dB; as soon as they work the bands do, and the low one may have half of full scale at the most, where until now it could have 0.944 of it; and behind the sum is the same
 * last limiter with the same ceiling. tests/audio/test_voice.c holds the low tones against the old way.
 *
 * For the sound service's real-time thread: no memory, no lock, no call. Both sides are worked on at once. */
#pragma once
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "../AudioAbi.h"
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

/* The gain that keeps everything of the next kAhead frames under a ceiling: the smallest needed in the window, averaged over the same window (Loudness.h). The window has one frame more than the delay,
 * so that a peak is still in it when it goes out. */
enum { kWindow = kAhead + 1 };
typedef struct {
    float low[kWindow], past[kAhead], held, back;
    uint64_t lowAt[kWindow];
    uint32_t first, count;
    double sum;
    Pair late[kAhead];
} Guard;
static inline void guard_reset(Guard *g, float back)
{
    memset(g, 0, sizeof(*g));
    g->held = 1; g->sum = kAhead; g->back = back;
    for (unsigned i = 0; i < kAhead; ++i) g->past[i] = 1;
}
static inline Pair guard_run(Guard *g, uint64_t at, Pair in, double ceiling)
{
    const uint32_t slot = (uint32_t)(at % kAhead);
    const double l = fabs(in[0]), r = fabs(in[1]), peak = l > r ? l : r;
    const float need = peak > ceiling ? (float)(ceiling / peak) : 1;
    if (g->count && at - g->lowAt[g->first] >= kWindow) { g->first = (g->first + 1) % kWindow; --g->count; }
    while (g->count && g->low[(g->first + g->count - 1) % kWindow] >= need) --g->count;
    const uint32_t end = (g->first + g->count++) % kWindow;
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

enum { kBands = 3 };
/* Where the bands meet, what each may have of full scale without values, and how fast it comes back (a part of the way for each frame: 0.3, 0.15 and 0.08 s). */
static const double voiceCross[kBands - 1] = {400, 2500};
static const double voiceCeiling[kBands] = {0.5, 0.8, 0.7};
static const float voiceBack[kBands] = {0.00007f, 0.00014f, 0.00026f};

typedef struct {
    Section high, bend[M8VoiceSections], low1[2], high1[2], all2, low2[2], high2[2];
    unsigned bends;
    Guard band[kBands], all;
    Pair side;                          /* polarity and trim */
    double volume, ceiling[kBands];
    uint64_t at;
    uint32_t noise;
    unsigned parts;                     /* that work now: M8VoiceBends and M8VoiceBands */
    uint32_t fade;                      /* how far it has come up, kFade: whole */
} Voice;
enum { kFade = 480 };

static inline void voice_section(Section *s, const M8VoiceSection *of)
{
    static const enum SectionKind kinds[5] = {SectionPeak, SectionLowShelf, SectionPeak, SectionHighShelf, SectionHigh};
    memset(s, 0, sizeof(*s));
    s->b0 = (Pair){1, 1};               /* the other side goes through */
    section_set(s, (unsigned)of->sides, kinds[of->kind], of->hz10 / 10.0, of->q1000 / 1000.0, of->db100 / 100.0);
}
/* What a section does to the power of a tone. C1, C2: cos of its angle and of twice that. */
static inline Pair section_power(const Section *x, double c1, double c2)
{
    return (x->b0 * x->b0 + x->b1 * x->b1 + x->b2 * x->b2 + 2 * c1 * (x->b0 * x->b1 + x->b1 * x->b2) + 2 * c2 * x->b0 * x->b2) / (1 + x->a1 * x->a1 + x->a2 * x->a2 + 2 * c1 * (x->a1 + x->a1 * x->a2) + 2 * c2 * x->a2);
}
/* 0, or why these values are not taken: 1 a number out of its limits, 2 more than 6 dB somewhere, 3 a lift below 150 Hz. */
enum { VoiceFine, VoiceNumber, VoiceLift, VoiceLow, kPlaces = 651 };
static inline unsigned voice_refuse(const M8VoiceValues *of)
{
    const int32_t *c = of->ceiling1000;
    for (unsigned i = 0; i < 2; ++i) if ((of->way[i] != 1 && of->way[i] != -1) || of->trim100[i] < -600 || of->trim100[i] > 0) return VoiceNumber;
    if (of->old100 < -600 || of->old100 > 0 || c[0] < 100 || c[0] > 500 || c[1] < 200 || c[1] > 944 || c[2] < 200 || c[2] > 944 || of->sections < 0 || of->sections > M8VoiceSections) return VoiceNumber;
    Section s[M8VoiceSections];
    unsigned sides[2] = {0, 0};
    for (int32_t i = 0; i < of->sections; ++i) {
        const M8VoiceSection *x = &of->section[i];
        if (x->sides < 1 || x->sides > 3 || x->kind < M8VoiceLowShelf || x->kind > M8VoiceHighPass || x->hz10 < 1000 || x->hz10 > 160000 || x->q1000 < 300 || x->q1000 > 2000 || x->db100 < -1200 ||
            x->db100 > 600 || (x->kind == M8VoiceHighPass && (x->db100 || x->q1000 > 1500)) || (x->db100 > 0 && x->hz10 < 1500)) return VoiceNumber;
        if ((sides[0] += x->sides & 1) > 8 || (sides[1] += x->sides >> 1) > 8) return VoiceNumber;
        voice_section(&s[i], x);
    }
    /* What they do together: 48 times in each octave from 2 Hz on, at both ends, 0 and 24 kHz, at 150 Hz itself, and in the middle of each section. With a Q of 2 at the most and 8 sections nothing
     * rises and falls again between two of these places by more than some hundredths of a dB. */
    for (int32_t k = 0; k < kPlaces + 3 + of->sections; ++k) {
        const double hz = k < kPlaces ? 2 * pow(2, k / 48.0) : k == kPlaces ? 24000 : k == kPlaces + 1 ? 150 : k == kPlaces + 2 ? 0 : of->section[k - kPlaces - 3].hz10 / 10.0;
        const double c1 = cos(2 * 3.14159265358979 * hz / 48000), c2 = 2 * c1 * c1 - 1;
        Pair power = {1, 1};
        for (int32_t i = 0; i < of->sections; ++i) power *= section_power(&s[i], c1, c2);
        const double most = power[0] > power[1] ? power[0] : power[1];
        /* 5.96 and 0.002 dB: between two places it may be a little more, and never more than 6 and 0.01 (6000 sets made to be just at the limit). */
        if (!(most < 3.9446)) return VoiceLift;
        if (hz <= 150 && !(most < 1.0005)) return VoiceLow;
    }
    return VoiceFine;
}
/* OF: values that are fine, or none. */
static inline void voice_reset(Voice *v, const M8VoiceValues *of)
{
    memset(v, 0, sizeof(*v));
    v->noise = 0x9e3779b9u;
    v->side = (Pair){1, 1};
    for (unsigned i = 0; i < kBands; ++i) v->ceiling[i] = of ? of->ceiling1000[i] / 1000.0 : voiceCeiling[i];
    section_set(&v->high, 3, SectionHigh, 120, 0.70710678, 0);                  /* as in Loudness.h */
    for (unsigned i = 0; of && i < 2; ++i) v->side[i] = of->way[i] * pow(10, of->trim100[i] / 2000.0);
    for (int32_t i = 0; of && i < of->sections; ++i) voice_section(&v->bend[v->bends++], &of->section[i]);
    for (unsigned i = 0; i < 2; ++i) {
        section_set(&v->low1[i], 3, SectionLow, voiceCross[0], 0.70710678, 0); section_set(&v->high1[i], 3, SectionHigh, voiceCross[0], 0.70710678, 0);
        section_set(&v->low2[i], 3, SectionLow, voiceCross[1], 0.70710678, 0); section_set(&v->high2[i], 3, SectionHigh, voiceCross[1], 0.70710678, 0);
    }
    section_set(&v->all2, 3, SectionAll, voiceCross[1], 0.70710678, 0);         /* what the second crossover does to the phase of the others */
    for (unsigned i = 0; i < kBands; ++i) guard_reset(&v->band[i], voiceBack[i]);
    guard_reset(&v->all, 0.00015f);
}
/* FRAMES of two sides, in place, instead of loudness_run(), while PARTS has M8VoiceBends or M8VoiceBands. What comes out was put in 2 * kAhead frames ago. */
static inline void voice_run(Voice *v, float *pcm, uint32_t frames, float volume)
{
    const bool bends = v->parts & M8VoiceBends;                                 /* never without the bands' own limits */
    for (uint32_t i = 0; i < frames; ++i, ++v->at) {
        Pair x = {pcm[2 * i], pcm[2 * i + 1]};
        for (unsigned s = 0; s < 2; ++s) if (!(x[s] > -8 && x[s] < 8)) x[s] = 0;
        v->volume += (volume - v->volume) * 0.004;
        x = section_run(&v->high, x + 1e-20);                                    /* never so small that the processor becomes slow */
        for (unsigned k = 0; bends && k < v->bends; ++k) x = section_run(&v->bend[k], x);
        if (bends) x *= v->side;
        x *= v->volume * LOUD_LIFT;
        const Pair low = section_run(&v->all2, section_run(&v->low1[1], section_run(&v->low1[0], x))), rest = section_run(&v->high1[1], section_run(&v->high1[0], x)),
                   mid = section_run(&v->low2[1], section_run(&v->low2[0], rest)), top = section_run(&v->high2[1], section_run(&v->high2[0], rest));
        x = guard_run(&v->band[0], v->at, low, v->ceiling[0]) + guard_run(&v->band[1], v->at, mid, v->ceiling[1]) + guard_run(&v->band[2], v->at, top, v->ceiling[2]);
        x = guard_run(&v->all, v->at, x, LOUD_CEILING);
        for (unsigned s = 0; s < 2; ++s) pcm[2 * i + s] = (float)(x[s] > LOUD_CEILING ? LOUD_CEILING : x[s] < -LOUD_CEILING ? -LOUD_CEILING : x[s]);
    }
}
enum { kTop = (int)(LOUD_CEILING * 32767) };            /* the random parts do not go beyond the ceiling either */
/* To 16 bits. Cut off, as until now, everything between -1 and 1 becomes 0 and what is quiet is distorted. Rounded after two random parts of a step have been added it is only a hiss of -93 dB. What
 * is silent stays silent. */
static inline int16_t voice_round(Voice *v, float in)
{
    if (!(in > -2 && in < 2) || fabsf(in) < 1e-7f) return 0;
    uint32_t r = v->noise;
    r ^= r << 13; r ^= r >> 17; r ^= r << 5;
    v->noise = r;
    const float y = floorf(in * 32767 + 0.5f + ((float)(r & 0xffff) - (float)(r >> 16)) / 65536);
    return (int16_t)(y > kTop ? kTop : y < -kTop ? -kTop : y);
}
/* A change goes through silence: the old way goes down within 10 ms (voice_leave, FADE frames), then the new one begins (voice_turn) and comes up as quickly (voice_fade). */
static inline void voice_turn(Voice *v, unsigned parts, const M8VoiceValues *of)
{
    voice_reset(v, of);
    v->parts = parts;
}
static inline void voice_leave(Voice *v, float *pcm, uint32_t frames)
{
    for (uint32_t i = 0; i < frames; ++i) { if (v->fade) --v->fade; const float g = (float)v->fade / kFade; pcm[2 * i] *= g; pcm[2 * i + 1] *= g; }
}
static inline void voice_fade(Voice *v, float *pcm, uint32_t frames)
{
    for (uint32_t i = 0; i < frames && v->fade < kFade; ++i, ++v->fade) { const float g = (float)v->fade / kFade; pcm[2 * i] *= g; pcm[2 * i + 1] *= g; }
}

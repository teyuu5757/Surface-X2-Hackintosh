/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
 * 27.3-1.2.0. What is played and what is reckoned from the recording. No device in here: SoundCheck.m has those, and tests/userspace/soundcheck_model.c tries this against a room that is made up.
 * fit.py reads the lines that begin with "band", "polarity" and "first sound", and the tones. */
#pragma once
#include <complex.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { Rate = 48000, Left = 1, Right = 2, Turned = 4, Sweep = 0, Low = 1, Tone = 2, Quiet = 3 };
#define LIFT_DB 12.0                                    /* drivers/audio/hal/Loudness.h raises everything by this much, and takes out the lowest tones */
typedef struct { int kind, sides; double level, hz; uint32_t at, frames; } Part;
typedef struct { Part part[96]; unsigned parts, lowsFrom, lows; uint32_t frames; float *play; double volume; } Plan;
typedef struct { const float *pcm; uint32_t frames; } Take;

static const double lows[8] = {163, 197, 241, 293, 359, 439, 541, 661};
static const double tones[10] = {163, 197, 251, 317, 397, 503, 797, 1009, 2503, 4001};
enum { SweepFrames = 6 * Rate, Fft = 1 << 19 };
#define SWEEP_FROM 80.0
#define SWEEP_TO 16000.0

/* What leaves the sound plug-in for the amplifiers, in dB of full scale, is LEVEL; the plug-in's own volume and lift are taken off before. */
static double scale(const Plan *p, double level) { return pow(10, (level - p->volume - LIFT_DB) / 20); }
static double edge(uint32_t i, uint32_t n, uint32_t fade) { const uint32_t k = i < n - 1 - i ? i : n - 1 - i; return k >= fade ? 1 : 0.5 - 0.5 * cos(M_PI * k / fade); }
static double sweep_at(uint32_t i)
{
    const double t = (double)i / Rate, T = (double)SweepFrames / Rate, k = log(SWEEP_TO / SWEEP_FROM);
    return sin(2 * M_PI * SWEEP_FROM * T / k * (exp(t / T * k) - 1)) * edge(i, SweepFrames, 1200);
}
static double lows_at(uint32_t i) { double v = 0; for (unsigned k = 0; k < 8; ++k) v += sin(2 * M_PI * lows[k] * i / Rate + k * k * 0.9); return v; }

static void add(Plan *p, int kind, int sides, double level, double hz, double seconds, double gap)
{
    Part *x = &p->part[p->parts++];
    *x = (Part){kind, sides, level, hz, p->frames, (uint32_t)(seconds * Rate)};
    p->frames += x->frames + (uint32_t)(gap * Rate);
}
/* VOLUME: of the system, in dB. Nothing is louder than -24 dB of full scale for each tone. SHORT: half a minute instead of 80 seconds, with three single tones at each side: for a second look,
 * when an equaliser works. False: the volume is so low that it could not be made up for. */
static bool plan(Plan *p, double volume, bool brief)
{
    memset(p, 0, sizeof(*p));
    p->volume = volume;
    add(p, Quiet, 0, 0, 0, 2, 0);
    add(p, Sweep, Left, -30, 0, 6, 1.6);
    add(p, Sweep, Right, -30, 0, 6, 1.6);
    static const int order[8] = {Left, Right, Left | Right, Left | Right | Turned, Left | Right | Turned, Left | Right, Right, Left};
    p->lowsFrom = p->parts;
    p->lows = brief ? 4 : 8;
    for (unsigned i = 0; i < p->lows; ++i) add(p, Low, order[i], -36, 0, 2.6, 0.35);
    for (unsigned side = Left; side <= Right && !brief; ++side) for (unsigned k = 0; k < 10; ++k) for (unsigned loud = 0; loud < 2; ++loud) add(p, Tone, (int)side, loud ? -24 : -34, tones[k], 0.75, 0.2);
    for (unsigned side = Left; side <= Right && brief; ++side) for (unsigned k = 5; k < 9; ++k) if (k != 6) add(p, Tone, (int)side, -24, tones[k], 0.75, 0.2);
    add(p, Quiet, 0, 0, 0, 0.5, 0);
    if (!(p->play = calloc(p->frames, 2 * sizeof(float)))) return false;
    float top = 0;
    for (unsigned n = 0; n < p->parts; ++n) {
        const Part *x = &p->part[n];
        if (x->kind == Quiet) continue;
        const double a = scale(p, x->level);
        for (uint32_t i = 0; i < x->frames; ++i) {
            const double v = a * (x->kind == Sweep ? sweep_at(i) : edge(i, x->frames, 1200) * (x->kind == Low ? lows_at(i) : sin(2 * M_PI * x->hz * i / Rate)));
            float *to = p->play + 2 * (x->at + i);
            if (x->sides & Left) to[0] = (float)v;
            if (x->sides & Right) to[1] = (float)(x->sides & Turned ? -v : v);
            if (fabs(v) > top) top = (float)fabs(v);
        }
    }
    return top < 1;
}

/* The plug-in's high-pass (120 Hz, second order), as it is in Loudness.h. */
static double highpass(double hz)
{
    const double w = 2 * M_PI * 120 / Rate, c = cos(w), q = sin(w) / (2 * 0.70710678), a0 = 1 + q, b0 = (1 + c) / 2 / a0;
    const double complex z = cexp(-I * 2 * M_PI * hz / Rate);
    return cabs((b0 - 2 * b0 * z + b0 * z * z) / (1 - 2 * c / a0 * z + (1 - q) / a0 * z * z));
}
static void fft(double complex *x, unsigned n, int sign)
{
    for (unsigned i = 1, j = 0; i < n; ++i) {
        unsigned bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j |= bit;
        if (i < j) { const double complex t = x[i]; x[i] = x[j]; x[j] = t; }
    }
    for (unsigned len = 2; len <= n; len <<= 1) {
        double complex *w = malloc(len / 2 * sizeof(*w));
        for (unsigned k = 0; k < len / 2; ++k) w[k] = cexp(sign * 2 * M_PI * I * k / len);
        for (unsigned i = 0; i < n; i += len) for (unsigned k = 0; k < len / 2; ++k) {
            const double complex a = x[i + k], b = x[i + k + len / 2] * w[k];
            x[i + k] = a + b; x[i + k + len / 2] = a - b;
        }
        free(w);
    }
}
/* One tone in the recording, as amplitude and phase; the phase is that at frame 0 of the recording. */
static double complex tone(const Take *t, unsigned mic, int64_t from, uint32_t frames, double hz)
{
    double complex sum = 0; double all = 0;
    for (uint32_t i = 0; i < frames; ++i) {
        const int64_t at = from + i;
        if (at < 0 || at >= t->frames) continue;
        const double w = 0.5 - 0.5 * cos(2 * M_PI * (i + 0.5) / frames);
        sum += w * t->pcm[2 * at + mic] * cexp(-I * 2 * M_PI * fmod(hz * (double)at, Rate) / Rate); all += w;
    }
    return all > 0 ? 2 * sum / all : 0;
}
static double db(double amplitude) { return 20 * log10(amplitude + 1e-12); }

typedef struct { double complex *h; double delay, peak, floor; } Response;
/* Recording against sweep, in the time domain: what comes back of an impulse, of which the first 0.15 s count. The later part of it is the noise. */
static Response respond(const Plan *p, const Take *t, const Part *x, unsigned mic, bool noise, int64_t known)
{
    Response r = {malloc(Fft * sizeof(double complex)), 0, 0, 0};
    double complex *y = r.h, *s = calloc(Fft, sizeof(*s));
    for (unsigned i = 0; i < Fft; ++i) { const int64_t at = (int64_t)x->at + i; y[i] = i < x->frames + Rate * 3 / 2 && at < t->frames ? t->pcm[2 * at + mic] : 0; }
    for (unsigned i = 0; i < x->frames; ++i) s[i] = sweep_at(i) * pow(10, x->level / 20);
    fft(y, Fft, -1); fft(s, Fft, -1);
    for (unsigned k = 0; k < Fft; ++k) {
        const double hz = (k <= Fft / 2 ? k : Fft - k) * (double)Rate / Fft;
        y[k] = hz >= SWEEP_FROM && hz <= SWEEP_TO ? y[k] / s[k] : 0;
    }
    fft(y, Fft, 1);
    unsigned top = 0;
    for (unsigned i = 1; i < Rate * 3 / 2; ++i) if (fabs(creal(y[i])) > fabs(creal(y[top]))) top = i;
    r.delay = top; r.peak = creal(y[top]) / Fft;
    const int64_t from = (known >= 0 ? known : (int64_t)top) + (noise ? Rate * 6 / 10 : 0) - 240;
    for (unsigned i = 0; i < Fft; ++i) s[i] = 0;
    for (int i = 0; i < 7440; ++i) {
        const double w = i < 240 ? 0.5 - 0.5 * cos(M_PI * i / 240) : i > 5040 ? 0.5 + 0.5 * cos(M_PI * (i - 5040) / 2400) : 1;
        const int64_t at = (from + i + Fft) % Fft;
        s[at] = y[at] * w / Fft;
    }
    memcpy(y, s, Fft * sizeof(*s));
    free(s);
    fft(y, Fft, -1);
    (void)p;
    return r;
}
/* The same eight tones twice: by how many frames the second time is out of step with the first. */
static int lost(const Plan *p, const Take *t, const Part *a, const Part *b, int64_t lag, unsigned mic)
{
    double complex turn[8]; double best = -1; int at = 0;
    (void)p;
    for (unsigned k = 0; k < 8; ++k) {
        const double complex x = tone(t, mic, (int64_t)a->at + lag + Rate / 2, 2 * Rate, lows[k]), y = tone(t, mic, (int64_t)b->at + lag + Rate / 2, 2 * Rate, lows[k]);
        const double complex z = y * conj(x) * cexp(2 * M_PI * I * fmod(lows[k] * ((double)b->at - a->at), Rate) / Rate);
        turn[k] = cabs(z) > 0 ? z / sqrt(cabs(z)) : 0;
    }
    for (int n = -4800; n <= 4800; ++n) {
        double sum = 0;
        for (unsigned k = 0; k < 8; ++k) sum += creal(turn[k] * cexp(-2 * M_PI * I * lows[k] * n / Rate));
        if (sum > best) { best = sum; at = n; }
    }
    return at;
}
/* The mean power from HZ / HALF to HZ * HALF. */
static double band(const double complex *h, double hz, double half)
{
    const unsigned a = (unsigned)(hz / half * Fft / Rate), b = (unsigned)(hz * half * Fft / Rate);
    double e = 0;
    for (unsigned k = a; k <= b; ++k) e += creal(h[k] * conj(h[k]));
    return e / (b - a + 1);
}
static void report(const Plan *p, const Take *t, FILE *out)
{
    /* Where the recording stands against what was played: the same for all parts, if nothing got lost. */
    Response r[2][2], n[2][2];
    for (unsigned s = 0; s < 2; ++s) for (unsigned m = 0; m < 2; ++m) r[s][m] = respond(p, t, &p->part[1 + s], m, false, -1);
    const int64_t lag = (int64_t)((r[0][0].delay + r[0][1].delay + r[1][0].delay + r[1][1].delay) / 4);
    for (unsigned s = 0; s < 2; ++s) for (unsigned m = 0; m < 2; ++m) n[s][m] = respond(p, t, &p->part[1 + s], m, true, (int64_t)r[s][m].delay);
    fprintf(out, "first sound after frames: left %.0f %.0f  right %.0f %.0f (microphone 0, 1)   impulse %+.4f %+.4f  %+.4f %+.4f\n", r[0][0].delay, r[0][1].delay, r[1][0].delay, r[1][1].delay,
            r[0][0].peak, r[0][1].peak, r[1][0].peak, r[1][1].peak);
    for (unsigned m = 0; m < 2; ++m) {
        double e = 0, mean = 0; const Part *q = &p->part[0];
        for (uint32_t i = Rate / 2; i < q->frames; ++i) mean += t->pcm[2 * (q->at + i) + m];
        mean /= q->frames - Rate / 2;
        for (uint32_t i = Rate / 2; i < q->frames; ++i) { const double v = t->pcm[2 * (q->at + i) + m] - mean; e += v * v; }
        fprintf(out, "room without a tone, microphone %u: %.1f dB\n", m, 10 * log10(e / (q->frames - Rate / 2) + 1e-15));
    }
    /* Polarity. Both together are louder than one where they move alike, and quieter where they do not: +1 all alike, -1 all against each other. */
    fprintf(out, "POLARITY (dB in the recording; alike: +1 they move alike, -1 against each other)\n    Hz  mic   left  right   both  turned  alike   the same again\n");
    double votes = 0, weight = 0;
    for (unsigned k = 0; k < 8; ++k) for (unsigned m = 0; m < 2; ++m) {
        double e[4] = {0}, first[4] = {0}, diff = 0;
        for (unsigned i = 0; i < p->lows; ++i) {
            const Part *x = &p->part[p->lowsFrom + i];
            const unsigned what = x->sides & Turned ? 3 : (unsigned)x->sides - 1;
            const int64_t from = (int64_t)x->at + lag + Rate / 2;
            const double a = cabs(tone(t, m, from, 2 * Rate, lows[k]));
            e[what] += a * a * 4 / p->lows;
            if (i < 4) first[what] = a; else if (fabs(db(a) - db(first[what])) > diff) diff = fabs(db(a) - db(first[what]));
        }
        const double alike = (e[2] - e[3]) / (2 * (e[0] + e[1]) + 1e-20);
        if (lows[k] < 450) { votes += alike * sqrt(e[0] + e[1]); weight += sqrt(e[0] + e[1]); }
        fprintf(out, "%6.0f   %u  %6.1f %6.1f %6.1f %6.1f  %+5.2f   within %4.1f dB\n", lows[k], m, 10 * log10(e[0] + 1e-15), 10 * log10(e[1] + 1e-15), 10 * log10(e[2] + 1e-15), 10 * log10(e[3] + 1e-15), alike, diff);
    }
    votes /= weight + 1e-20;
    double cross = 0, power = 0;
    for (unsigned m = 0; m < 2; ++m) for (unsigned k = 150 * (Fft / 1000) / (Rate / 1000); k < 450 * (Fft / 1000) / (Rate / 1000); ++k) {
        const double complex a = r[0][m].h[k], b = r[1][m].h[k];
        cross += creal(a * conj(b)); power += cabs(a) * cabs(b);
    }
    fprintf(out, "polarity: %+.2f from the tones below 450 Hz, %+.2f from the sweeps, 150 to 450 Hz: %s\n", votes, cross / (power + 1e-20),
            votes > 0.3 && cross > 0 ? "THE TWO MOVE ALIKE" : votes < -0.3 && cross < 0 ? "ONE IS REVERSED" : "NOT CLEAR");
    if (p->lows == 8) fprintf(out, "frames lost (+) or too many (-) between the first and the second time: both turned %d, both %d, right %d, left %d\n", lost(p, t, &p->part[p->lowsFrom + 3], &p->part[p->lowsFrom + 4], lag, 0),
            lost(p, t, &p->part[p->lowsFrom + 2], &p->part[p->lowsFrom + 5], lag, 0), lost(p, t, &p->part[p->lowsFrom + 1], &p->part[p->lowsFrom + 6], lag, 0), lost(p, t, &p->part[p->lowsFrom + 0], &p->part[p->lowsFrom + 7], lag, 0));
    /* How loud each tone is. */
    static const double thirds[23] = {100, 125, 160, 200, 250, 315, 400, 500, 630, 800, 1000, 1250, 1600, 2000, 2500, 3150, 4000, 5000, 6300, 8000, 10000, 12500, 14000};
    fprintf(out, "RESPONSE (dB, speaker, room and microphone; the plug-in's high-pass taken off; n: how far above the noise)\n    Hz   left m0   m1    n   right m0   m1    n   high-pass\n");
    double mid = 0, low = 0; unsigned mids = 0, lowsN = 0;
    for (unsigned k = 0; k < 23; ++k) {
        const double hz = thirds[k], off = db(highpass(hz));
        double v[2][2], sn[2] = {999, 999};
        for (unsigned s = 0; s < 2; ++s) for (unsigned m = 0; m < 2; ++m) {
            v[s][m] = 10 * log10(band(r[s][m].h, hz, 1.122462) + 1e-15);
            const double above = v[s][m] - 10 * log10(band(n[s][m].h, hz, 1.122462) + 1e-15);
            if (above < sn[s]) sn[s] = above;
            v[s][m] -= off;
        }
        const double mean = (v[0][0] + v[0][1] + v[1][0] + v[1][1]) / 4;
        if (hz >= 1000 && hz <= 4000) { mid += mean; ++mids; }
        if (hz >= 160 && hz <= 315) { low += mean; ++lowsN; }
        fprintf(out, "%6.0f  %6.1f %6.1f %5.0f   %6.1f %6.1f %5.0f   %6.1f\n", hz, v[0][0], v[0][1], sn[0], v[1][0], v[1][1], sn[1], off);
    }
    fprintf(out, "160 to 315 Hz against 1 to 4 kHz: %.1f dB\n", low / lowsN - mid / mids);
    /* For fit.py: in sixths of an octave. */
    for (unsigned s = 0; s < 2; ++s) for (int k = -20; k <= 23; ++k) {
        const double hz = 1000 * pow(2, k / 6.0), off = db(highpass(hz)), a = 10 * log10(band(r[s][0].h, hz, 1.0594631) + 1e-15), b = 10 * log10(band(r[s][1].h, hz, 1.0594631) + 1e-15),
                     na = a - 10 * log10(band(n[s][0].h, hz, 1.0594631) + 1e-15), nb = b - 10 * log10(band(n[s][1].h, hz, 1.0594631) + 1e-15);
        fprintf(out, "band %s %.1f %.2f %.2f %.1f\n", s ? "right" : "left", hz, a - off, b - off, na < nb ? na : nb);
    }
    /* Clean, and twice as loud for twice as much. */
    fprintf(out, "TONES (microphone 0; harmonics in dB below the tone, < : in the noise; grows: for 10 dB more)\n    Hz  side  level   tone    2nd     3rd    grows\n");
    double before = 0, of = 0;
    for (unsigned i = p->lowsFrom + p->lows; i < p->parts; ++i) {
        const Part *x = &p->part[i];
        if (x->kind != Tone) continue;
        const int64_t from = (int64_t)x->at + lag + Rate / 5;
        const uint32_t len = Rate / 2;
        const double a = cabs(tone(t, 0, from, len, x->hz));
        char word[2][16];
        for (unsigned h = 2; h < 4; ++h) {
            const double f = x->hz * h, v = cabs(tone(t, 0, from, len, f));
            double noise = 0;
            for (int d = -4; d <= 4; ++d) if (abs(d) > 1) noise += pow(cabs(tone(t, 0, from, len, f + 9 * d)), 2) / 6;
            snprintf(word[h - 2], sizeof(word[0]), "%s%.1f", v * v < 4 * noise ? "<" : "", db(v * v < 4 * noise ? 2 * sqrt(noise) : v) - db(a));
        }
        const bool loud = x->level > -30;
        fprintf(out, "%6.0f  %s  %5.0f  %6.1f  %6s  %6s", x->hz, x->sides == Left ? "left " : "right", x->level, db(a), word[0], word[1]);
        if (loud && of == x->hz) fprintf(out, "  %5.1f", db(a) - before);
        fprintf(out, "\n");
        before = db(a); of = x->hz;
    }
    for (unsigned s = 0; s < 2; ++s) for (unsigned m = 0; m < 2; ++m) { free(r[s][m].h); free(n[s][m].h); }
}

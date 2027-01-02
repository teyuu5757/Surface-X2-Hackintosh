/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
 * Voice.h: the bands add up to what came in, nothing goes beyond the ceiling, a drum leaves the voice alone, quiet tones survive the 16 bits, and a switch is not heard. */
#include "../../drivers/audio/hal/Voice.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
enum { N = 96000 };
static float pcm[2 * N], other[2 * N];
static Voice v;
static double db(double a) { return 20 * log10(a + 1e-12); }
static double amplitude(const float *x, unsigned from, unsigned n, double hz)
{
    double re = 0, im = 0, all = 0;
    for (unsigned i = 0; i < n; ++i) { const double w = 0.5 - 0.5 * cos(2 * M_PI * (i + 0.5) / n), a = 2 * M_PI * hz * i / 48000; re += w * x[2 * (from + i)] * cos(a); im += w * x[2 * (from + i)] * sin(a); all += w; }
    return 2 * hypot(re, im) / all;
}
static void tone(double hz, double a) { for (unsigned i = 0; i < N; ++i) pcm[2 * i] = pcm[2 * i + 1] = (float)(a * sin(2 * M_PI * hz * i / 48000)); }
static double run(float volume, bool bends, bool bands)
{
    double top = 0;
    voice_reset(&v);
    for (unsigned at = 0, n = 1; at < N; at += n) { n = 1 + (unsigned)rand() % 700; if (n > N - at) n = N - at; voice_run(&v, pcm + 2 * at, n, volume, bends, bands); }
    for (unsigned i = 0; i < 2 * N; ++i) { assert(isfinite(pcm[i])); if (fabsf(pcm[i]) > top) top = fabsf(pcm[i]); }
    assert(top <= LOUD_CEILING);
    return top;
}
/* How much a quiet tone of 3 kHz goes up and down beside a drum, in dB between the 10th and the 90th of a hundred moments. */
static int less(const void *a, const void *b) { const double x = *(const double *)a, y = *(const double *)b; return (x > y) - (x < y); }
static double pumps(const float *x)
{
    double at[150];
    for (unsigned i = 0; i < 150; ++i) at[i] = db(amplitude(x, 20000 + i * 480, 960, 3000));
    qsort(at, 150, sizeof(at[0]), less);
    return at[134] - at[15];
}
int main(void)
{
    static Loudness l;
    srand(3);
    assert(!v.bends);
    voice_reset(&v);
    assert(!v.bends);                                   /* no value without a measurement */
    /* Quiet: as Loudness.h, to a tenth of a dB, at every tone, and with a phase but no echo. */
    static const double hz[14] = {60, 90, 120, 200, 320, 400, 500, 900, 1800, 2500, 3200, 6000, 12000, 18000};
    for (unsigned i = 0; i < 14; ++i) {
        tone(hz[i], 0.004); memcpy(other, pcm, sizeof(pcm));
        loudness_reset(&l); loudness_run(&l, other, N, 1);
        run(1, true, true);
        const double a = db(amplitude(pcm, 48000, 40000, hz[i])), b = db(amplitude(other, 48000, 40000, hz[i]));
        assert(fabs(a - b) < 0.1);
    }
    /* Whatever comes in, also at the crossovers, with everything at full scale; and a pure tone stays pure. */
    for (unsigned i = 0; i < 2 * N; ++i) pcm[i] = (float)((double)rand() / RAND_MAX * 2 - 1);
    run(1, true, true);
    for (unsigned i = 0; i < N; ++i) pcm[2 * i] = pcm[2 * i + 1] = (i / 120) % 2 ? 1 : -1;
    run(1, true, true);
    memset(pcm, 0, sizeof(pcm)); pcm[100] = NAN; pcm[300] = INFINITY; pcm[700] = 1e30f;
    assert(run(1, true, true) < 1e-15);
    for (unsigned i = 0; i < 14; i += 2) {
        tone(hz[i], 1); run(1, true, true);
        const double one = amplitude(pcm, 48000, 40000, hz[i]), three = amplitude(pcm, 48000, 40000, 3 * hz[i]);
        assert(hz[i] * 3 > 23000 || db(three) - db(one) < -50);
    }
    /* A drum at full scale beside a voice: how much the voice is pulled up and down. */
    for (unsigned i = 0; i < N; ++i) {
        const double t = i / 48000.0, beat = exp(-fmod(t, 0.5) * 12);
        pcm[2 * i] = pcm[2 * i + 1] = (float)(0.9 * beat * sin(2 * M_PI * 190 * t) + 0.05 * sin(2 * M_PI * 3000 * t));
    }
    memcpy(other, pcm, sizeof(pcm));
    loudness_reset(&l); loudness_run(&l, other, N, 1);
    run(1, true, true);
    printf("beside a drum a voice moves by %.1f dB with one limiter, by %.1f dB with three bands\n", pumps(other), pumps(pcm));
    assert(pumps(pcm) < pumps(other) / 2);
    /* 16 bits. A tone of half a step is gone when it is cut off, and there when it is rounded with dither; silence stays silence; nothing leaves the range. */
    tone(1000, 0.5 / 32767);
    for (unsigned i = 0; i < 2 * N; ++i) { assert((int16_t)(pcm[i] * 32767) == 0); pcm[i] = (float)voice_round(&v, pcm[i]) / 32767; }
    const double heard = amplitude(pcm, 20000, 70000, 1000) * 32767;
    printf("a tone of half a step: %.2f of a step is left\n", heard);
    assert(heard > 0.45 && heard < 0.55);
    for (unsigned i = 0; i < 1000; ++i) assert(voice_round(&v, 0) == 0 && voice_round(&v, 1.5f) == 32767 && voice_round(&v, -1.5f) == -32768 && voice_round(&v, NAN) == 0);
    double sum = 0;
    for (unsigned i = 0; i < 200000; ++i) { const int d = voice_round(&v, 0.25f); assert(abs(d - 8192) < 3); sum += d; }
    assert(fabs(sum / 200000 - 0.25 * 32767) < 0.02);
    /* Switched to and fro while a tone plays: it comes up from nothing each time, without a jump beyond the tone's own step. */
    tone(500, 0.2);
    voice_reset(&v); loudness_reset(&l); v.fade = kFade;
    float last = 0, worst = 0;
    for (unsigned at = 0; at < N; at += 480) {
        if (voice_turn(&v, at / 9600 % 2 ? 3 : 0)) { loudness_reset(&l); last = 0; }
        if (v.parts) voice_run(&v, pcm + 2 * at, 480, 1, true, true); else loudness_run(&l, pcm + 2 * at, 480, 1);
        voice_fade(&v, pcm + 2 * at, 480);
        for (unsigned i = at; i < at + 480; ++i) { if (fabsf(pcm[2 * i] - last) > worst) worst = fabsf(pcm[2 * i] - last); last = pcm[2 * i]; }
    }
    assert(worst < 0.2 * LOUD_LIFT * 2 * M_PI * 500 / 48000 * 1.1);
    tone(700, 0.9);
    const clock_t from = clock();
    voice_reset(&v); voice_run(&v, pcm, N, 1, true, true);
    printf("%.2f percent of one core\n", (double)(clock() - from) / CLOCKS_PER_SEC / 2 * 100);
    printf("PASS\n");
    return 0;
}

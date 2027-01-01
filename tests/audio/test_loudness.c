/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
 * Loudness.h: louder, never beyond the ceiling, without a jump, and quick enough. */
#include "../../drivers/audio/hal/Loudness.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
enum { N = 96000 };
static float pcm[2 * N];
static double level(unsigned from) { double e = 0; for (unsigned i = from; i < N; ++i) e += pcm[2 * i] * pcm[2 * i]; return 10 * log10(e / (N - from) + 1e-20); }
static void tone(double hz, double a) { for (unsigned i = 0; i < N; ++i) pcm[2 * i] = pcm[2 * i + 1] = (float)(a * sin(2 * M_PI * hz * i / 48000)); }
static double run(float volume)
{
    static Loudness l;
    double top = 0;
    loudness_reset(&l);
    /* In pieces of every size, as the system brings them. */
    for (unsigned at = 0, n = 1; at < N; at += n) { n = 1 + (unsigned)rand() % 700; if (n > N - at) n = N - at; loudness_run(&l, pcm + 2 * at, n, volume); }
    for (unsigned i = 0; i < 2 * N; ++i) { assert(isfinite(pcm[i])); if (fabsf(pcm[i]) > top) top = fabsf(pcm[i]); }
    assert(top <= LOUD_CEILING);
    return top;
}
int main(void)
{
    srand(5);
    /* Quiet tones are 12 dB louder, down to where these speakers begin; what they cannot play goes. */
    for (unsigned i = 0; i < 4; ++i) {
        const double hz[4] = {300, 440, 3000, 12000};
        tone(hz[i], 0.01);
        const double before = level(0);
        run(1);
        assert(fabs(level(24000) - before - 12) < 0.35);
    }
    tone(40, 0.1);
    double before = level(0);
    run(1);
    assert(level(24000) - before < -6);
    /* As loud as it can be: the peaks stay under the ceiling by the gain alone, so a pure tone stays pure. */
    tone(1000, 1);
    assert(run(1) > 0.9);
    double re = 0, im = 0, all = 0;
    for (unsigned i = 48000; i < N; ++i) { const double w = 2 * M_PI * 1000 * i / 48000, v = pcm[2 * i]; re += v * cos(w); im += v * sin(w); all += v * v; }
    const double pure = 2 * (re * re + im * im) / 48000 / 48000, rest = all / 48000 - pure;
    printf("a full tone: %.1f dB of anything else\n", 10 * log10(rest / pure + 1e-20));
    assert(rest < pure * 1e-4);
    /* Something like music: tones with beats on them, peaks at full scale. How much louder, with the same peaks. */
    for (unsigned i = 0; i < N; ++i) {
        const double t = i / 48000.0, beat = exp(-fmod(t, 0.5) * 12);
        const double v = 0.16 * sin(2 * M_PI * 330 * t) + 0.12 * sin(2 * M_PI * 587 * t + 1) + 0.6 * beat * sin(2 * M_PI * 190 * t) + 0.1 * beat * ((double)rand() / RAND_MAX - 0.5);
        pcm[2 * i] = pcm[2 * i + 1] = (float)v;
    }
    before = level(0);
    const double top = run(1);
    printf("with beats: %.1f dB louder, peak %.2f\n", level(0) - before, top);
    assert(level(0) - before > 7);
    /* Noise, single full samples, silence, nonsense, and the volume pulled up and down. */
    for (unsigned i = 0; i < 2 * N; ++i) pcm[i] = (float)((double)rand() / RAND_MAX * 2 - 1);
    run(1);
    memset(pcm, 0, sizeof(pcm));
    for (unsigned i = 1000; i < N; i += 997) pcm[2 * i + i % 2] = i % 3 ? 4 : -4;
    run(1);
    memset(pcm, 0, sizeof(pcm));
    pcm[100] = NAN; pcm[300] = INFINITY; pcm[501] = -INFINITY; pcm[700] = 1e30f;
    assert(run(1) == 0);
    static Loudness l;
    loudness_reset(&l);
    tone(500, 0.2);
    float last = 0;
    for (unsigned at = 0; at < N; at += 512) loudness_run(&l, pcm + 2 * at, at + 512 > N ? N - at : 512, at / 512 % 20 < 10 ? 1 : 0);
    /* The tone itself changes by this much between two frames; the volume's jumps may add a tenth of it. */
    const float own = 0.2f * LOUD_LIFT * 2 * (float)M_PI * 500 / 48000;
    for (unsigned i = 0; i < N; ++i) { assert(fabsf(pcm[2 * i] - last) < own * 1.1f); last = pcm[2 * i]; }
    /* Two seconds of sound in a small part of the time that they last. */
    tone(700, 0.9);
    const clock_t from = clock();
    loudness_reset(&l);
    loudness_run(&l, pcm, N, 1);
    const double took = (double)(clock() - from) / CLOCKS_PER_SEC;
    printf("%.2f percent of one core\n", took / 2 * 100);
    printf("PASS\n");
    return 0;
}

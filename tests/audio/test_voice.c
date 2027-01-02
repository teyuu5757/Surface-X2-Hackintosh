/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
 * Voice.h: the bands add up to what came in, nothing goes beyond the ceiling, a drum leaves the voice alone, quiet tones survive the 16 bits, a switch is not heard; what values are refused, and
 * the low tones against the old way at every place of the slider.
 *   test_voice refuse N N ...      the values as 10 + 5 * sections numbers in the order of M8VoiceValues, without turn and serial: prints what voice_refuse says */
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
static double chain(float volume, unsigned parts, const M8VoiceValues *of)
{
    double top = 0;
    voice_reset(&v, of);
    v.parts = parts;
    for (unsigned at = 0, n = 1; at < N; at += n) { n = 1 + (unsigned)rand() % 700; if (n > N - at) n = N - at; voice_run(&v, pcm + 2 * at, n, volume); }
    for (unsigned i = 0; i < 2 * N; ++i) { assert(isfinite(pcm[i])); if (fabsf(pcm[i]) > top) top = fabsf(pcm[i]); }
    assert(top <= LOUD_CEILING);
    return top;
}
/* About the most that may be lifted: 5.4 to 6 dB from 226 to 450 Hz, and a high-pass that takes the foot of it below 150 Hz away. */
static M8VoiceValues lifted(void)
{
    M8VoiceValues of = {.serial = 1, .way = {1, 1}, .ceiling1000 = {500, 800, 700}, .sections = 3,
                        .section = {{3, M8VoiceHighPass, 1683, 771, 0}, {3, M8VoicePeak, 2357, 713, 500}, {3, M8VoicePeak, 5751, 728, 314}}};
    assert(!voice_refuse(&of));
    return of;
}
static double run(void) { return chain(1, M8VoiceBands, NULL); }
/* How much a quiet tone of 3 kHz goes up and down beside a drum, in dB between the 10th and the 90th of a hundred moments. */
static int less(const void *a, const void *b) { const double x = *(const double *)a, y = *(const double *)b; return (x > y) - (x < y); }
static double pumps(const float *x)
{
    double at[150];
    for (unsigned i = 0; i < 150; ++i) at[i] = db(amplitude(x, 20000 + i * 480, 960, 3000));
    qsort(at, 150, sizeof(at[0]), less);
    return at[134] - at[15];
}
static void values(void)
{
    const M8VoiceValues none = {.way = {1, 1}, .ceiling1000 = {500, 800, 700}};
    M8VoiceValues x = none;
    assert(!voice_refuse(&x));
    /* What goes through: nothing changes, to a hundredth of a dB; and each kind does what it says. */
    static const struct { M8VoiceSection s; double hz[3], db[3]; } does[4] = {
        {{3, M8VoicePeak, 30000, 1000, 600}, {3000, 200, 17000}, {6, 0, 0}}, {{3, M8VoiceLowShelf, 5000, 707, -800}, {500, 60, 9000}, {-4, -8, 0}},
        {{3, M8VoiceHighShelf, 40000, 707, -900}, {4000, 300, 18000}, {-4.5, 0, -9}}, {{3, M8VoiceHighPass, 2000, 707, 0}, {200, 100, 3000}, {-3, -12.3, 0}}};
    for (unsigned k = 0; k < 4; ++k) for (unsigned i = 0; i < 3; ++i) {
        x = none; x.sections = 1; x.section[0] = does[k].s;
        assert(!voice_refuse(&x));
        tone(does[k].hz[i], 0.003); chain(1, 3, &x); const double a = db(amplitude(pcm, 48000, 40000, does[k].hz[i]));
        tone(does[k].hz[i], 0.003); chain(1, 3, &none); const double b = db(amplitude(pcm, 48000, 40000, does[k].hz[i]));
        assert(fabs(a - b - does[k].db[i]) < 0.25);
    }
    /* One side alone, turned, and trimmed. */
    x = none; x.sections = 1; x.section[0] = (M8VoiceSection){2, M8VoicePeak, 10000, 1000, -600}; x.way[1] = -1; x.trim100[0] = -300;
    tone(1000, 0.003); chain(1, 3, &x);
    double turned = 0; for (unsigned i = 48000; i < N; ++i) turned += pcm[2 * i] * pcm[2 * i + 1];
    assert(turned < 0 && fabs(db(amplitude(pcm, 48000, 40000, 1000)) - db(amplitude(pcm + 1, 48000, 40000, 1000)) - 3) < 0.05);
    /* And without the bit for the values none of them counts. */
    tone(1000, 0.003); chain(1, M8VoiceBands, &x);
    for (unsigned i = 0; i < N; ++i) assert(pcm[2 * i] == pcm[2 * i + 1]);
    /* Refused as a whole. */
    #define NO(why, change) do { x = none; change; if (voice_refuse(&x) != (why)) { printf("line %d: %u\n", __LINE__, voice_refuse(&x)); abort(); } } while (0)
    #define ONE(...) x.sections = 1; x.section[0] = (M8VoiceSection){__VA_ARGS__}
    NO(VoiceNumber, x.way[0] = 0); NO(VoiceNumber, x.way[1] = 2); NO(VoiceNumber, x.trim100[0] = 1); NO(VoiceNumber, x.ceiling1000[0] = 501); NO(VoiceNumber, x.ceiling1000[2] = 945);
    NO(VoiceNumber, x.sections = 17); NO(VoiceNumber, x.sections = -1); NO(VoiceNumber, ONE(4, 2, 10000, 1000, 0)); NO(VoiceNumber, ONE(3, 5, 10000, 1000, 0)); NO(VoiceNumber, ONE(3, 2, 10000, 1000, 601));
    NO(VoiceNumber, ONE(3, 2, 10000, 2100, 100)); NO(VoiceNumber, ONE(3, 2, 1400, 1000, 100)); NO(VoiceNumber, ONE(3, 4, 10000, 1000, 100)); NO(VoiceNumber, ONE(3, 2, 999, 1000, -100));
    NO(VoiceLow, ONE(3, 2, 2500, 1000, 400)); NO(VoiceLow, ONE(1, 1, 3000, 707, 300));
    NO(VoiceLift, x.sections = 2; x.section[0] = x.section[1] = ((M8VoiceSection){1, 2, 30000, 1000, 400})); NO(VoiceLift, ONE(3, 4, 30000, 4000, 0));
}
/* What the cone has to move: the signal without what lies above 300 Hz, two octaves below the middle of what these speakers play (inferred, nobody has measured their resonance). */
static double travel(const float *x)
{
    Section s = {0}; double top = 0;
    section_set(&s, 3, SectionLow, 300, 0.70710678, 0);
    for (unsigned i = 0; i < N; ++i) { const Pair y = section_run(&s, (Pair){x[2 * i], x[2 * i + 1]}); if (i > 24000 && fabs(y[0]) > top) top = fabs(y[0]); }
    return db(top);
}
static void signal_(unsigned kind, double hz)
{
    for (unsigned i = 0; i < N; ++i) {
        const double s = i / 48000.0, beat = exp(-fmod(s, 0.5) * 12);
        double y = sin(2 * M_PI * hz * s);
        if (kind == 1) y = 0.5 * y + 0.5 * sin(2 * M_PI * 3100 * s);
        if (kind == 2) y = beat * y * 0.8 + 0.15 * ((double)rand() / RAND_MAX * 2 - 1);
        pcm[2 * i] = pcm[2 * i + 1] = (float)y;
    }
}
static void lows(void)
{
    static Loudness l;
    const M8VoiceValues of = lifted();
    static const double hz[8] = {50, 70, 100, 130, 160, 200, 280, 380};
    static const char *name[3] = {"a low tone alone, at full scale", "half a low tone, half one of 3100 Hz", "a low drum and noise"};
    static const int slider[4] = {100, 80, 60, 40};
    double top[8], furthest = -99;              /* of the old way, at the top of the slider */
    for (unsigned kind = 0; kind < 3; ++kind) {
        printf("%s: the way of the cone with the most that may be lifted, against the old way, dB\n  slider", name[kind]);
        for (unsigned h = 0; h < 8; ++h) printf("  %4.0f Hz", hz[h]);
        printf("\n");
        for (unsigned s = 0; s < 4; ++s) {
            const double back = 1 - slider[s] / 100.0; const float volume = (float)pow(10, -48 * back * back / 20);
            printf("    %3d%%", slider[s]);
            for (unsigned h = 0; h < 8; ++h) {
                srand(1); signal_(kind, hz[h]); loudness_reset(&l); loudness_run(&l, pcm, N, volume); const double was = travel(pcm);
                srand(1); signal_(kind, hz[h]); chain(volume, 3, &of); const double is = travel(pcm);
                printf("  %+7.1f", is - was);
                /* A low tone alone is the worst there is. At the top of the slider the new way stays below the old one; anywhere on the slider it stays below the old one's top. */
                if (!kind && !s) { top[h] = was; if (was > furthest) furthest = was; }
                if (!kind) assert(is < top[h] + 0.05);
                if (hz[h] < 150) assert(is < was + 0.3);
            }
            printf("\n");
        }
    }
    /* Any two tones in any proportion: never further than the old way has always gone with a low tone alone. The same sound may have more of its low tones than before, for loud high ones no longer
     * turn them down; that is printed. */
    for (unsigned s = 0; s < 3; ++s) {
        const double back = 1 - slider[s] / 100.0; const float volume = (float)pow(10, -48 * back * back / 20);
        double most = -99, more = -99;
        srand(4);
        for (unsigned n = 0; n < 60; ++n) {
            const double a = 0.02 + 0.98 * rand() / RAND_MAX, low = 60 * pow(7, (double)rand() / RAND_MAX), high = 500 * pow(20, (double)rand() / RAND_MAX), b = (1 - a) * rand() / RAND_MAX;
            for (unsigned i = 0; i < N; ++i) pcm[2 * i] = pcm[2 * i + 1] = (float)(a * sin(2 * M_PI * low * i / 48000) + b * sin(2 * M_PI * high * i / 48000));
            memcpy(other, pcm, sizeof(pcm)); loudness_reset(&l); loudness_run(&l, other, N, volume);
            chain(volume, 3, &of);
            const double is = travel(pcm), was = travel(other);
            if (is > most) most = is;
            if (is - was > more) more = is - was;
        }
        printf("two tones, slider %d%%: the furthest way %+.1f dB against the old furthest; the same sound has at most %+.1f dB more low tones than before\n", slider[s], most - furthest, more);
        assert(most < furthest);
    }
}
int main(int argc, char **argv)
{
    if (argc > 11 && !strcmp(argv[1], "refuse")) {
        M8VoiceValues of = {0};
        for (int i = 2; i < argc; ++i) (&of.way[0])[i - 2] = atoi(argv[i]);
        printf("%u\n", voice_refuse(&of));
        return 0;
    }
    static Loudness l;
    srand(3);
    voice_reset(&v, NULL);
    assert(!v.bends && v.side[0] == 1 && v.side[1] == 1);               /* no value without a measurement */
    /* Quiet: as Loudness.h, to a tenth of a dB, at every tone, and with a phase but no echo. */
    static const double hz[14] = {60, 90, 120, 200, 320, 400, 500, 900, 1800, 2500, 3200, 6000, 12000, 18000};
    for (unsigned i = 0; i < 14; ++i) {
        tone(hz[i], 0.004); memcpy(other, pcm, sizeof(pcm));
        loudness_reset(&l); loudness_run(&l, other, N, 1);
        run();
        const double a = db(amplitude(pcm, 48000, 40000, hz[i])), b = db(amplitude(other, 48000, 40000, hz[i]));
        assert(fabs(a - b) < 0.1);
    }
    /* Whatever comes in, also at the crossovers, with everything at full scale; and a pure tone stays pure. */
    for (unsigned i = 0; i < 2 * N; ++i) pcm[i] = (float)((double)rand() / RAND_MAX * 2 - 1);
    run();
    for (unsigned i = 0; i < N; ++i) pcm[2 * i] = pcm[2 * i + 1] = (i / 120) % 2 ? 1 : -1;
    run();
    memset(pcm, 0, sizeof(pcm)); pcm[100] = NAN; pcm[300] = INFINITY; pcm[700] = 1e30f;
    assert(run() < 1e-15);
    for (unsigned i = 0; i < 14; i += 2) {
        tone(hz[i], 1); run();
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
    run();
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
    voice_reset(&v, NULL); loudness_reset(&l); v.fade = kFade;
    float last = 0, worst = 0;
    for (unsigned at = 0; at < N; at += 480) {
        if (voice_turn(&v, at / 9600 % 2 ? M8VoiceBands : 0, NULL, false)) { loudness_reset(&l); last = 0; }
        if (v.parts) voice_run(&v, pcm + 2 * at, 480, 1); else loudness_run(&l, pcm + 2 * at, 480, 1);
        voice_fade(&v, pcm + 2 * at, 480);
        for (unsigned i = at; i < at + 480; ++i) { if (fabsf(pcm[2 * i] - last) > worst) worst = fabsf(pcm[2 * i] - last); last = pcm[2 * i]; }
    }
    assert(worst < 0.2 * LOUD_LIFT * 2 * M_PI * 500 / 48000 * 1.1);
    values();
    lows();
    const M8VoiceValues most = lifted();
    tone(700, 0.9);
    const clock_t from = clock();
    voice_reset(&v, &most); v.parts = 3; voice_run(&v, pcm, N, 1);
    printf("%.2f percent of one core\n", (double)(clock() - from) / CLOCKS_PER_SEC / 2 * 100);
    printf("PASS\n");
    return 0;
}

/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
 * FactorySound.h with values that are made up here: the curve that is wanted, the compressor, the limits of the bands, and that our own low cut, lift and ceiling hold whatever is asked for. */
#include "../../drivers/audio/hal/FactorySound.h"
#include "../../drivers/audio/hal/Loudness.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
_Static_assert(kFactoryAhead == kAhead, "both are equally late, so the switch changes nothing in time");
enum { N = 96000 };
static float pcm[2 * N], other[2 * N];
static FactorySound f;
static double any(double from, double to) { return from + (to - from) * rand() / RAND_MAX; }
static FactoryValues flat(void)
{
    FactoryValues v;
    memset(&v, 0, sizeof(v));
    memcpy(v.mark, FACTORY_MARK, 8);
    v.bytes = sizeof(v);
    for (unsigned i = 0; i < kFactoryBands; ++i) v.hz[i] = (float)(50 * pow(380, i / 19.0) + 45 * i * (i < 6));      /* not the maker's */
    for (unsigned i = 1; i < kFactoryBands; ++i) if (v.hz[i] < v.hz[i - 1] * 1.1f) v.hz[i] = v.hz[i - 1] * 1.1f;
    v.sum = factory_sum(&v);
    return v;
}
static void take(FactoryValues *v) { v->sum = factory_sum(v); assert(!factory_check(v, sizeof(*v))); factory_prepare(&f, v); }
static void tone(double hz, double left, double right)
{
    for (unsigned i = 0; i < N; ++i) { const double s = sin(2 * M_PI * hz * i / 48000); pcm[2 * i] = (float)(left * s); pcm[2 * i + 1] = (float)(right * s); }
}
static void run(float volume, bool turned)
{
    for (unsigned at = 0, n = 1; at < N; at += n) { n = 1 + (unsigned)rand() % 700; if (n > N - at) n = N - at; factory_run(&f, pcm + 2 * at, n, volume, turned); }
    for (unsigned i = 0; i < 2 * N; ++i) assert(isfinite(pcm[i]) && fabsf(pcm[i]) <= FACTORY_CEILING);
}
/* How strong the tone of HZ is in the second second, in dB. */
static double strength(double hz, unsigned side)
{
    double re = 0, im = 0;
    for (unsigned i = 48000; i < N; ++i) { const double w = 2 * M_PI * hz * i / 48000; re += pcm[2 * i + side] * cos(w); im += pcm[2 * i + side] * sin(w); }
    return 20 * log10(2 * sqrt(re * re + im * im) / 48000 + 1e-12);
}
/* Made-up groups: N of them, all with the same of everything but the place. */
static void groups(FactoryValues *v, unsigned n, float threshold, float left, float down, float up, float gain)
{
    const float upTo[] = {300, 1100, 4000};
    v->groups = n;
    for (unsigned i = 0; i < n; ++i) v->group[i] = (FactoryGroup){i + 1 < n ? upTo[i] : 0, threshold, left, down, up, gain};
}
static void wild(FactoryValues *v, unsigned t)
{
    v->boost = 24;
    for (unsigned s = 0; s < 2; ++s) {
        for (unsigned i = 0; i < kFactoryBands; ++i) v->curve[s][i] = t ? (float)any(-18, 18) : 18;
        v->filters[s] = (unsigned)rand() % (kFactoryFilters + 1);
        for (unsigned i = 0; i < v->filters[s]; ++i) v->filter[s][i] = (FactoryFilter){(float)any(20, 20000), t % 2 ? 18 : (float)any(-18, 18), (float)any(0.1, 20)};
    }
    v->groups = t % (kFactoryGroups + 1);
    for (unsigned i = 0; i < v->groups; ++i)
        v->group[i] = (FactoryGroup){i + 1 < v->groups ? (float)((i ? v->group[i - 1].upTo : 60) * any(1.21, 6)) : 0, (float)any(-60, 0), (float)any(0.05, 1), (float)any(0.1, 50), (float)any(1, 500), t % 3 ? 24 : (float)any(-24, 24)};
}
/* How strong what lies below some 200 Hz is in the piece of 0.25 s at AT. */
static double lows(const float *from, unsigned at, unsigned side)
{
    const FactorySplit split = factory_at(300);
    FactorySplitPast past[3] = {0};
    double sum = 0;
    for (unsigned i = at; i < at + 12000; ++i) {
        FactoryBoth x = {from[2 * i], from[2 * i + 1]}, rest;
        for (unsigned k = 0; k < 3; ++k) x = factory_split(&split, past + k, x, &rest);
        sum += x[side] * x[side];
    }
    return 10 * log10(sum / 12000 + 1e-12);
}
static double low_cut(double hz) { return factory_response(&f.cut, hz); }

int main(void)
{
    srand(11);
    /* What is ours is the same as in Loudness.h. */
    assert(FACTORY_LIFT == LOUD_LIFT && FACTORY_CEILING == LOUD_CEILING);
    /* Nothing but a whole file with values in range is let in. */
    FactoryValues v = flat(), w;
    assert(!factory_check(&v, sizeof(v)) && factory_check(&v, sizeof(v) - 1) && factory_check(&v, 0));
    for (unsigned i = 0; i < 20000; ++i) { w = v; ((unsigned char *)&w)[rand() % sizeof(w)] ^= (unsigned char)(1 + rand() % 255); assert(factory_check(&w, sizeof(w))); }
    groups(&v, 3, -13, 0.3f, 7, 45, 3);
    v.sum = factory_sum(&v);
    for (unsigned i = 0; i < 20; ++i) {
        w = v;
        switch (i) {
        case 0: w.hz[3] = w.hz[2]; break;
        case 1: w.hz[19] = 24000; break;
        case 2: w.curve[1][7] = 19; break;
        case 3: w.curve[0][0] = NAN; break;
        case 4: w.limit[2] = 1; break;
        case 5: w.limit[2] = -60; break;
        case 6: w.boost = -1; break;
        case 7: w.filters[1] = 9; break;
        case 8: w.filters[0] = 1; w.filter[0][0] = (FactoryFilter){1000, 3, 0}; break;
        case 9: w.filters[0] = 1; w.filter[0][0] = (FactoryFilter){INFINITY, 3, 1}; break;
        case 10: w.hz[0] = 0; break;
        case 11: w.boost = INFINITY; break;
        case 12: w.groups = 5; break;
        case 13: w.group[1].upTo = w.group[0].upTo; break;
        case 14: w.group[2].upTo = 9000; break;
        case 15: w.group[0].left = 0; break;
        case 16: w.group[0].down = NAN; break;
        case 17: w.group[1].up = 0; break;
        case 18: w.group[2].gain = 25; break;
        case 19: w.group[2].threshold = 1; break;
        }
        w.sum = factory_sum(&w);
        assert(factory_check(&w, sizeof(w)));
    }
    v = flat();
    /* The curve: any that a speaker may want is met at the bands' middles, and its highest point is nought. */
    double worst = 0;
    for (unsigned t = 0; t < 100; ++t) {
        w = v;
        for (unsigned s = 0; s < 2; ++s) for (unsigned i = 0; i < kFactoryBands; ++i) w.curve[s][i] = (float)any(-6, 6);
        take(&w);
        for (unsigned s = 0; s < 2; ++s) for (unsigned i = 0; i < kFactoryBands; ++i) worst = fmax(worst, fabs(factory_curve(&f, s, w.hz[i]) - w.curve[s][i]));
    }
    printf("the curve is met within %.2f dB\n", worst);
    assert(worst < 0.2);
    /* Quiet tones with the last one: the curve, the low cut and the lift, and no more than that. */
    for (unsigned i = 0; i < kFactoryBands; ++i) {
        const double hz = w.hz[i];
        if (hz > 20000) continue;
        tone(hz, 0.002, 0.002);
        factory_reset(&f);
        run(1, false);
        for (unsigned s = 0; s < 2; ++s) assert(fabs(strength(hz, s) - 20 * log10(0.002) - 20 * log10(FACTORY_LIFT * f.level) - w.curve[s][i] - low_cut(hz)) < 0.3);
        tone(hz, 0.002, 0.002);
        factory_reset(&f);
        run(1, true);       /* upside down: each signal gets the other speaker's curve */
        for (unsigned s = 0; s < 2; ++s) assert(fabs(strength(hz, s) - 20 * log10(0.002) - 20 * log10(FACTORY_LIFT * f.level) - w.curve[!s][i] - low_cut(hz)) < 0.3);
    }
    /* The wildest values that are let in: no tone gets more than today, and below the low cut it is cut as today. */
    double most = -100;
    for (unsigned t = 0; t < 20; ++t) {
        w = v;
        wild(&w, t);
        take(&w);
        for (unsigned s = 0; s < 2; ++s) for (double hz = 20; hz < 23900; hz *= 1.0031) most = fmax(most, factory_curve(&f, s, hz) + factory_groups(&w, hz) + 20 * log10(f.level));
        for (unsigned k = 0; k < 3; ++k) {
            const double hz = k ? any(20, 15000) : any(20, 110), a = 0.001;
            tone(hz, a, a);
            factory_reset(&f);
            run(1, false);
            for (unsigned s = 0; s < 2; ++s) assert(strength(hz, s) - 20 * log10(a) < 12.05 + low_cut(hz));
        }
        for (unsigned i = 0; i < 2 * N; ++i) pcm[i] = (float)any(-1, 1);
        run(1, false);
    }
    printf("the highest point of 40 wild curves: %.3f dB\n", most);
    assert(most <= 0.02);
    /* What lies low is never louder than from Loudness.h, at no volume, whatever lies above them: two low tones with a beat, or a low rumble, and noise over it. */
    double more = -100, held = 100;
    static Loudness l;
    for (unsigned t = 0; t < 20; ++t) {
        w = v;
        wild(&w, t);
        if (t % 4 == 1) {       /* the worst there can be: the low tones are what is raised most */
            memset(w.group, 0, sizeof(w.group));
            w.filters[0] = w.filters[1] = w.groups = 0;
            for (unsigned i = 0; i < kFactoryBands; ++i) w.curve[0][i] = w.curve[1][i] = w.hz[i] < 400 ? 0 : -18;
        }
        take(&w);
        const double a = any(0.05, 1.2), b = any(0, 1.2), one = any(40, 290), two = any(40, 290), quick = any(1, 6);
        double soft = 0;
        for (unsigned i = 0; i < N; ++i) {
            const double at = i / 48000.0, beat = exp(-fmod(at, 1 / quick) * 14);
            soft += (any(-6, 6) - soft) * 0.015;
            const double x = a * (t % 2 ? soft : 0.5 * sin(2 * M_PI * one * at) + 0.5 * sin(2 * M_PI * two * at) * beat), y = b * any(-1, 1) * (t % 5 ? 1 : beat);
            pcm[2 * i] = (float)fmax(-1, fmin(1, x + y));
            pcm[2 * i + 1] = (float)fmax(-1, fmin(1, 0.3 * x - y));
        }
        memcpy(other, pcm, sizeof(pcm));
        const float volume = t % 3 ? 1 : 0.3f;
        run(volume, t % 2);
        loudness_reset(&l);
        loudness_run(&l, other, N, volume);
        for (unsigned at = 12000; at < N; at += 12000) for (unsigned s = 0; s < 2; ++s) {
            const double than = lows(pcm, at, s) - lows(other, at, s);
            more = fmax(more, than);
            if (t % 4 == 1) held = fmin(held, than);
        }
    }
    printf("low tones against today: at most %+.2f dB, and where only they are left %+.2f dB at least\n", more, held);
    assert(more < 0.5 && held > -4);
    /* The low cut is that of Loudness.h as it is today: a second-order one at 120 Hz. */
    take(&v);
    assert(fabs(low_cut(120) + 3.01) < 0.02 && low_cut(60) < -12 && low_cut(30) < -24 && low_cut(1000) > -0.01);
    /* The compressor. At rest it is not there; above the threshold each dB becomes LEFT of one; its own gain counts within the 12 dB; the same at every volume. */
    for (unsigned n = 1; n <= kFactoryGroups; ++n) {
        const double at[] = {150, 520, 2200, 9000};
        for (unsigned k = 0; k < 4; ++k) for (unsigned loud = 0; loud < 2; ++loud) {
            w = v;
            groups(&w, n, -20, 0.3f, 7, 45, loud ? 4 : 0);
            w.curve[0][kFactoryBands - 1] = w.curve[1][kFactoryBands - 1] = 6;      /* so that all the rest is lower than today, and the hold on the low tones has nothing to do */
            take(&w);
            const double a = loud ? 0.5 : 0.05, in = 20 * log10(a) + low_cut(at[k]) + factory_curve(&f, 0, at[k]);
            tone(at[k], a, a / 2);
            run(0.1f, false);
            /* A part of the tone is in the next group, and is squeezed there by what it is there. */
            double want = 0, rest = pow(10, in / 20);
            for (unsigned g = 0; g < n; ++g) {
                const double by = g + 1 < n ? pow(tan(M_PI * at[k] / 48000) / tan(M_PI * w.group[g].upTo / 48000), 4) : 0, part = rest / (1 + by);
                want += part * (part > 0.1 ? pow(part / 0.1, -0.7) : 1);
                rest -= part;
            }
            const double is = strength(at[k], 0) + 20 - 20 * log10(FACTORY_LIFT);
            want = 20 * log10(want) + factory_groups(&w, at[k]) + 20 * log10(f.level);
            if (fabs(is - want) > 0.1) printf("%u groups, %g Hz: %.2f and not %.2f dB\n", n, at[k], is, want);
            assert(fabs(is - want) < 0.1 && fabs(strength(at[k], 0) - strength(at[k], 1) - 6.02) < 0.02);
        }
    }
    w = v;
    groups(&w, 4, -60, 0.05f, 7, 45, 0);
    w.group[1].threshold = 0;
    take(&w);
    for (unsigned i = 0; i < N; ++i) pcm[2 * i] = pcm[2 * i + 1] = (float)(0.3 * sin(2 * M_PI * 130 * i / 48000) + 0.01 * sin(2 * M_PI * 580 * i / 48000));
    run(0.1f, false);
    const double by = 20 * log10(0.3) + low_cut(130) + 20 * log10(0.1 * FACTORY_LIFT) - strength(130, 0), next = strength(580, 0) + 60 - 20 * log10(FACTORY_LIFT);
    printf("one group turned down by %.1f dB changes the next by %.2f dB\n", by, next);
    assert(by > 25 && fabs(next) < 0.8);
    /* How fast: a tone that becomes louder by 20 dB, and quieter again. */
    w = v;
    groups(&w, 1, -20, 0.1f, 20, 200, 0);
    take(&w);
    for (unsigned i = 0; i < N; ++i) pcm[2 * i] = pcm[2 * i + 1] = (float)((i < 24000 || i >= 48000 ? 0.05 : 0.5) * sin(2 * M_PI * 3000 * i / 48000));
    unsigned down = 0, up = 0;
    for (unsigned i = 0; i < N; ++i) {
        float two[2] = {pcm[2 * i], pcm[2 * i + 1]};
        factory_run(&f, two, 1, 0.1f, false);
        const double full = powf(0.5f / 0.1f, -0.9f);
        if (!down && i > 24000 && f.squeeze[0] < full + (1 - full) * 0.368) down = i - 24000;
        if (!up && i > 48000 && f.squeeze[0] > 1 - (1 - full) * 0.368) up = i - 48000;
    }
    printf("20 ms down took %.1f and 200 ms up %.1f ms\n", down / 48.0, up / 48.0);
    assert(down > 19 * 48 && down < 22 * 48 && up > 200 * 48 && up < 215 * 48);
    /* A low tone stays one while it is squeezed, for the peaks are held. */
    w = v;
    groups(&w, 4, -30, 0.3f, 7, 45, 0);
    take(&w);
    tone(130, 0.5, 0.5);
    run(0.1f, false);
    double squeezed = 0;
    for (unsigned i = 48000; i < N; ++i) squeezed += pcm[2 * i] * pcm[2 * i];
    const double clean = pow(10, strength(130, 0) / 10) / 2;
    printf("a low tone that is squeezed: %.1f dB of anything else\n", 10 * log10(fabs(squeezed / 48000 - clean) / clean + 1e-20));
    assert(fabs(squeezed / 48000 - clean) < clean * 1e-4);
    /* A limit: the band stays at it, another tone goes on as it was, and below the limit nothing at all happens. */
    w = v;
    unsigned band = 0;
    while (w.hz[band] < 250) ++band;
    w.limit[band] = -18;
    w.limit[band + 1] = -12;
    const double low = w.hz[band], high = 5000;
    take(&w);
    assert(f.bands == 2);
    tone(low, 0.5, 0.25);
    run(1, false);
    printf("a limit of -18 dB holds a loud tone at %.2f and the other side at %.2f dB\n", strength(low, 0), strength(low, 1));
    assert(strength(low, 0) < -17 && strength(low, 0) > -19.5 && fabs(strength(low, 0) - strength(low, 1) - 6.02) < 0.1);
    tone(high, 0.03, 0.03);
    factory_reset(&f);
    run(1, false);
    const double alone = strength(high, 0);
    for (unsigned i = 0; i < N; ++i) { const double s = 0.03 * sin(2 * M_PI * high * i / 48000) + 0.5 * sin(2 * M_PI * low * i / 48000); pcm[2 * i] = pcm[2 * i + 1] = (float)s; }
    factory_reset(&f);
    run(1, false);
    printf("beside it another tone changes by %.2f dB\n", strength(high, 0) - alone);
    assert(fabs(strength(high, 0) - alone) < 0.1 && strength(low, 0) < -17);
    for (unsigned i = 0; i < 2 * N; ++i) pcm[i] = (float)any(-0.02, 0.02);
    memcpy(other, pcm, sizeof(pcm));
    factory_reset(&f);
    run(1, false);
    float kept[64];
    for (unsigned i = 0; i < 64; ++i) kept[i] = pcm[2 * (N - 64) + i];
    take(&v);
    memcpy(pcm, other, sizeof(pcm));
    run(1, false);
    for (unsigned i = 0; i < 64; ++i) assert(fabsf(pcm[2 * (N - 64) + i] - kept[i]) < 2e-6f);
    /* As loud as it can be, and still a pure tone. */
    tone(1000, 1, 1);
    factory_reset(&f);
    run(1, false);
    double all = 0;
    for (unsigned i = 48000; i < N; ++i) all += pcm[2 * i] * pcm[2 * i];
    const double pure = pow(10, strength(1000, 0) / 10) / 2, rest = all / 48000 - pure;
    printf("a full tone: %.1f dB of anything else\n", 10 * log10(fabs(rest) / pure + 1e-20));
    assert(fabs(rest) < pure * 1e-4);
    /* Nonsense, single full samples, and the volume pulled up and down. */
    memset(pcm, 0, sizeof(pcm));
    pcm[100] = NAN; pcm[300] = INFINITY; pcm[501] = -INFINITY; pcm[700] = 1e30f;
    take(&w);
    run(1, false);
    for (unsigned i = 0; i < 2 * N; ++i) assert(pcm[i] == 0);
    for (unsigned i = 1000; i < N; i += 997) pcm[2 * i + i % 2] = i % 3 ? 4 : -4;
    run(1, false);
    take(&v);
    tone(500, 0.2, 0.2);
    float last = 0;
    for (unsigned at = 0; at < N; at += 512) factory_run(&f, pcm + 2 * at, at + 512 > N ? N - at : 512, at / 512 % 20 < 10 ? 1 : 0, false);
    const float own = 0.2f * FACTORY_LIFT * 2 * (float)M_PI * 500 / 48000;
    for (unsigned i = 0; i < N; ++i) { assert(fabsf(pcm[2 * i] - last) < own * 1.1f); last = pcm[2 * i]; }
    /* How much of a core, with every filter and every band at work; and as little when it has long been silent. */
    w = v;
    w.filters[0] = w.filters[1] = kFactoryFilters;
    for (unsigned i = 0; i < kFactoryFilters; ++i) w.filter[0][i] = w.filter[1][i] = (FactoryFilter){500 + 900.f * i, 3, 2};
    for (unsigned i = 0; i < kFactoryBands; ++i) w.limit[i] = -20;
    groups(&w, 4, -20, 0.3f, 7, 45, 3);
    take(&w);
    double took[2];
    for (unsigned t = 0; t < 2; ++t) {
        for (unsigned i = 0; i < 2 * N; ++i) pcm[i] = t ? 0 : (float)any(-0.5, 0.5);
        if (t) for (unsigned k = 0; k < 3; ++k) run(1, false);
        const clock_t from = clock();
        for (unsigned at = 0; at < N; at += 480) factory_run(&f, pcm + 2 * at, 480, 1, false);
        took[t] = (double)(clock() - from) / CLOCKS_PER_SEC * 50;
    }
    printf("%.2f percent of one core, %.2f when it is silent\n", took[0], took[1]);
    printf("PASS\n");
    return 0;
}

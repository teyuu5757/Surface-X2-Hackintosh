/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
 * "原厂音效": the built-in speakers as the machine's maker has tuned them, with processing of our own. SurfaceAudioPlugIn.c plays with it while debug.surface_voice has 32 in it (../AudioAbi.h), which debug.surface_sound_factory=1 does; off until
 * somebody switches it on, and without values, or with some that are not right, it is the old sound.
 *
 * The maker's values are in no file of this repository. The owner's machine has them in its own Windows; ../factory/FactoryReader.m reads them there and writes the values that this takes (FactoryValues). In
 * Windows a plug-in of the sound service does the work with them, on the processor. What it has on for music, and what is done here:
 *   an equalizer with 20 bands for each speaker, and perhaps a few filters more   a row of second-order filters. The bands overlap, so their gains are solved for the curve that is wanted at the bands' middles
 *   a compressor in up to four groups of bands                                    each group is turned down by its ratio while it is above its threshold, and raised by its own gain at all times. This comes before the
 *                                                                                 volume, so the sound is the same at every volume. Peaks are looked at, held for 5 to 10 ms; the maker's file does not say what he looks at
 *   a limit for each band                                                         the band alone is turned down while it is above its limit
 *   more loudness                                                                 NOT added: see the next lines
 * What is left out, for it is off for music or nobody outside knows its meaning: dialogue, widening, tone curves, the lower of two limits for each band, which bands are limited together, the compressor's "slow gain".
 *
 * OURS STAYS, WHATEVER THE VALUES SAY (Loudness.h). Windows lets the audio processor watch the speakers' heat and travel by what they take, and we cannot. So
 *   - what lies below 120 Hz is cut as it is today
 *   - no tone is raised by more than the 12 dB of today: the highest point of the equalizer and of the compressor's gains together is 0 dB, and the maker's loudness is part of the 12 dB and not on top of them
 *   - what lies below 300 Hz is never louder than today, from neither speaker and at no volume: what today would come out is reckoned beside it, measured over some 30 ms, and where ours would be louder, because there is less above the low
 *     tones that the limiter has to make room for, they are turned down to it
 *   - nothing goes beyond the ceiling of -0.5 dB, by the same limiter that looks 5 ms ahead. A band's limit can only lie below it
 * tests/audio/test_factory.c holds it against Loudness.h with the wildest values that are let in.
 *
 * factory_prepare() and factory_check() are for a thread that may wait. factory_reset() and factory_run() are for the sound service's real-time thread: no memory, no lock, no call into the system. Once an array FRAMES long
 * goes in the same one comes out as with loudness_run(), just as late. */
#pragma once
#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

enum { kFactoryBands = 20, kFactoryFilters = 8, kFactoryGroups = 4, kFactorySections = kFactoryBands + kFactoryFilters, kFactoryAhead = 240 /* frames, 5 ms */ };
#define FACTORY_RATE 48000.0
#define FACTORY_LOW_CUT 120.0
#define FACTORY_LOW_BAND 300.0                  /* below this never more than today */
#define FACTORY_LIFT 3.981072f                  /* 12 dB */
#define FACTORY_CEILING 0.944061f               /* -0.5 dB */
#define FACTORY_MARK "SFSOUND2"

/* What the reader writes. Plain numbers: Hz, dB and the width of a filter; the units of the maker's file are the reader's business alone. */
typedef struct { float hz, db, q; } FactoryFilter;
typedef struct { float upTo /* Hz, 0 for the last */, threshold, left /* of each dB above it: 0.5 for 2:1 */, down, up /* ms */, gain; } FactoryGroup;
typedef struct {
    char mark[8];
    uint32_t bytes, sum;                        /* of this, and FNV-1a over all of it with a 0 here */
    char machine[8];                            /* whose speakers they are, as the maker numbers them: 0123-0A */
    uint32_t filters[2];                        /* so many of FILTER count, for the left and the right speaker */
    float hz[kFactoryBands], curve[2][kFactoryBands], limit[kFactoryBands];     /* LIMIT: dB below full scale, 0 is none */
    float boost;                                /* the maker's loudness in dB: to be shown, and not added */
    FactoryFilter filter[2][kFactoryFilters];
    uint32_t groups;                            /* of the compressor, 0 for none */
    FactoryGroup group[kFactoryGroups];
} FactoryValues;

static inline uint32_t factory_sum(const FactoryValues *v)
{
    FactoryValues c = *v;
    uint32_t sum = 2166136261u;
    c.sum = 0;
    for (size_t i = 0; i < sizeof(c); ++i) sum = (sum ^ ((const unsigned char *)&c)[i]) * 16777619u;
    return sum;
}
static inline bool factory_within(float v, float least, float most) { return v >= least && v <= most; }     /* and not for what is no number */
/* 0, or what is wrong: a number for the driver, and FACTORY_WORDS has it in words. Anybody may have written the file. */
static const char *const factoryWords[] = {"fine", "another length", "no such file", "not whole", "the bands are not in order", "a band is raised or lowered too much", "a limit is out of range", "the loudness is out of range", "too many filters", "a filter is out of range", "too many groups", "the groups are not in order", "a group is out of range"};
static inline unsigned factory_check(const void *data, size_t bytes)
{
    FactoryValues v;
    if (bytes != sizeof(v)) return 1;
    memcpy(&v, data, sizeof(v));
    if (memcmp(v.mark, FACTORY_MARK, sizeof(v.mark)) || v.bytes != sizeof(v)) return 2;
    if (v.sum != factory_sum(&v)) return 3;
    for (unsigned i = 0; i < kFactoryBands; ++i) {
        if (!factory_within(v.hz[i], i ? v.hz[i - 1] * 1.02f : 20, 22000)) return 4;
        if (!factory_within(v.curve[0][i], -18, 18) || !factory_within(v.curve[1][i], -18, 18)) return 5;
        if (!factory_within(v.limit[i], -48, 0)) return 6;
    }
    if (!factory_within(v.boost, 0, 24)) return 7;
    for (unsigned s = 0; s < 2; ++s) {
        if (v.filters[s] > kFactoryFilters) return 8;
        for (unsigned i = 0; i < v.filters[s]; ++i) {
            const FactoryFilter *f = &v.filter[s][i];
            if (!factory_within(f->hz, 20, 20000) || !factory_within(f->db, -18, 18) || !factory_within(f->q, 0.1f, 20)) return 9;
        }
    }
    if (v.groups > kFactoryGroups) return 10;
    for (unsigned i = 0; i < v.groups; ++i) {
        const FactoryGroup *g = &v.group[i];
        if (i + 1 < v.groups ? !factory_within(g->upTo, i ? g[-1].upTo * 1.2f : 60, 16000) : g->upTo != 0) return 11;
        if (!factory_within(g->threshold, -60, 0) || !factory_within(g->left, 0.05f, 1) || !factory_within(g->down, 0.1f, 2000) || !factory_within(g->up, 1, 5000) || !factory_within(g->gain, -24, 24)) return 12;
    }
    return 0;
}

typedef struct { double b0, b1, b2, a1, a2; } FactorySection;
typedef double FactoryBoth __attribute__((vector_size(16)));     /* the left and the right side, worked on at once */
typedef struct { FactoryBoth b0, b1, b2, a1, a2; } FactoryPair;
typedef struct { FactoryBoth one, two; } FactoryPast;
/* Cuts in two at a frequency (Linkwitz-Riley, fourth order). The parts are in phase, so with gains from 0 to G on them no tone of the sum gets more than G; TURN is what their sum does to the phase, for what goes past. */
typedef struct { FactoryPair low, high, turn; } FactorySplit;
typedef struct { FactoryPast low[2], high[2], turn; } FactorySplitPast;
/* The limiter of Loudness.h: the smallest gain of the window, averaged over the same window. */
typedef struct { float low[kFactoryAhead], held, gains[kFactoryAhead]; uint64_t lowAt[kFactoryAhead]; uint32_t first, count; double sum; } FactoryLimiter;
typedef struct {
    /* Made once by factory_prepare(). */
    FactorySection cut, section[2][kFactorySections], band[kFactoryBands];
    unsigned sections, bands;                   /* the filters in a row, the same number on both sides; the bands with a limit */
    FactoryPair cutPair, pair[2][kFactorySections], bandPair[kFactoryBands];        /* the same for the work; [1]: for a machine that is upside down */
    float most[kFactoryBands];                  /* their limits, as amplitudes */
    float loud;                                 /* how loud it is against a sound that nothing is done to, as an amplitude (kFactoryPlaces) */
    double level;                               /* so that the highest point of the equalizer and the groups' gains is 0 dB */
    unsigned groups;
    FactorySplit split[kFactoryGroups - 1], hold;       /* between the groups; and for the low tones, at twice FACTORY_LOW_BAND */
    struct { float threshold, slope, down, up, gain; } group[kFactoryGroups];
    FactoryPair lowBand;                        /* what lies below FACTORY_LOW_BAND, twice in a row, to measure it */
    /* While it plays. */
    FactoryPast cutPast, past[kFactorySections], bandPast[kFactoryBands];
    FactorySplitPast splitPast[kFactoryGroups - 1], holdPast;
    FactoryPast lowPast[2][2];
    FactoryBoth power[2];                       /* of the low band: ours and today's */
    float room;                                 /* by how much ours may be raised until it is today's: falls at once, comes back within a fifth of a second */
    float recent[kFactoryGroups], before[kFactoryGroups], wanted[kFactoryGroups], squeeze[kFactoryGroups];     /* the groups' highest peaks in this piece of 5 ms and in the last one, and their gains */
    float peak[kFactoryBands], bandGain[kFactoryBands];     /* how loud each band has been of late, and its gain */
    float volume, late[kFactoryAhead][2][2];    /* the frames that wait: low tones and the rest */
    FactoryLimiter ours, today;
    uint64_t at;                                /* 64 bits, as in Loudness.h: a day of sound has more frames than 32 hold, and kFactoryAhead does not go into 2^32 */
} FactorySound;

/* Raises or lowers what lies around HZ by DB (the usual second-order bell, Robert Bristow-Johnson's "Cookbook formulae"). */
static inline FactorySection factory_bell(double hz, double db, double q)
{
    const double w = 2 * 3.14159265358979 * hz / FACTORY_RATE, a = pow(10, db / 40), alpha = sin(w) / (2 * q), a0 = 1 + alpha / a;
    return (FactorySection){(1 + alpha * a) / a0, -2 * cos(w) / a0, (1 - alpha * a) / a0, -2 * cos(w) / a0, (1 - alpha / a) / a0};
}
/* What lies around HZ, and nothing else: 1 in the middle. X + (G - 1) * this is the bell that lowers it to G, and never raises anything for a G from 0 to 1. */
static inline FactorySection factory_around(double hz, double q)
{
    const double w = 2 * 3.14159265358979 * hz / FACTORY_RATE, alpha = sin(w) / (2 * q), a0 = 1 + alpha;
    return (FactorySection){alpha / a0, 0, -alpha / a0, -2 * cos(w) / a0, (1 - alpha) / a0};
}
static inline FactoryPair factory_pair(const FactorySection *l, const FactorySection *r)
{
    return (FactoryPair){{l->b0, r->b0}, {l->b1, r->b1}, {l->b2, r->b2}, {l->a1, r->a1}, {l->a2, r->a2}};
}
/* What lies below HZ, or above it: second order, Butterworth. */
static inline FactorySection factory_pass(double hz, bool above)
{
    const double w = 2 * 3.14159265358979 * hz / FACTORY_RATE, c = cos(w), alpha = sin(w) / (2 * 0.70710678), a0 = 1 + alpha, b = (above ? 1 + c : 1 - c) / a0;
    return (FactorySection){b / 2, above ? -b : b, b / 2, -2 * c / a0, (1 - alpha) / a0};
}
static inline FactorySplit factory_at(double hz)
{
    const FactorySection low = factory_pass(hz, false), high = factory_pass(hz, true), turn = {low.a2, low.a1, 1, low.a1, low.a2};
    return (FactorySplit){factory_pair(&low, &low), factory_pair(&high, &high), factory_pair(&turn, &turn)};
}
/* In dB, what a section does to a tone. */
static inline double factory_response(const FactorySection *f, double hz)
{
    const double w = 2 * 3.14159265358979 * hz / FACTORY_RATE, c1 = cos(w), s1 = sin(w), c2 = cos(2 * w), s2 = sin(2 * w);
    const double nr = f->b0 + f->b1 * c1 + f->b2 * c2, ni = f->b1 * s1 + f->b2 * s2, dr = 1 + f->a1 * c1 + f->a2 * c2, di = f->a1 * s1 + f->a2 * s2;
    return 10 * log10((nr * nr + ni * ni + 1e-30) / (dr * dr + di * di));
}
/* As wide as the way to both neighbours. */
static inline double factory_width(const float *hz, unsigned i)
{
    const double below = i ? sqrt((double)hz[i - 1] * hz[i]) : hz[0] * hz[0] / sqrt((double)hz[0] * hz[1]), above = i + 1 < kFactoryBands ? sqrt((double)hz[i] * hz[i + 1]) : hz[i] * hz[i] / below;
    const double q = hz[i] / (above - below);
    return q < 0.3 ? 0.3 : q > 12 ? 12 : q;
}
/* The gains of the bells with which the curve is WANTED at the bands' middles. A bell reaches over to its neighbours by a part of its own gain, so this is a set of equations; the part changes a little with the
 * gain, so what is still missing goes through them again. */
static inline void factory_solve(const float *hz, const float *wanted, double *gain)
{
    double part[kFactoryBands][kFactoryBands], missing[kFactoryBands];
    memset(gain, 0, sizeof(double) * kFactoryBands);
    for (unsigned turn = 0; turn < 6; ++turn) {
        for (unsigned j = 0; j < kFactoryBands; ++j) {
            missing[j] = wanted[j];
            for (unsigned i = 0; i < kFactoryBands; ++i) {
                const double q = factory_width(hz, i), g = fabs(gain[i]) > 0.5 ? gain[i] : 3;
                const FactorySection is = factory_bell(hz[i], gain[i], q), of = factory_bell(hz[i], g, q);
                missing[j] -= factory_response(&is, hz[j]);
                part[j][i] = factory_response(&of, hz[j]) / g;
            }
        }
        for (unsigned i = 0; i < kFactoryBands; ++i) {
            unsigned best = i;
            for (unsigned j = i + 1; j < kFactoryBands; ++j) if (fabs(part[j][i]) > fabs(part[best][i])) best = j;
            for (unsigned k = 0; k < kFactoryBands; ++k) { const double t = part[i][k]; part[i][k] = part[best][k]; part[best][k] = t; }
            const double t = missing[i]; missing[i] = missing[best]; missing[best] = t;
            if (fabs(part[i][i]) < 1e-6) continue;
            for (unsigned j = 0; j < kFactoryBands; ++j) {
                if (j == i) continue;
                const double by = part[j][i] / part[i][i];
                for (unsigned k = i; k < kFactoryBands; ++k) part[j][k] -= by * part[i][k];
                missing[j] -= by * missing[i];
            }
        }
        for (unsigned i = 0; i < kFactoryBands; ++i) {
            if (fabs(part[i][i]) >= 1e-6) gain[i] += missing[i] / part[i][i];
            gain[i] = gain[i] > 24 ? 24 : gain[i] < -24 ? -24 : gain[i];
        }
    }
}
/* All filters of a side together, in dB, without the low cut and before LEVEL. */
static inline double factory_curve(const FactorySound *f, unsigned side, double hz)
{
    double db = 0;
    for (unsigned i = 0; i < f->sections; ++i) db += factory_response(&f->section[side][i], hz);
    return db;
}
/* The compressor at rest: the gains of its groups, in dB. */
static inline double factory_groups(const FactoryValues *v, double hz)
{
    double sum = 0, rest = 1;
    for (unsigned i = 0; i < v->groups; ++i) {
        double low = 1;
        if (i + 1 < v->groups) { const double w = tan(3.14159265358979 * hz / FACTORY_RATE) / tan(3.14159265358979 * v->group[i].upTo / FACTORY_RATE); low = 1 / (1 + w * w * w * w); }
        sum += rest * low * pow(10, v->group[i].gain / 20);
        rest *= 1 - low;
    }
    return v->groups ? 20 * log10(sum) : 0;
}
static inline void factory_open(FactoryLimiter *l)
{
    for (unsigned i = 0; i < kFactoryAhead; ++i) l->gains[i] = 1;
    l->held = 1;
    l->sum = kFactoryAhead;
}
static inline void factory_reset(FactorySound *f)
{
    memset(&f->cutPast, 0, sizeof(*f) - offsetof(FactorySound, cutPast));
    for (unsigned i = 0; i < kFactoryBands; ++i) f->bandGain[i] = 1;
    for (unsigned i = 0; i < kFactoryGroups; ++i) f->wanted[i] = f->squeeze[i] = 1;
    factory_open(&f->ours);
    factory_open(&f->today);
}
/* For a comparison by ear both have to be equally loud, or the louder one is liked. HOW LOUD a sound is here: pink noise from 125 Hz to 12.5 kHz, in thirds of an octave, each as the ear weighs it (the shelf of ITU-R
 * BS.1770, +4 dB above some 1.5 kHz), behind the low cut that every sound here has. The weights of all places are 1 together. Inferred: music differs from it by a dB or so, and close to full volume, where the limiters work, by more. */
enum { kFactoryPlaces = 21 };
static inline double factory_place(unsigned k) { return 125 * pow(2, k / 3.0); }
static inline double factory_weight(unsigned k)
{
    double all = 0, one = 0;
    for (unsigned i = 0; i < kFactoryPlaces; ++i) { const double w = (1 + 1.512 / (1 + pow(1500 / factory_place(i), 4))) / (1 + pow(FACTORY_LOW_CUT / factory_place(i), 4)); all += w; if (i == k) one = w; }
    return one / all;
}
/* V has passed factory_check(). */
static inline void factory_prepare(FactorySound *f, const FactoryValues *v)
{
    memset(f, 0, sizeof(*f));
    f->cut = factory_pass(FACTORY_LOW_CUT, true);
    f->sections = kFactoryBands + (v->filters[0] > v->filters[1] ? v->filters[0] : v->filters[1]);
    for (unsigned s = 0; s < 2; ++s) {
        double gain[kFactoryBands];
        factory_solve(v->hz, v->curve[s], gain);
        for (unsigned i = 0; i < kFactoryBands; ++i) f->section[s][i] = factory_bell(v->hz[i], gain[i], factory_width(v->hz, i));
        for (unsigned i = kFactoryBands; i < f->sections; ++i) {
            const FactoryFilter *one = &v->filter[s][i - kFactoryBands];
            f->section[s][i] = i - kFactoryBands < v->filters[s] ? factory_bell(one->hz, one->db, one->q) : (FactorySection){1, 0, 0, 0, 0};
        }
    }
    /* One level for both sides, or the picture would move. A narrow filter can lie between two points of the grid, so its own middle is looked at as well. */
    double top = -1000;
    for (unsigned s = 0; s < 2; ++s) for (unsigned i = 0;; ++i) {
        const double hz = i < v->filters[s] ? v->filter[s][i].hz : 20 * pow(1.001, i - v->filters[s]);
        if (hz > 23900) break;
        const double db = factory_curve(f, s, hz) + factory_groups(v, hz);
        if (db > top) top = db;
    }
    f->level = pow(10, -(top + 0.01) / 20);
    double power = 0;
    for (unsigned k = 0; k < kFactoryPlaces; ++k) {
        const double hz = factory_place(k);
        for (unsigned s = 0; s < 2; ++s) power += factory_weight(k) / 2 * pow(10, (factory_curve(f, s, hz) + factory_groups(v, hz)) / 10);
    }
    f->loud = (float)(f->level * sqrt(power));
    f->hold = factory_at(2 * FACTORY_LOW_BAND);
    f->lowBand = factory_at(FACTORY_LOW_BAND).low;
    f->groups = v->groups;
    for (unsigned i = 0; i < f->groups; ++i) {
        const FactoryGroup *g = &v->group[i];
        if (i + 1 < f->groups) f->split[i] = factory_at(g->upTo);
        f->group[i].threshold = powf(10, g->threshold / 20);
        f->group[i].slope = g->left - 1;
        f->group[i].down = 1 - expf(-1000 / (g->down * (float)FACTORY_RATE));
        f->group[i].up = 1 - expf(-1000 / (g->up * (float)FACTORY_RATE));
        f->group[i].gain = powf(10, g->gain / 20);
    }
    for (unsigned i = 0; i < kFactoryBands; ++i) {
        const float most = powf(10, v->limit[i] / 20);
        if (most >= FACTORY_CEILING) continue;
        f->most[f->bands] = most;
        f->band[f->bands++] = factory_around(v->hz[i], factory_width(v->hz, i));
    }
    f->cutPair = factory_pair(&f->cut, &f->cut);
    for (unsigned i = 0; i < f->sections; ++i) for (unsigned t = 0; t < 2; ++t) f->pair[t][i] = factory_pair(&f->section[t][i], &f->section[!t][i]);
    for (unsigned i = 0; i < f->bands; ++i) f->bandPair[i] = factory_pair(&f->band[i], &f->band[i]);
    factory_reset(f);
}

static inline FactoryBoth factory_step(const FactoryPair *f, FactoryPast *p, FactoryBoth x)
{
    const FactoryBoth y = f->b0 * x + p->one;
    p->one = f->b1 * x - f->a1 * y + p->two;
    p->two = f->b2 * x - f->a2 * y;
    return y;
}
/* The low part is what comes back, the other one goes to HIGH. */
static inline FactoryBoth factory_split(const FactorySplit *f, FactorySplitPast *p, FactoryBoth x, FactoryBoth *high)
{
    const FactoryBoth low = factory_step(&f->low, &p->low[1], factory_step(&f->low, &p->low[0], x));
    *high = factory_step(&f->high, &p->high[1], factory_step(&f->high, &p->high[0], x));
    return low;
}
/* How strong the low band of X has been within the last 30 ms, for each side. */
static inline void factory_measure(const FactoryPair *band, FactoryPast *past, FactoryBoth *power, FactoryBoth x)
{
    x = factory_step(band, past + 1, factory_step(band, past, x));
    *power += (x * x - *power) * 0.0007;
}
/* Whether the maker's limits or his compressor take anything away just now. */
static inline bool factory_holds(const FactorySound *f)
{
    bool is = false;
    for (unsigned i = 0; i < f->bands; ++i) is |= f->bandGain[i] < 0.98f;
    for (unsigned i = 0; i < f->groups; ++i) is |= f->squeeze[i] < 0.98f;
    return is;
}
static inline float factory_peak(FactoryBoth v) { const float a = fabsf((float)v[0]), b = fabsf((float)v[1]); return a > b ? a : b; }
/* The gain for the frame that was put in kFactoryAhead frames ago, when one with a peak of PEAK comes in at AT. Step for step as in Loudness.h. */
static inline float factory_gain(FactoryLimiter *l, uint64_t at, float peak)
{
    const float need = peak > FACTORY_CEILING ? FACTORY_CEILING / peak : 1;
    if (l->count && at - l->lowAt[l->first] >= kFactoryAhead) { l->first = (l->first + 1) % kFactoryAhead; --l->count; }
    while (l->count && l->low[(l->first + l->count - 1) % kFactoryAhead] >= need) --l->count;
    const uint32_t end = (l->first + l->count++) % kFactoryAhead;
    l->low[end] = need;
    l->lowAt[end] = at;
    const float smallest = l->low[l->first], back = l->held + (1 - l->held) * 0.00015f;
    l->held = smallest < back ? smallest : back;
    l->sum += l->held - l->gains[at % kFactoryAhead];
    l->gains[at % kFactoryAhead] = l->held;
    return (float)(l->sum / kFactoryAhead);
}
/* What is left of a sound long ago, before it becomes too small to reckon with. */
static inline void factory_forget(FactoryPast *p, unsigned count)
{
    for (unsigned i = 0; i < count; ++i) for (unsigned s = 0; s < 2; ++s) if (fabs(p[i].one[s]) < 1e-18 && fabs(p[i].two[s]) < 1e-18) p[i].one[s] = p[i].two[s] = 0;
}
/* FRAMES of two sides, in place; what comes out was put in kFactoryAhead frames ago. VOLUME: from 0 to 1. TURNED: the machine is upside down and the driver changes the sides after this, so the left signal is for
 * the right speaker. */
static inline void factory_run(FactorySound *f, float *pcm, uint32_t frames, float volume, bool turned)
{
    factory_forget(f->past, f->sections);
    for (unsigned i = 0; i + 1 < f->groups; ++i) { factory_forget(f->splitPast[i].low, 2); factory_forget(f->splitPast[i].high, 2); factory_forget(&f->splitPast[i].turn, 1); }
    factory_forget(f->holdPast.low, 2);
    factory_forget(f->holdPast.high, 2);
    for (unsigned i = 0; i < 2; ++i) factory_forget(f->lowPast[i], 2);
    const FactoryPair *const row = f->pair[turned];
    for (uint32_t i = 0; i < frames; ++i, ++f->at) {
        const uint32_t slot = (uint32_t)(f->at % kFactoryAhead);
        FactoryBoth v, high;
        f->volume += (volume - f->volume) * 0.004f;
        for (unsigned s = 0; s < 2; ++s) { const float in = pcm[2 * i + s]; v[s] = in > -8.0f && in < 8.0f ? in : 0; }      /* also what is no number */
        v = factory_step(&f->cutPair, &f->cutPast, v);
        const FactoryBoth plain = v * (f->volume * FACTORY_LIFT);
        const float today = factory_gain(&f->today, f->at, factory_peak(plain));
        factory_measure(&f->lowBand, f->lowPast[1], f->power + 1, plain);
        for (unsigned k = 0; k < f->sections; ++k) v = factory_step(row + k, &f->past[k], v);
        if (f->groups) {
            FactoryBoth rest = v;
            v = (FactoryBoth){0, 0};
            for (unsigned k = 0; k < f->groups; ++k) {
                const bool last = k + 1 == f->groups;
                FactoryBoth part = rest;
                if (!last) part = factory_split(f->split + k, f->splitPast + k, rest, &rest);
                if (!slot) { f->before[k] = f->recent[k]; f->recent[k] = 0; }
                const float now = factory_peak(part);
                if (now > f->recent[k]) f->recent[k] = now;
                if (!(slot % 16)) {
                    const float loud = f->recent[k] > f->before[k] ? f->recent[k] : f->before[k];
                    f->wanted[k] = loud > f->group[k].threshold ? powf(loud / f->group[k].threshold, f->group[k].slope) : 1;
                }
                /* Both sides alike, or the picture would move. */
                f->squeeze[k] += (f->wanted[k] - f->squeeze[k]) * (f->wanted[k] < f->squeeze[k] ? f->group[k].down : f->group[k].up);
                if (k && !last) v = factory_step(&f->split[k].turn, &f->splitPast[k].turn, v);
                v += f->squeeze[k] * f->group[k].gain * part;
            }
        }
        v *= f->level * f->volume * FACTORY_LIFT;
        /* Down within some 2 ms, up again within a fifth of a second. */
        for (unsigned k = 0; k < f->bands; ++k) {
            const FactoryBoth part = factory_step(f->bandPair + k, &f->bandPast[k], v);
            const float now = factory_peak(part), old = f->peak[k] * 0.9998f;
            f->peak[k] = now > old ? now : old;
            const float wanted = f->peak[k] > f->most[k] ? f->most[k] / f->peak[k] : 1;
            f->bandGain[k] += (wanted - f->bandGain[k]) * (wanted < f->bandGain[k] ? 0.01f : 0.0002f);
            v += (f->bandGain[k] - 1) * part;
        }
        /* The low tones may get less than the rest. What comes out then lies between the rest alone and both together, so the limiter looks at both of these. */
        FactoryBoth low = factory_split(&f->hold, &f->holdPast, v, &high);
        for (unsigned s = 0; s < 2; ++s) if (!(fabs(low[s]) < 1e6 && fabs(high[s]) < 1e6)) low[s] = high[s] = 0;
        const float all = factory_peak(low + high), alone = factory_peak(high), ours = factory_gain(&f->ours, f->at, all > alone ? all : alone);
        factory_measure(&f->lowBand, f->lowPast[0], f->power, v);
        const FactoryBoth than = (f->power[0] + 1e-12) / (f->power[1] + 1e-12);
        const float room = 0.89f /* 1 dB to spare: the edge of the band is not sharp */ / sqrtf((float)(than[0] > than[1] ? than[0] : than[1])), back = f->room + (room - f->room) * 0.0001f;
        f->room = room < back ? room : back;
        const float most = today * f->room;
        /* At FACTORY_LOW_BAND there is a sixteenth of the low part's tone in the high part, and lower down less: so much less the low part gets, and the high part never so much that this alone would be too loud. */
        const float gain = ours < 17 * most ? ours : 17 * most, lows = most < gain ? most - (gain - most) / 16 : gain;
        for (unsigned s = 0; s < 2; ++s) {
            const float out = f->late[slot][0][s] * lows + f->late[slot][1][s] * gain;
            f->late[slot][0][s] = (float)low[s];
            f->late[slot][1][s] = (float)high[s];
            pcm[2 * i + s] = out > FACTORY_CEILING ? FACTORY_CEILING : out < -FACTORY_CEILING ? -FACTORY_CEILING : out;
        }
    }
}

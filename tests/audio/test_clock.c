/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
 * The sound plug-in's time against a sound service that takes this machine's clock for a Mac's. SERVICE is ours, after what macOS 27.2's does with the beats (HALS_IOClock, read only), as far as it
 * matters here: 24 MHz in the place of 19.2, the one-pole filter, and when it gives the clock up. */
#include "../../drivers/audio/hal/SurfaceAudioPlugIn.c"
#include <assert.h>
#include <stdio.h>
#define TICKS 19200000.0
enum { stepUs = 2500 };
/* It goes by the beat before the last one, and by the time between that and the one before it. */
typedef struct { bool stable, second; unsigned n, lost; double rate, sample; UInt64 host, before, older; } Service;
static const double nominal = 24000000.0 / 48000;
static void restart(Service *s, double sample, UInt64 host)
{
    const UInt64 beat = (UInt64)(nominal * M8_BEAT);
    *s = (Service){.stable = s->stable, .n = 1, .lost = s->lost, .rate = nominal, .sample = sample, .host = host, .before = host - beat, .older = host - 2 * beat};
}
static void hears(Service *s, double sample, UInt64 host)
{
    if ((s->n || s->second) && sample == s->sample && host == s->host) return;
    if (!s->n && !s->second) { if (s->stable) return restart(s, sample, host); s->sample = sample; s->host = host; s->second = true; return; }
    if (s->second) { s->second = false; s->before = s->host; s->older = 2 * s->host - host; s->n = 1; s->rate = (double)(s->before - s->older) / M8_BEAT; s->sample = sample; s->host = host; return; }
    const UInt64 least = s->n < 4 ? s->host + 1 : s->stable ? s->host + (UInt64)(s->rate * M8_BEAT) - 48000 : s->host + (s->host - s->before) / 10;
    if (sample != s->sample + M8_BEAT || host < least) { ++s->lost; return restart(s, sample, host); }
    ++s->n;
    s->older = s->before; s->before = s->host; s->sample = sample; s->host = host;
    const double old = s->n < 5 ? 0.25 : s->n < 9 ? 0.5 : s->n < 17 ? 0.75 : 0.9;
    s->rate = old * s->rate + (1 - old) * (double)(s->before - s->older) / M8_BEAT;
}
static M8AudioStatus status;
static const UInt64 from = 7000000000ull;
/* The driver's beat at US microseconds after the beginning. EARLY: until 27.3-1.1.24 the first one came too soon. */
static void drives(unsigned us, unsigned earlyUs)
{
    const unsigned beats = (us + earlyUs) / 300000;
    status.beatFrames = (uint64_t)beats * M8_BEAT;
    status.beatTime = beats ? from + (UInt64)((beats * 300000.0 - earlyUs) * TICKS / 1e6) : from;
}
static Service play(bool stable, bool two, unsigned earlyUs, unsigned seconds, unsigned *wrong, unsigned *silent)
{
    Service s = {.stable = stable, .rate = nominal};
    *wrong = *silent = 0;
    drives(0, earlyUs);
    if (two) newcomer(&gDevices[M8Playback], 41, true);
    for (unsigned us = 0; us < seconds * 1000000u; us += stepUs) {
        Float64 sample; UInt64 host, seed;
        drives(us, earlyUs);
        assert(!GetZeroTimeStamp(NULL, kSpeakers, 41, &sample, &host, &seed));
        hears(&s, sample, host);
        if (!s.n) *silent += stepUs; else if (fabs(s.rate / nominal - TICKS / 24000000) > 0.002) *wrong += stepUs;
    }
    return s;
}
int main(void)
{
    unsigned wrong, silent;
    gHostTicksPerFrame = TICKS / 48000;
    status.running = 1;
    for (unsigned i = 0; i < 2; ++i) { gDevices[i].status = &status; gDevices[i].users = 1; }
    /* As measured with 27.3-1.1.24: the microphones' clock is given up every fourth beat and never right; the speakers' comes right after some seconds. */
    Service s = play(true, false, 0, 60, &wrong, &silent);
    printf("before, microphones: given up %u times in 60 s, wrong for %.1f s\n", s.lost, wrong / 1e6);
    /* The very rates that were measured, a beat after each other. */
    {
        Service m = {.stable = true, .rate = nominal};
        static const double seen[8] = {1, 1, 0.85, 0.8125, 1, 1, 0.85, 0.8125};
        for (unsigned i = 0; i < 8; ++i) { drives(i * 300000, 0); hears(&m, (double)status.beatFrames, status.beatTime); assert(fabs(m.rate / nominal - seen[i]) < 1e-3); }
    }
    assert(s.lost > 40 && wrong > 50000000);
    s = play(true, false, 61000, 60, &wrong, &silent);
    printf("before, speakers: given up %u times, wrong for %.1f s\n", s.lost, wrong / 1e6);
    assert(!s.lost && wrong > 1000000 && fabs(s.rate / nominal - 0.8) < 1e-4);
    /* Now: right with the second question, and it stays so. */
    s = play(false, true, 0, 60, &wrong, &silent);
    printf("now: given up %u times, wrong for %.1f s, %.1f ms until it begins\n", s.lost, wrong / 1e6, silent / 1e3);
    assert(!s.lost && !wrong && silent <= stepUs);
    /* Somebody else begins while it plays, at any moment: he waits for no beat, and the first one is not disturbed. */
    for (unsigned at = 0; at < 300000; at += 7500) {
        Service one = {.rate = nominal}, two = {.rate = nominal};
        newcomer(&gDevices[M8Playback], 7, true);
        for (unsigned us = 0; us < 3000000; us += stepUs) {
            Float64 sample; UInt64 host, seed;
            drives(us, 0);
            if (us == 1000000 / stepUs * stepUs + at) newcomer(&gDevices[M8Playback], 0, true);
            assert(!GetZeroTimeStamp(NULL, kSpeakers, 7, &sample, &host, &seed)); hears(&one, sample, host);
            if (us < 1000000 + at) continue;
            assert(!GetZeroTimeStamp(NULL, kSpeakers, 0, &sample, &host, &seed)); hears(&two, sample, host);
            assert(us < 1000000 + at + stepUs || (two.n && fabs(two.rate / nominal - 0.8) < 1e-3));
        }
        assert(!one.lost && !two.lost && fabs(one.rate / nominal - 0.8) < 1e-3);
    }
    /* Who ends leaves no place behind, and the other device has a table of its own. */
    for (unsigned i = 0; i < 100; ++i) { newcomer(&gDevices[M8Capture], i, true); if (i % 3) newcomer(&gDevices[M8Capture], i, false); else newcomer(&gDevices[M8Capture], i, false); }
    for (unsigned i = 0; i < kNewcomers; ++i) assert(!gNew[M8Capture][i] && !gNew[M8Playback][i]);
    for (unsigned i = 0; i < 2 * kNewcomers; ++i) newcomer(&gDevices[M8Capture], i, true);
    Float64 sample; UInt64 host, seed;
    drives(900000, 0);
    assert(!GetZeroTimeStamp(NULL, kMicrophones, 2 * kNewcomers - 1, &sample, &host, &seed) && sample == 4 * M8_BEAT);     /* no place: as if it had been told */
    assert(!GetZeroTimeStamp(NULL, kMicrophones, 3, &sample, &host, &seed) && sample == 3 * M8_BEAT);
    assert(!GetZeroTimeStamp(NULL, kMicrophones, 3, &sample, &host, &seed) && sample == 4 * M8_BEAT);
    printf("PASS\n");
    return 0;
}

/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
 * What the sound plug-in writes for the speakers, sample by sample: without values, with values that are refused, and with debug.surface_voice at 0 it is exactly the old sound; values that come while
 * something plays are taken with the next piece. And the maker's sound (FactorySound.h), with values that are made up. The driver is a page of memory here. */
#include "../../drivers/audio/hal/SurfaceAudioPlugIn.c"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
enum { Piece = 512, Pieces = 200 };
static _Alignas(16) uint8_t page[M8_PAGE_BYTES];
static M8AudioStatus *status = (M8AudioStatus *)(void *)page;
static M8VoiceValues *values = (M8VoiceValues *)(void *)(page + M8VoiceAt);
static M8FactoryValues *maker = (M8FactoryValues *)(void *)(page + M8FactoryAt);
static M8AudioClient client;
static int16_t ring[2 * M8_CAPACITY], heard[2 * Piece * Pieces], old[2 * Piece * Pieces], factory[2 * Piece * Pieces];
static bool places;             /* the other sound: every place of kFactoryPlaces, as loud as it weighs */
static double amplitude[kFactoryPlaces];
static void sound(float *to, unsigned piece)
{
    if (!amplitude[0]) for (unsigned k = 0; k < kFactoryPlaces; ++k) { const double x = pow(FACTORY_LOW_CUT / factory_place(k), 4); amplitude[k] = 0.05 * sqrt(factory_weight(k) * (1 + x)); }    /* what the low cut takes is given before */
    for (unsigned i = 0; places && i < Piece; ++i) {
        const double t = (piece * Piece + i) / 48000.0;
        double v = 0;
        for (unsigned k = 0; k < kFactoryPlaces; ++k) v += amplitude[k] * sin(2 * M_PI * factory_place(k) * t + k * k);
        to[2 * i] = to[2 * i + 1] = (float)v;
    }
    if (!places) for (unsigned i = 0; i < Piece; ++i) { const double t = (piece * Piece + i) / 48000.0; to[2 * i] = (float)(0.4 * sin(2 * M_PI * 230 * t) + 0.3 * sin(2 * M_PI * 3100 * t)); to[2 * i + 1] = (float)(0.5 * sin(2 * M_PI * 700 * t)); } }
/* What the version before did. */
static void before(void)
{
    static Loudness l; float pcm[2 * Piece];
    loudness_reset(&l);
    for (unsigned p = 0; p < Pieces; ++p) { sound(pcm, p); loudness_run(&l, pcm, Piece, gGain); for (unsigned i = 0; i < 2 * Piece; ++i) old[2 * Piece * p + i] = floatToS16(pcm[i]); }
}
static void give(M8VoiceValues now, uint32_t serial, uint32_t parts)
{
    const uint32_t turn = (values->turn | 1) + 1;
    now.serial = serial; now.parts = parts; now.turn = turn; *values = now;
}
static void begins(void)
{
    Device *d = &gDevices[M8Playback];
    memset(status, 0, sizeof(*status)); memset(&client, 0, sizeof(client));
    status->running = 1;
    d->status = status; d->client = &client; d->samples = ring; d->cursor = 0; d->users = 1;
    memset(&gValues, 0, sizeof(gValues)); gValues.turn = 1; gWhy = VoiceFine; gMaker.serial = 0;
    (void)voiceNews(d, true); factoryBegins(d); gNews = false; voiceTurn(); gVoice.fade = kFade;             /* as in StartIO */
}
static void plays(unsigned from, unsigned to)
{
    float pcm[2 * Piece];
    for (unsigned p = from; p < to; ++p) {
        sound(pcm, p);
        const uint64_t at = gDevices[M8Playback].cursor;
        assert(!DoIOOperation(NULL, kSpeakers, kOutStream, 1, kAudioServerPlugInIOOperationWriteMix, Piece, NULL, pcm, NULL));
        for (unsigned i = 0; i < Piece; ++i) { const uint32_t s = (uint32_t)(at + i) & (M8_CAPACITY - 1); heard[2 * (Piece * p + i)] = ring[2 * s]; heard[2 * (Piece * p + i) + 1] = ring[2 * s + 1]; }
        status->cursor = client.cursor;
    }
}
static bool same(unsigned from, unsigned to) { return !memcmp(heard + 2 * Piece * from, old + 2 * Piece * from, sizeof(int16_t) * 2 * Piece * (to - from)); }
/* The maker's values, made up: a curve, other on the right than on the left, a limit, two groups. */
static FactoryValues tuning(float left, float right)
{
    FactoryValues v;
    memset(&v, 0, sizeof(v));
    memcpy(v.mark, FACTORY_MARK, 8);
    v.bytes = sizeof(v);
    for (unsigned i = 0; i < kFactoryBands; ++i) { v.hz[i] = 60.f * powf(1.35f, (float)i); v.curve[0][i] = i % 3 ? left : 0; v.curve[1][i] = i % 3 ? right : 0; }
    v.limit[2] = -20;
    v.groups = 2;
    v.group[0] = (FactoryGroup){900, -15, 0.45f, 6, 55, 1};
    v.group[1] = (FactoryGroup){0, -15, 0.45f, 6, 55, 0};
    v.sum = factory_sum(&v);
    return v;
}
static void tuned(const FactoryValues *v, uint32_t serial, uint32_t parts, bool crossed)
{
    const uint32_t turn = (values->turn | 1) + 1;
    maker->serial = serial; maker->bytes = v ? sizeof(*v) : 0; maker->crossed = crossed;
    if (v) memcpy(maker->values, v, sizeof(*v));
    values->parts = parts; values->turn = turn;
}
/* What it would be, reckoned apart. */
static void alone(const FactoryValues *v, bool turned)
{
    static FactorySound f; float pcm[2 * Piece];
    factory_prepare(&f, v);
    for (unsigned p = 0; p < Pieces; ++p) { sound(pcm, p); factory_run(&f, pcm, Piece, gGain, turned); for (unsigned i = 0; i < 2 * Piece; ++i) factory[2 * Piece * p + i] = floatToS16(pcm[i]); }
}
static void waits(void) { const struct timespec ms = {0, 1000000}; for (unsigned i = 0; i < 2000 && atomic_load(&gAsked); ++i) nanosleep(&ms, NULL); assert(!atomic_load(&gAsked)); }
/* The first N pieces after FROM in which something other than WAS is to come: the helper may need some pieces, and none of them is a break. */
static void until(unsigned from, unsigned to) { plays(from, from + 1); waits(); plays(from + 1, to); }
static double power(const int16_t *of, unsigned from, unsigned to, unsigned side) { double sum = 0; for (unsigned i = Piece * from; i < Piece * to; ++i) sum += (double)of[2 * i + side] * of[2 * i + side]; return 10 * log10(sum / (Piece * (to - from)) + 1e-9); }
static void makers(void)
{
    const M8VoiceValues none = {0}, good = {.way = {1, 1}, .ceiling1000 = {500, 800, 700}, .sections = 1, .section = {{3, M8VoicePeak, 30000, 1000, -600}}};
    const FactoryValues a = tuning(-5, -9), b = tuning(-2, -2);
    FactoryValues wrong = a; wrong.limit[3] = 7; wrong.sum = factory_sum(&wrong);
    memset(maker, 0, sizeof(*maker));
    /* Switched on without values, and with refused ones: the old sound to the last bit. */
    give(none, 0, M8VoiceFactory); begins(); plays(0, Pieces); assert(same(0, Pieces) && !client.factorySerial);
    tuned(&wrong, 1, M8VoiceFactory | M8VoiceRound, false); begins(); plays(0, Pieces); assert(same(0, Pieces) && client.factorySerial == 1 && client.factoryWhy == 6);
    tuned(&a, 2, M8VoiceFactory, false); ++maker->values[200]; begins(); plays(0, 20); assert(same(0, 20) && client.factoryWhy == 3);
    /* There, and off: looked at, and the old sound. */
    tuned(&a, 3, 0, false); begins(); plays(0, Pieces); assert(same(0, Pieces) && client.factorySerial == 3 && !client.factoryWhy);
    /* On: that and nothing else, whatever there is of measured values, also refused ones. */
    alone(&a, false);
    tuned(&a, 3, M8VoiceFactory, false); begins(); plays(0, Pieces); assert(!memcmp(heard, factory, sizeof(heard)) && !same(0, 20));
    M8VoiceValues bad = good; bad.way[0] = 5;
    give(good, 1, M8VoiceFactory); begins(); plays(0, Pieces); assert(!memcmp(heard, factory, sizeof(heard)) && client.voiceSerial == 1 && !client.voiceWhy);
    give(bad, 2, M8VoiceFactory); begins(); plays(0, Pieces); assert(!memcmp(heard, factory, sizeof(heard)) && client.voiceWhy);
    /* The picture on its head: each speaker keeps its curve, so the left signal gets the right one's. */
    const double l = power(factory, 100, Pieces, 0), r = power(factory, 100, Pieces, 1);
    alone(&a, true);
    tuned(&a, 3, M8VoiceFactory, true); begins(); plays(0, Pieces); assert(!memcmp(heard, factory, sizeof(heard)));
    assert(fabs(power(factory, 100, Pieces, 0) - l) > 1 && fabs(power(factory, 100, Pieces, 1) - r) > 1);
    /* While it plays: on, other values, turned, refused ones, and off. The helper does the work; nothing is cut anywhere. */
    give(none, 0, 0); tuned(NULL, 0, 0, false); begins(); plays(0, 10); assert(same(0, 10));
    tuned(&a, 4, M8VoiceFactory, false); until(10, 40); assert(gPlays && client.factorySerial == 4 && !client.factoryWhy);
    const FactorySound *const was = gPlays;
    tuned(&b, 5, M8VoiceFactory, false); until(40, 70); assert(gPlays && gPlays != was && client.factorySerial == 5);
    tuned(&b, 5, M8VoiceFactory | M8VoiceRound, true); plays(70, 90); assert(gPlays && gTurned && gParts == 36);
    ++values->turn; maker->serial = 9; plays(90, 92); assert(gPlays && client.factorySerial == 5); maker->serial = 5; ++values->turn;
    tuned(&wrong, 6, M8VoiceFactory, false); until(92, 110); assert(!gPlays && !gParts && client.factorySerial == 6 && client.factoryWhy == 6);
    tuned(&a, 7, M8VoiceFactory, false); until(110, 130); assert(gPlays);
    tuned(&a, 7, 0, false); plays(130, Pieces); assert(!gPlays);
    for (unsigned i = 2 * Piece * 180; i < 2 * Piece * Pieces; ++i) assert(abs(heard[i] - old[i]) <= 1);
    int steepest = 0, step = 0;
    for (unsigned i = 2; i < 2 * Piece * Pieces; ++i) { const int x = abs(heard[i] - heard[i - 2]), y = abs(old[i] - old[i - 2]); if (x > step) step = x; if (y > steepest) steepest = y; }
    assert(step < steepest * 1.05);
    /* The counters: what goes through the maker's filters and nothing else; and his limits and his compressor, which comes before the volume, take something away. */
    give(none, 0, 0); tuned(&a, 7, 0, false); begins(); plays(0, 20);
    const uint64_t through = client.factoryFrames, held = client.factoryHeld;
    plays(20, 40); assert(client.factoryFrames == through && client.factoryHeld == held);
    tuned(&a, 7, M8VoiceFactory | M8VoiceRound, false); plays(40, 41); plays(41, 81); assert(client.factoryFrames >= through + 40 * Piece && client.factoryFrames <= through + 41 * Piece && client.factoryHeld > held + 20 * Piece);
    /* What is no change is none: the maker's values come, or come again, while a measured sound plays, and that one goes on; measured ones come while the maker's plays, and that one does. */
    give(good, 1, M8VoiceAll); tuned(&a, 7, M8VoiceAll, false); begins(); plays(0, 10);
    tuned(&b, 10, M8VoiceAll, false); for (unsigned p = 10; p < 30; ++p) { plays(p, p + 1); waits(); assert(!gOther && gVoice.fade == kFade); }
    assert(gVoice.parts == 3 && !gPlays && client.factorySerial == 10);
    tuned(&b, 10, M8VoiceFactory, false); plays(30, 40); assert(gPlays && gVoice.fade == kFade);
    give(bad, 2, M8VoiceFactory | M8VoiceRound); plays(40, 41); assert(gPlays && !gOther && gVoice.fade == kFade && gParts == 36);
    /* Other values come while the sound goes down for a change: it stays down until the helper is done, and then the last ones play. In pieces of every size. */
    for (unsigned piece = 1; piece <= 4096; piece = piece * 3 + 1) {
        static float pcm[2 * 4096];
        unsigned quiet = 0, longest = 0, serial = 20;
        give(none, 0, M8VoiceFactory); tuned(&a, serial, M8VoiceFactory, false); begins();
        for (unsigned at = 0; at < 30000; at += piece) {
            if (at < 12000 && at + piece >= 12000) tuned(&b, ++serial, M8VoiceFactory, false);
            if (at < 12200 && at + piece >= 12200) tuned(&a, ++serial, M8VoiceFactory, true);
            for (unsigned i = 0; i < piece; ++i) pcm[2 * i] = pcm[2 * i + 1] = (float)(0.1 * sin(2 * M_PI * 1000 * (at + i) / 48000));
            voicePlay(&gDevices[M8Playback], pcm, piece);
            waits();
            for (unsigned i = 0; i < piece; ++i) { assert(fabsf(pcm[2 * i]) <= LOUD_CEILING); if (fabsf(pcm[2 * i]) < 0.005f) ++quiet; else quiet = 0; if (at + i > 4000 && quiet > longest) longest = quiet; }
        }
        assert(gPlays && gTurned && gOf == serial && gVoice.fade == kFade && longest < 3 * kFade + 2 * piece);
    }
    /* For a comparison: the old sound, and the measured one, no louder than the maker's. Heard with all places at once, each as loud as it weighs. */
    gGain = volumeGain(0.3f);
    places = true;
    before();
    double loud[4];
    const unsigned parts[4] = {M8VoiceFactory, M8VoiceEven, M8VoiceEven | M8VoiceBends, 0};
    for (unsigned i = 0; i < 4; ++i) { give(good, 3, parts[i]); tuned(&a, 7, parts[i], false); begins(); plays(0, Pieces); loud[i] = 10 * log10((pow(10, power(heard, 50, Pieces, 0) / 10) + pow(10, power(heard, 50, Pieces, 1) / 10)) / 2); }
    printf("the maker's sound against the old one: %+.2f dB; turned down for the comparison: the old one %+.2f, the measured one %+.2f dB beside it\n", loud[0] - loud[3], loud[1] - loud[0], loud[2] - loud[0]);
    assert(loud[0] < loud[3] - 2 && fabs(loud[1] - loud[0]) < 0.3 && fabs(loud[2] - loud[0]) < 0.3 && gDown == 1);
    /* Without the maker's values there is nothing to compare with, and nothing is turned down. */
    tuned(&wrong, 8, M8VoiceEven, false); begins(); plays(0, Pieces); assert(same(0, Pieces));
    places = false;
    for (unsigned i = 0; i < 2 * Piece * Pieces; ++i) assert(abs(heard[i]) <= (int)(LOUD_CEILING * 32767) + 2);
}
int main(void)
{
    const M8VoiceValues good = {.way = {1, 1}, .ceiling1000 = {500, 800, 700}, .sections = 1, .section = {{3, M8VoicePeak, 30000, 1000, -600}}};
    M8VoiceValues wrong = good; wrong.section[0].hz10 = 2500; wrong.section[0].db100 = 500;
    gGain = volumeGain(0.8f);
    before();
    const M8VoiceValues none = {0};
    /* No values: the old sound to the last bit, also when the bit for values is set by itself. */
    begins(); plays(0, Pieces); assert(same(0, Pieces) && !client.voiceSerial);
    give(none, 0, M8VoiceBends); begins(); plays(0, Pieces); assert(same(0, Pieces));
    /* There, and off. */
    give(good, 1, 0); begins(); plays(0, Pieces); assert(same(0, Pieces) && client.voiceSerial == 1 && !client.voiceWhy);
    /* At work from the beginning, and not the old sound. */
    give(good, 1, M8VoiceBends); begins(); plays(0, 20); assert(!same(0, 20) && gVoice.bends == 1 && client.voiceSerial == 1);
    /* Refused as a whole: the old sound to the last bit, whatever the mask says. */
    give(wrong, 2, M8VoiceAll); begins(); plays(0, Pieces); assert(same(0, Pieces) && client.voiceSerial == 2 && client.voiceWhy == VoiceLow);
    /* While it plays: good ones are taken with the next piece, bad ones put the old sound back, and while they are being written nothing happens. */
    begins(); plays(0, 10); assert(same(0, 10));
    give(good, 3, M8VoiceAll); plays(10, 30); assert(client.voiceSerial == 3 && !client.voiceWhy && gVoice.parts == 3 && gVoice.bends == 1 && gParts == M8VoiceAll);
    ++values->turn; values->serial = 9; values->parts = 0; plays(30, 31); assert(client.voiceSerial == 3 && gVoice.parts == 3 && gParts == M8VoiceAll);
    give(wrong, 4, M8VoiceAll); plays(31, 40); assert(client.voiceSerial == 4 && client.voiceWhy == VoiceLow && !gVoice.parts && !gParts);
    give(good, 5, M8VoiceAll); plays(40, 41); assert(gVoice.parts == 3);
    /* Nowhere a cut: the largest step is that of the sound itself. */
    int steepest = 0, step = 0;
    for (unsigned i = 1; i < Piece * 41; ++i) { const int a = abs(heard[2 * i] - heard[2 * i - 2]), b = abs(old[2 * i] - old[2 * i - 2]); if (a > step) step = a; if (b > steepest) steepest = b; }
    assert(step < steepest * 1.05);
    /* The switch: back to the old sound, which is the very same again once what it remembers has gone. */
    give(good, 5, 0); plays(41, Pieces); assert(!gVoice.parts);
    for (unsigned i = 2 * Piece * 150; i < 2 * Piece * Pieces; ++i) assert(abs(heard[i] - old[i]) <= 1);
    /* For a comparison: the old sound, only quieter; and beside the new one the bit counts for nothing. */
    M8VoiceValues match = good; match.old100 = -200;
    give(match, 6, M8VoiceMatch); begins(); plays(0, Pieces); assert(!gVoice.parts && fabsf(gMatch - 0.7943f) < 1e-3f);
    { double a = 0, b = 0; for (unsigned i = 0; i < 2 * Piece * Pieces; ++i) { a += (double)heard[i] * heard[i]; b += (double)old[i] * old[i]; } assert(a < b && 10 * log10(b / a) < 2.1); }
    give(match, 6, M8VoiceAll); begins(); plays(0, 2); assert(gVoice.parts == 3);
    give(none, 0, M8VoiceMatch); begins(); plays(0, Pieces); assert(same(0, Pieces));
    /* Every size of a piece: a change takes 20 ms and not a whole piece, and saying the same again, rounding, or the chip's part is none. */
    for (unsigned piece = 1; piece <= 4096; piece = piece * 3 + 1) {
        static float pcm[2 * 4096];
        unsigned quiet = 0, longest = 0;
        give(good, 6, 0); begins(); gDevices[M8Playback].cursor = 0;
        for (unsigned at = 0, n = 0; at < 48000; at += piece, ++n) {
            if (at < 24000 && at + piece >= 24000) give(good, 6, M8VoiceBands);
            if (at > 30000) give(good, 6 + n % 2, M8VoiceBands | (n % 3 ? M8VoiceRound : M8VoiceSecond));
            for (unsigned i = 0; i < piece; ++i) pcm[2 * i] = pcm[2 * i + 1] = 0.1f;
            for (unsigned i = 0; i < piece; ++i) pcm[2 * i] = pcm[2 * i + 1] = (float)(0.1 * sin(2 * M_PI * 1000 * (at + i) / 48000));
            voicePlay(&gDevices[M8Playback], pcm, piece);
            for (unsigned i = 0; i < piece; ++i) { if (fabsf(pcm[2 * i]) < 0.02f) ++quiet; else quiet = 0; if (at + i > 4000 && quiet > longest) longest = quiet; }
        }
        assert(longest < 2 * kAhead + 300);         /* what the two limiters hold back, and the fades around it */
    }
    /* A page that is just being written when somebody begins: nothing of the sound before is left, and it is read with the next piece. */
    give(good, 8, M8VoiceAll); begins(); assert(gVoice.parts == 3);
    memset(values, 0, sizeof(*values)); values->turn = 3; begins(); assert(!gVoice.parts && !gParts);
    *values = good; values->serial = 9; values->parts = M8VoiceAll; values->turn = 4; plays(0, 2); assert(gVoice.parts == 3 && client.voiceSerial == 9);
    memset(values, 0, sizeof(*values));
    /* Rounding alone goes without a break. */
    give(none, 0, M8VoiceRound); begins(); plays(0, Pieces); for (unsigned i = 0; i < 2 * Piece * Pieces; ++i) assert(abs(heard[i] - old[i]) <= 2);
    /* Never beyond the ceiling, in all of it. */
    for (unsigned i = 0; i < 2 * Piece * Pieces; ++i) assert(abs(heard[i]) <= (int)(LOUD_CEILING * 32767) + 2);
    makers();
    printf("PASS\n");
    return 0;
}

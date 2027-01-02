/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
 * What the sound plug-in writes for the speakers, sample by sample: without values, with values that are refused, and with debug.surface_voice at 0 it is exactly the old sound; values that come while
 * something plays are taken with the next piece. The driver is a page of memory here. */
#include "../../drivers/audio/hal/SurfaceAudioPlugIn.c"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
enum { Piece = 512, Pieces = 200 };
static _Alignas(16) uint8_t page[M8_PAGE_BYTES];
static M8AudioStatus *status = (M8AudioStatus *)(void *)page;
static M8VoiceValues *values = (M8VoiceValues *)(void *)(page + M8VoiceAt);
static M8AudioClient client;
static int16_t ring[2 * M8_CAPACITY], heard[2 * Piece * Pieces], old[2 * Piece * Pieces];
static void sound(float *to, unsigned piece) { for (unsigned i = 0; i < Piece; ++i) { const double t = (piece * Piece + i) / 48000.0; to[2 * i] = (float)(0.4 * sin(2 * M_PI * 230 * t) + 0.3 * sin(2 * M_PI * 3100 * t)); to[2 * i + 1] = (float)(0.5 * sin(2 * M_PI * 700 * t)); } }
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
    memset(&gValues, 0, sizeof(gValues)); gValues.turn = 1; gWhy = VoiceFine;
    (void)voiceNews(d, true); voiceTurn(); gVoice.fade = kFade;             /* as in StartIO */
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
    printf("PASS\n");
    return 0;
}

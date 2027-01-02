/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
 * userspace/soundcheck/check.h against speakers, a room and two microphones that are made up; what is played goes through the sound plug-in's own chain first.
 *   soundcheck_model [short] [reversed] [lost] [values N N ...]      prints the report; VALUES: as in test_voice.c, works with the limiter in bands */
#include "../../userspace/soundcheck/check.h"
#include "../../drivers/audio/hal/Voice.h"
typedef struct { double b0, b1, b2, a1, a2, x1, x2, y1, y2; } Bq;
static double bq(Bq *q, double x) { const double y = q->b0 * x + q->b1 * q->x1 + q->b2 * q->x2 - q->a1 * q->y1 - q->a2 * q->y2; q->x2 = q->x1; q->x1 = x; q->y2 = q->y1; q->y1 = y; return y; }
static Bq hp(double f, double Q) { const double w = 2 * M_PI * f / Rate, c = cos(w), a = sin(w) / 2 / Q, n = 1 + a; return (Bq){(1 + c) / 2 / n, -(1 + c) / n, (1 + c) / 2 / n, -2 * c / n, (1 - a) / n, 0, 0, 0, 0}; }
static double gauss(void) { double s = 0; for (int i = 0; i < 12; ++i) s += (double)rand() / RAND_MAX; return s - 6; }
int main(int argc, char **argv)
{
    bool reversed = false, gone = false, brief = false, voiced = false;
    static M8VoiceValues of;
    static Voice voice;
    for (int i = 1; i < argc; ++i) {
        reversed |= !strcmp(argv[i], "reversed"); gone |= !strcmp(argv[i], "lost"); brief |= !strcmp(argv[i], "short");
        if (!strcmp(argv[i], "values")) { voiced = true; int32_t n[9 + 5 * M8VoiceSections] = {0}; for (int k = 0; ++i < argc && k < (int)(sizeof(n) / 4); ++k) n[k] = atoi(argv[i]); memcpy(of.way, n, sizeof(n)); }
    }
    if (voiced && voice_refuse(&of)) { printf("refused %u\n", voice_refuse(&of)); return 1; }
    static Plan p; static Loudness l;
    const double volume = -12;
    if (!plan(&p, volume, brief)) return 1;
    loudness_reset(&l); l.volume = (float)pow(10, volume / 20);
    const uint32_t total = p.frames + Rate * 2;
    float *out = calloc(total, 8), *mic = calloc(total, 8);
    memcpy(out, p.play, p.frames * 8);
    if (voiced) { voice_reset(&voice, &of); voice.parts = M8VoiceBends | M8VoiceBands; voice_run(&voice, out, total, (float)pow(10, volume / 20)); }
    else loudness_run(&l, out, total, (float)pow(10, volume / 20));
    double top = 0;
    for (uint32_t i = 0; i < 2 * total; ++i) { if (fabs(out[i]) > top) top = fabs(out[i]); out[i] = (float)((int)(out[i] * 32767)) / 32768; }
    fprintf(stderr, "%.1f s, the loudest frame %.1f dB\n", (double)p.frames / Rate, db(top));
    Bq sp[2] = {hp(420, 1.1), hp(420, 1.1)};
    enum { latency = 7000 };
    Section harsh = {0}, hole = {0};                   /* too much at 3.2 kHz, and a narrow hole that is not to be filled */
    section_set(&harsh, 3, SectionPeak, 3200, 1.2, 7); section_set(&hole, 3, SectionPeak, 1500, 7, -14);
    double *dry[2] = {calloc(total, 8), calloc(total, 8)};
    for (uint32_t i = 0; i < total; ++i) for (int s = 0; s < 2; ++s) {
        if (!s) { const Pair x = section_run(&hole, section_run(&harsh, (Pair){out[2 * i], out[2 * i + 1]})); out[2 * i] = (float)x[0]; out[2 * i + 1] = (float)x[1]; }
        double v = bq(&sp[s], out[2 * i + s]);
        v += 0.15 * v * v + 0.4 * v * v * v;
        dry[s][i] = s && reversed ? -v : v;
    }
    srand(9);
    static double room[2][2][4000];
    for (int s = 0; s < 2; ++s) for (int m = 0; m < 2; ++m) {
        room[s][m][s == m ? 14 : 27] = 0.05;
        for (int i = 300; i < 4000; ++i) room[s][m][i] = rand() % 40 ? 0 : 0.012 * gauss() * exp(-i / 1500.0);
    }
    for (int s = 0; s < 2; ++s) for (int m = 0; m < 2; ++m) for (int k = 0; k < 4000; ++k) if (room[s][m][k] != 0)
        for (uint32_t i = latency + k; i < total; ++i) mic[2 * i + m] += (float)(room[s][m][k] * dry[s][i - latency - k]);
    double low[2] = {0};
    for (uint32_t i = 0; i < total; ++i) for (int m = 0; m < 2; ++m) { low[m] += (gauss() * 2e-3 - low[m]) * 0.05; mic[2 * i + m] += (float)(low[m] * 3 + gauss() * 2e-4); }
    if (gone) memmove(mic + 2 * 24 * Rate, mic + 2 * (24 * Rate + 480), (total - 24 * Rate - 480) * 8);
    const Take t = {mic, total};
    report(&p, &t, stdout);
}

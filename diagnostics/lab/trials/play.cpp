// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// play quiet [SECONDS]           zeros go the whole way to the amplifiers, whose output stays switched off: no sound
// play tone LEVEL SECONDS HZ     a tone, faded in and out. LEVEL is what reaches the amplifiers, in dB below the loudest: -60 is hardly to be
//                                heard. More than -30 is refused here. Only with the user's word, and with the user there.
// The microphones listen at the same time; of what they hear only the strength of that one tone is worked out, and nothing is kept.
#include <math.h>
#include "Amps.h"
static constexpr uint32_t dataAt = 0x10000000, half = 16384;
static constexpr uint64_t dataFor = 1ull << 32 | dataAt;
static constexpr X1EArFormat stereo = {48000, 16, 2};
enum : unsigned { period = 480, periodBytes = period * 4, stride = 2048, slots = 8 };
static constexpr double macro = -24;        // the speaker block's own volume, as Codec.cpp sets it

struct Flow { uint32_t queue[64]{}; unsigned in = 0, out = 0, done = 0, bad = 0; };
struct Both { Flow play, take; };
static int graph(uint32_t op, bool take)
{
    const uint32_t device = take ? X1E_AR_SG_MIC : X1E_AR_SG_SPEAKER, stream = take ? X1E_AR_SG_CAPTURE : X1E_AR_SG_PLAY;
    const bool closing = op == X1E_AR_OP_GRAPH_STOP || op == X1E_AR_OP_GRAPH_CLOSE;
    int all = 0;
    for (uint32_t sg : {closing ? stream : device, closing ? device : stream}) {
        const int rc = talk.command(x1e_ar_graph_cmd(talk.packet, sizeof(talk.packet), Link::port, talk.token(), op, sg));
        if (rc && !all) all = rc;
        if (rc && !closing) break;
    }
    return all;
}
extern "C" int trial(Bench &b, int argc, char **argv)
{
    bench = &b;
    const bool tone = argc > 1 && !strcmp(argv[1], "tone");
    const double level = tone && argc > 2 ? atof(argv[2]) : -200, seconds = tone ? (argc > 3 ? atof(argv[3]) : 1) : (argc > 2 ? atof(argv[2]) : 1);
    const double hz = argc > 4 ? atof(argv[4]) : 440;
    if (!(level <= -30) || !(seconds > 0 && seconds <= 5) || !(hz >= 200 && hz <= 4000)) { printf("refused: too loud, too long, or a tone the speakers are not made for\n"); return 1; }
    const double amplitude = tone ? 32767 * pow(10, (level - macro) / 20) : 0;
    printf("%s, %.1f s; the largest sample is %.0f of 32767\n", tone ? "a tone" : "zeros, the amplifiers' output stays off", seconds, amplitude);

    int rc = 0;
    auto &out = talk.packet;
    const auto P = Link::port;
    if (!talk.audio) rc = step("audio system", talk.openAudio());
    if (!rc) rc = step("macro power", hardware(X1E_AR_HW_MACRO, true));
    if (!rc) rc = step("codec power", hardware(X1E_AR_HW_DCODEC, true));
    if (!rc) rc = step("clock", ticks(X1E_AR_CLK_TX_CORE_MCLK, 19200000));
    if (!rc) rc = step("amplifiers' clock", ticks(0x314, 19200000));
    surface8::Codec codec;
    if (!rc) { const auto p = platform(); rc = codec.bind(p); }
    if (!rc) { mark("microphones"); rc = step("microphones", codec.prepare(true)); }
    if (!rc) { mark("amplifiers"); rc = step("amplifiers", codec.prepare(false)); }
    if (!b.kept[6]) b.kept[6] = new Lab::Memory(lab.memory(16384 + 2 * half));
    auto &memory = *static_cast<Lab::Memory *>(b.kept[6]);
    for (uint32_t i = 0; i < memory.bytes; i += 8) *reinterpret_cast<volatile uint64_t *>(memory.data + i) = 0;
    __asm__ volatile("dsb sy" ::: "memory");
    volatile uint8_t *data = memory.data + 16384;
    Start::Stream way{dsp.registers, reinterpret_cast<volatile uint64_t *>(memory.data), memory.at, 4};
    if (!rc) {
        mark("way to the buffers");
        if (!(rc = int(way.map(dataAt, memory.at + 16384, 2 * half, Start::Stream::Plain))) && !(rc = int(way.open())) && !(rc = int(way.route(0x1001, 0x80))))
            rc = int(way.route(0x1061, 0x20));
        step("way to the buffers", rc);
    }
    uint32_t handle[2]{};
    for (unsigned t = 0; t < 2; ++t) if (!rc) rc = step("buffers", talk.command(x1e_ar_mem_map(out, sizeof(out), P, talk.token(), dataFor + t * half, half), &handle[t]));
    mark("streams");
    bool opened[2]{};
    if (!rc) { opened[1] = true; rc = step("open microphones", talk.command(x1e_ar_open_mic_device(out, sizeof(out), P, talk.token()))); }
    if (!rc) rc = step("set microphones", talk.command(x1e_ar_config_mic_device(out, sizeof(out), P, talk.token(), &stereo, 3)));
    if (!rc) rc = step("open taking", talk.command(x1e_ar_open_capture_stream(out, sizeof(out), P, talk.token())));
    if (!rc) rc = step("set taking", talk.command(x1e_ar_config_capture_stream(out, sizeof(out), P, talk.token(), &stereo)));
    if (!rc) { opened[0] = true; rc = step("open speakers", talk.command(x1e_ar_open_speaker_device(out, sizeof(out), P, talk.token()))); }
    if (!rc) rc = step("set speakers", talk.command(x1e_ar_config_speaker_device(out, sizeof(out), P, talk.token(), &stereo, 3)));
    if (!rc) rc = step("open playing", talk.command(x1e_ar_open_playback_stream(out, sizeof(out), P, talk.token())));
    if (!rc) rc = step("set playing", talk.command(x1e_ar_config_playback_stream(out, sizeof(out), P, talk.token(), &stereo)));
    if (!rc) rc = step("set playing's buffers", talk.command(x1e_ar_config_playback_shmem(out, sizeof(out), P, talk.token(), &stereo)));
    for (uint32_t op : {X1E_AR_OP_GRAPH_PREPARE, X1E_AR_OP_GRAPH_START}) for (bool take : {true, false}) if (!rc) rc = step("begin", graph(op, take));
    if (!rc) rc = step("microphones on", codec.enable(true));

    Both flows;
    talk.context = &flows;
    talk.finished = [](void *c, const X1EArAnswer &a, const uint8_t *, uint32_t) {
        auto &f = uint32_t(a.address) >= dataAt + half ? static_cast<Both *>(c)->take : static_cast<Both *>(c)->play;
        ++f.done;
        f.bad += a.status != 0;
        if (f.in - f.out < 64) f.queue[f.in++ % 64] = (a.token & 7) | (a.status ? 0 : a.data_bytes) << 8;
    };
    // Silence first, half a second of it, then the tone, then silence again.
    const unsigned before = 24000, body = unsigned(seconds * 48000), total = before + body + 12000, fade = 2400;
    unsigned made = 0;
    auto fill = [&](unsigned slot) {
        auto *to = reinterpret_cast<volatile int16_t *>(data + slot * stride);
        for (unsigned i = 0; i < period; ++i, ++made) {
            double v = 0;
            if (made >= before && made < before + body) {
                const unsigned at = made - before, left = body - at;
                const double edge = at < fade ? double(at) / fade : left < fade ? double(left) / fade : 1;
                v = amplitude * edge * sin(2 * M_PI * hz * at / 48000);
            }
            const int16_t one = int16_t(lrint(v));
            to[2 * i] = one;
            to[2 * i + 1] = one;
        }
        __asm__ volatile("dsb sy" ::: "memory");
        uint8_t p[96];
        return talk.send(p, x1e_ar_write(p, sizeof(p), P, talk.token(slot), dataFor + slot * stride, handle[0], periodBytes));
    };
    auto ask = [&](unsigned slot) {
        uint8_t p[96];
        return talk.send(p, x1e_ar_read(p, sizeof(p), P, talk.token(slot), dataFor + half + slot * stride, handle[1], periodBytes));
    };
    for (unsigned s = 0; !rc && s < 4; ++s) if (!(rc = step("play", fill(s)))) rc = step("take", ask(s));
    // The tone's strength in each twentieth of a second.
    double re[2]{}, im[2]{}, power[2]{};
    unsigned heard = 0, blocks = 0;
    float strength[2][200]{}, all[2][200]{};
    const double from = now();
    double checked = from;
    unsigned played = 0;
    bool amplifiers = false;
    while (!rc && played < total + 4 * period && now() - from < seconds * 1000 + 2500) {
        if ((rc = step("poll", talk.poll()))) break;
        // Only once zeros really arrive are the amplifiers let on, and long before the tone.
        if (tone && !amplifiers && played >= 4 * period) { mark("amplifiers' output on"); amplifiers = true; if ((rc = step("amplifiers' output", codec.enable(false)))) break; }
        while (!rc && flows.play.out != flows.play.in) { const uint32_t q = flows.play.queue[flows.play.out++ % 64]; played += period; rc = step("play", fill(q & 7)); }
        while (!rc && flows.take.out != flows.take.in) {
            const uint32_t q = flows.take.queue[flows.take.out++ % 64];
            auto *d = reinterpret_cast<volatile int16_t *>(data + half + (q & 7) * stride);
            for (unsigned i = 0; i < (q >> 8) / 4; ++i, ++heard) {
                const double w = 2 * M_PI * hz * heard / 48000, c = cos(w), s = sin(w);
                for (unsigned k = 0; k < 2; ++k) { const double v = d[2 * i + k] / 32768.0; re[k] += v * c; im[k] += v * s; power[k] += v * v; }
                if (heard % 2400 == 2399 && blocks < 200) {
                    for (unsigned k = 0; k < 2; ++k) {
                        strength[k][blocks] = float(10 * log10(2 * (re[k] * re[k] + im[k] * im[k]) / 2400 / 2400 + 1e-14));
                        all[k][blocks] = float(10 * log10(power[k] / 2400 + 1e-14));
                        re[k] = im[k] = power[k] = 0;
                    }
                    ++blocks;
                }
            }
            rc = step("take", ask(q & 7));
        }
        if (amplifiers && now() - checked > 100) { checked = now(); if ((rc = step("amplifiers in trouble", codec.check()))) break; }
        usleep(500);
    }
    const double took = now() - from;
    uint8_t pa[2]{}, state[2]{}, reason[2]{};
    for (unsigned i = 0; i < 2; ++i) { (void)codec.peek(i, 0x3430, pa[i]); (void)codec.peek(i, 0x3436, state[i]); (void)codec.peek(i, 0x3438, reason[i]); }
    mark("end");
    (void)codec.silence(false);
    usleep(20000);
    const int off = codec.mute(false);
    talk.finished = nullptr;
    codec.mute(true);
    b.faults("the buffers", &way);
    for (uint32_t op : {X1E_AR_OP_GRAPH_STOP, X1E_AR_OP_GRAPH_CLOSE}) for (unsigned t : {0u, 1u}) if (opened[t]) (void)step("end", graph(op, t));
    for (unsigned t = 0; t < 2; ++t) if (handle[t]) (void)talk.command(x1e_ar_mem_unmap(out, sizeof(out), P, talk.token(), handle[t]));
    const int gone = codec.release(false), quietly = codec.release(true);
    (void)ticks(0x314, 0);
    (void)ticks(X1E_AR_CLK_TX_CORE_MCLK, 0);
    (void)hardware(X1E_AR_HW_DCODEC, false);
    (void)hardware(X1E_AR_HW_MACRO, false);
    way.close();
    const auto &d = codec.diagnostics();
    printf("\nplayed %u buffers, %u bad, %.0f ms for %.0f ms of sound; heard %u frames, %u bad\n", flows.play.done, flows.play.bad, took, played / 48.0, heard, flows.take.bad);
    printf("amplifiers: output %u %u, state %#x %#x, reason %#x %#x; first error %d at %#llx; off %d, released %d %d, held off %d\n", pa[0] & 1, pa[1] & 1, state[0], state[1],
           reason[0], reason[1], d.firstError, d.failingAddress, off, gone, quietly, quiet);
    for (unsigned k = 0; k < 2; ++k) {
        printf("microphone %u, the tone (all) in dB per twentieth:", k);
        for (unsigned i = 0; i < blocks; ++i) printf(" %.0f(%.0f)", strength[k][i], all[k][i]);
        printf("\n");
    }
    if (!rc && (flows.play.bad || flows.play.done < total / period || off || gone || quietly)) rc = -3;
    if (!tone && ((pa[0] | pa[1]) & 1)) rc = -4;
    printf("%s\n", rc ? "FAILED" : "PASS");
    return rc;
}

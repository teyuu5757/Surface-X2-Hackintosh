// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// S seconds of the two microphones (default 2): how loud, how high. No sound is kept or sent: only numbers leave this trial.
#include <math.h>
#include "../Trial.h"
#include "../../../drivers/audio/Codec.h"

static Bench *bench;
#define talk (bench->talk)
#define dsp (bench->dsp)
#define lab (bench->lab)

// A regulator, by its place in the power processor: millivolts, on, and full power. Never off: others may use it as well.
static bool rail(uint32_t at, uint32_t millivolts)
{
    const uint32_t address[3] = {at, at + 8, at + 4}, data[3] = {millivolts, 7, 1};
    return dsp.request(address, data, 3);
}

static surface8::CodecPlatform codecPlatform()
{
    using namespace surface8;
    CodecPlatform p{};
    p.lease = [](void *, CodecLease, bool) { return true; };
    p.vote = [](void *, CodecSupply s, bool on) {
        return !on || (s == CodecSupply::L1B_1800 ? rail(0x40500, 1800) : s == CodecSupply::L15B_1800 ? rail(0x40700, 1800) : rail(0x41500, 1200));
    };
    p.read32 = [](void *, uint64_t at, uint32_t *v) { *v = lab.get(LabLpass, uint32_t(at - labPlaces[LabLpass].at)); return true; };
    p.write32 = [](void *, uint64_t at, uint32_t v) { lab.set(LabLpass, uint32_t(at - labPlaces[LabLpass].at), v); return true; };
    p.delayUs = [](void *, uint32_t us) { usleep(us); };
    p.surface2076 = p.confirmedMicRoute = true;
    return p;
}

static constexpr uint32_t dataAt = 0x10000000;                  // where the audio system finds the buffers
static constexpr uint64_t dataFor = 1ull << 32 | dataAt;        // with the number of its stream, 0x1001, in front
static constexpr X1EArFormat stereo = {48000, 16, 2};
enum : unsigned { period = 480, periodBytes = period * 4, stride = 2048, slots = 8 };

static int step(const char *name, int rc)
{
    if (rc) printf("  %s: %d (status %#x)\n", name, rc, talk.status);
    return rc;
}
static int graph(uint32_t op, uint32_t sg) { return talk.command(x1e_ar_graph_cmd(talk.packet, sizeof(talk.packet), Link::port, talk.token(), op, sg)); }
static int hardware(uint32_t block, bool on)
{
    return talk.command(x1e_ar_prm_vote(talk.packet, sizeof(talk.packet), X1E_AR_PRM_IID, talk.token(), block, on));
}
static int ticks(uint32_t clock, uint32_t hz)
{
    return talk.command(x1e_ar_prm_clock(talk.packet, sizeof(talk.packet), X1E_AR_PRM_IID, talk.token(), clock, hz, 1));
}

struct Taken {
    volatile int16_t *data;
    int16_t *all;
    unsigned have = 0, room, done = 0, bad = 0;
    uint32_t queue[64]{};
    unsigned in = 0, out = 0;
};

extern "C" int trial(Bench &b, int argc, char **argv)
{
    bench = &b;
    const int seconds = argc > 1 && atoi(argv[1]) > 0 && atoi(argv[1]) < 11 ? atoi(argv[1]) : 2;
    int rc = 0;
    surface8::Codec codec;
    Start::Stream *audioData = nullptr;
    if (!talk.audio) rc = step("audio system", talk.openAudio());
    if (!rc) rc = step("macro power", hardware(X1E_AR_HW_MACRO, true));
    if (!rc) rc = step("codec power", hardware(X1E_AR_HW_DCODEC, true));
    if (!rc) rc = step("clock", ticks(X1E_AR_CLK_TX_CORE_MCLK, 19200000));
    if (!rc) { const auto p = codecPlatform(); rc = codec.bind(p); }
    if (!rc && (rc = codec.prepare(true))) {
        const auto &d = codec.diagnostics();
        printf("  microphones: %d, at %#llx\n", rc, d.failingAddress);
    }
    const auto tables = lab.memory(4 * 4096), buffers = lab.memory(slots * stride);
    if (!rc) {
        audioData = new Start::Stream{dsp.registers, reinterpret_cast<volatile uint64_t *>(tables.data), tables.at, 4};
        if (!(rc = int(audioData->map(dataAt, buffers.at, buffers.bytes, Start::Stream::Plain))) && !(rc = int(audioData->open())) &&
            !(rc = int(audioData->route(0x1001, 0x80)))) rc = int(audioData->route(0x1061, 0x20));
        step("way to the buffers", rc);
    }
    uint32_t handle = 0;
    auto &out = talk.packet;
    const auto P = Link::port;
    if (!rc) rc = step("buffers", talk.command(x1e_ar_mem_map(out, sizeof(out), P, talk.token(), dataFor, slots * stride), &handle));
    if (!rc) rc = step("open device", talk.command(x1e_ar_open_mic_device(out, sizeof(out), P, talk.token())));
    if (!rc) rc = step("set device", talk.command(x1e_ar_config_mic_device(out, sizeof(out), P, talk.token(), &stereo, 3)));
    if (!rc) rc = step("open stream", talk.command(x1e_ar_open_capture_stream(out, sizeof(out), P, talk.token())));
    if (!rc) rc = step("set stream", talk.command(x1e_ar_config_capture_stream(out, sizeof(out), P, talk.token(), &stereo)));
    for (uint32_t op : {X1E_AR_OP_GRAPH_PREPARE, X1E_AR_OP_GRAPH_START})
        for (uint32_t sg : {X1E_AR_SG_MIC, X1E_AR_SG_CAPTURE}) if (!rc) rc = step(op == X1E_AR_OP_GRAPH_START ? "start" : "prepare", graph(op, sg));
    if (!rc) rc = step("microphones on", codec.enable(true));

    Taken t{reinterpret_cast<volatile int16_t *>(buffers.data), nullptr, 0, unsigned(seconds) * 48000};
    t.all = static_cast<int16_t *>(calloc(t.room, 4));
    talk.context = &t;
    talk.finished = [](void *c, const X1EArAnswer &a, const uint8_t *, uint32_t) {
        auto &t = *static_cast<Taken *>(c);
        const unsigned slot = a.token & 7;
        ++t.done;
        if (a.status) { ++t.bad; }
        if (t.in - t.out < 64) t.queue[t.in++ % 64] = slot | (a.status ? 0 : a.data_bytes) << 8;
    };
    auto ask = [&](unsigned slot) {
        uint8_t p[96];
        const uint32_t n = x1e_ar_read(p, sizeof(p), P, talk.token(slot), dataFor + slot * stride, handle, periodBytes);
        return talk.send(p, n);
    };
    const double from = now();
    for (unsigned s = 0; !rc && s < 4; ++s) rc = step("read", ask(s));
    double first = 0;
    while (!rc && t.have < t.room && now() - from < seconds * 1000 + 1500) {
        if ((rc = step("poll", talk.poll()))) break;
        while (t.out != t.in && !rc) {
            const uint32_t q = t.queue[t.out++ % 64], frames = (q >> 8) / 4;
            if (!first) first = now() - from;
            for (unsigned i = 0; i < frames && t.have < t.room; ++i, ++t.have)
                for (unsigned c = 0; c < 2; ++c) t.all[2 * t.have + c] = t.data[(q & 7) * stride / 2 + 2 * i + c];
            rc = step("read", ask(q & 7));
        }
        usleep(500);
    }
    const double took = now() - from;
    printf("%u buffers, %u bad, %u frames in %.0f ms, the first after %.1f ms\n", t.done, t.bad, t.have, took, first);
    // Loudness in parts of a second, and the strongest tone between 100 Hz and 4 kHz. Nothing else leaves this function.
    for (unsigned c = 0; c < 2 && t.have > 4800; ++c) {
        double sum = 0, dc = 0;
        int low = 0, high = 0;
        for (unsigned i = 4800; i < t.have; ++i) dc += t.all[2 * i + c];
        dc /= t.have - 4800;
        for (unsigned i = 4800; i < t.have; ++i) {
            const int v = t.all[2 * i + c];
            sum += (v - dc) * (v - dc);
            if (v < low) low = v;
            if (v > high) high = v;
        }
        printf("  microphone %u: middle %.1f, level %.1f dB, from %d to %d; tenths:", c, dc, 10 * log10(sum / (t.have - 4800) / 32768 / 32768 + 1e-12), low, high);
        for (unsigned b = 1; (b + 1) * 4800 <= t.have && b < 21; ++b) {
            double e = 0;
            for (unsigned i = b * 4800; i < (b + 1) * 4800; ++i) e += (t.all[2 * i + c] - dc) * (t.all[2 * i + c] - dc);
            printf(" %.0f", 10 * log10(e / 4800 / 32768 / 32768 + 1e-12));
        }
        double best = 0, at = 0;
        const unsigned n = t.have - 4800 < 16384 ? t.have - 4800 : 16384;
        for (double f = 100; f < 4000; f += 5) {
            double re = 0, im = 0;
            for (unsigned i = 0; i < n; i += 2) { const double v = t.all[2 * (4800 + i) + c] - dc, w = 2 * M_PI * f * i / 48000; re += v * cos(w); im += v * sin(w); }
            if (re * re + im * im > best) { best = re * re + im * im; at = f; }
        }
        printf("; strongest %.0f Hz\n", at);
    }
    free(t.all);
    b.faults("the buffers", audioData);
    talk.finished = nullptr;
    codec.mute(true);
    for (uint32_t op : {X1E_AR_OP_GRAPH_STOP, X1E_AR_OP_GRAPH_CLOSE}) for (uint32_t sg : {X1E_AR_SG_CAPTURE, X1E_AR_SG_MIC}) (void)graph(op, sg);
    if (handle) (void)talk.command(x1e_ar_mem_unmap(talk.packet, sizeof(talk.packet), Link::port, talk.token(), handle));
    codec.release(true);
    (void)ticks(X1E_AR_CLK_TX_CORE_MCLK, 0);
    (void)hardware(X1E_AR_HW_DCODEC, false);
    (void)hardware(X1E_AR_HW_MACRO, false);
    if (audioData) audioData->close();
    printf("%s\n", rc || t.have < t.room ? "FAILED" : "PASS: the microphones record");
    return rc;
}

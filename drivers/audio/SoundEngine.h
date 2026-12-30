// SPDX-License-Identifier: BSD-2-Clause-Patent
// 27.3-0.1.9. The speakers and the microphones, from and to one period (10 ms) of samples at a time, once the audio processor runs. One thread
// calls everything here; step() at least every few milliseconds while a side is on.
//
// The order and the packets are those of our Engine.cpp of 2026-12-27 (branch surface-pro-x2e-m8), after Guoguang's X1EAudioEngine.h (eaa3489,
// BSD-2-Clause-Patent). The amplifiers and the microphones are Codec.cpp's.
//
// Rules that were measured: nothing in the audio block is touched before its power and clocks are voted for; the amplifiers' output is
// switched on only when silence already flows, and off before it ends.
#pragma once
#include "AdspLink.h"
#include "Codec.h"

namespace surface8 {
// Starts the processor and the link. OWN: the processor's own way to its memory, kept for as long as it runs.
template<class Board> struct AdspBegin {
    using Dsp = AdspStart<Board>;
    using Link = AdspLink<Board>;
    enum Why : int { Fine = 0, NoWay = -651, Late = -652, Died = -653 };
    // WORDS: room for 16384 of them. MARK is told before each step what comes.
    static int run(Dsp &dsp, Link &talk, typename Dsp::Stream &own, uint32_t *words, void (*mark)(void *, const char *), void *context)
    {
        int rc;
        unsigned have = 0;
        mark(context, "prepare");
        if ((rc = dsp.prepare())) return rc;
        mark(context, "tree");
        if ((rc = dsp.load(0))) return rc;
        if (!(have = dsp.wants(1, words, 16384))) return NoWay;
        if ((rc = dsp.allow(own, words, have))) return rc;
        mark(context, "start");
        if ((rc = dsp.go(0)) || (rc = dsp.load(1)) || (rc = dsp.go(1))) return rc;
        uint32_t state = 0;
        for (unsigned i = 0; i < 500 && (state & 7) != 6; ++i) {
            if ((state = dsp.look()) & 1) return Died;
            dsp.b.pause(10000);
        }
        if (!(state & 2)) return Late;
        dsp.voted = !dsp.vote(false);       // it votes for itself now
        dsp.running = true;
        mark(context, "link");
        if ((rc = talk.open()) || (rc = talk.openRouter())) return rc;
        mark(context, "sound");
        return talk.openAudio();
    }
};

template<class Board> struct SoundEngine {
    using Dsp = AdspStart<Board>;
    using Link = AdspLink<Board>;
    using Stream = typename Dsp::Stream;
    enum Side : unsigned { Play, Take, Sides };
    enum Why : int { Fine = 0, Late = -661 };
    enum : unsigned { period = 480, periodBytes = period * 4, stride = 2048, slots = 8, flight = 4, tablePages = 4 };
    // Left to right, in one period.
    static void swap(int16_t *of) { for (unsigned i = 0; i < period; ++i) { const int16_t left = of[2 * i]; of[2 * i] = of[2 * i + 1]; of[2 * i + 1] = left; } }
    static constexpr uint32_t dataAt = 0x10000000, half = 16384, need = tablePages * 4096 + 2 * half;
    static constexpr uint64_t dataFor = 1ull << 32 | dataAt;        // with the number of the stream, 0x1001, in front
    static constexpr X1EArFormat stereo = {48000, 16, 2};
    static constexpr uint32_t speakerClock = 0x314;
    // The other side of the samples. PULL fills one period, or says that there is none. BEAT: periods done since on(), and when.
    struct Ports {
        void *context;
        bool (*pull)(void *, int16_t *to);
        void (*push)(void *, const int16_t *from, unsigned frames);
        void (*beat)(void *, unsigned side, uint64_t periods, uint64_t now);
    };
    struct Path {
        bool open, device, stream, power;
        uint32_t handle;
        uint32_t queue[16];
        unsigned in, out;
        uint64_t done, bad, empty, last;        // LAST: when something came back, in microseconds
    };

    Dsp &dsp;
    Link &talk;
    Board &b;
    typename Board::Memory memory;
    Ports ports;
    Stream way;
    Codec codec{};
    Path paths[Sides]{};
    bool bound = false, routed = false, output = false;
    unsigned votes = 0;
    int8_t volume;
    uint64_t looked = 0;
    int16_t one[2 * period]{};

    // MEMORY: NEED bytes. VOLUME: of the speaker block, in dB, 0 at the most.
    SoundEngine(Dsp &d, Link &l, typename Board::Memory m, const Ports &p, int8_t v)
        : dsp(d), talk(l), b(d.b), memory(m), ports(p), way(d.registers, reinterpret_cast<volatile uint64_t *>(m.data), m.at, tablePages), volume(v) {}

    bool busy() const { return paths[Play].open || paths[Take].open; }
    int on(Side s)
    {
        if (paths[s].open) return Fine;
        paths[s] = {};
        paths[s].open = true;
        const int rc = begin(s);
        if (rc) (void)off(s);
        return rc;
    }
    int off(Side s)
    {
        Path &p = paths[s];
        if (!p.open) return Fine;
        int rc = Fine;
        auto also = [&](int x) { if (x && !rc) rc = x; };
        if (s == Play && output) { also(codec.silence(false)); b.pause(20000); }
        if (s == Play) { also(codec.mute(false)); output = false; } else also(codec.mute(true));
        for (uint32_t op : closing) {
            if (p.stream) (void)graph(op, streams[s]);
            if (p.device) (void)graph(op, devices[s]);
        }
        if (p.handle) (void)talk.command(x1e_ar_mem_unmap(talk.packet, sizeof(talk.packet), Link::port, talk.token(), p.handle));
        if (p.power) also(codec.release(s == Take));
        p = {};
        if (!busy()) power(0);
        return rc;
    }
    // Both sides off whatever they say, and the way to the memory closed: before the processor is stopped.
    void end()
    {
        (void)off(Play);
        (void)off(Take);
        talk.finished = nullptr;
        if (routed) { b.alone(true); way.close(); b.alone(false); }
        routed = false;
    }
    int step()
    {
        int rc = talk.poll();
        if (rc) return rc;
        const uint64_t now = b.now();
        for (unsigned s = 0; s < Sides; ++s) {
            Path &p = paths[s];
            while (p.open && p.out != p.in) {
                const uint32_t q = p.queue[p.out++ % 16];
                if (s == Take && q >> 8) {
                    const unsigned frames = (q >> 8) / 4;
                    copy(one, reinterpret_cast<volatile uint32_t *>(place(s, q & 7)), frames);
                    ports.push(ports.context, one, frames);
                }
                if ((rc = submit(Side(s), q & 7))) return rc;
                ports.beat(ports.context, s, p.done - (p.in - p.out), p.last);
            }
            if (p.open && now - p.last > 400000) return Late;
        }
        // Silence flows: now the amplifiers.
        if (paths[Play].open && !output && paths[Play].done >= 4) { if ((rc = codec.enable(false))) return rc; output = true; }
        if (output && now - looked > 100000) { looked = now; rc = codec.check(); }
        return rc;
    }

private:
    static constexpr uint32_t devices[Sides] = {X1E_AR_SG_SPEAKER, X1E_AR_SG_MIC}, streams[Sides] = {X1E_AR_SG_PLAY, X1E_AR_SG_CAPTURE},
                              closing[2] = {X1E_AR_OP_GRAPH_STOP, X1E_AR_OP_GRAPH_CLOSE}, opening[2] = {X1E_AR_OP_GRAPH_PREPARE, X1E_AR_OP_GRAPH_START};
    volatile uint8_t *place(unsigned side, unsigned slot) { return memory.data + tablePages * 4096 + side * half + slot * stride; }
    uint64_t seen(unsigned side, unsigned slot) const { return dataFor + side * half + slot * stride; }
    int graph(uint32_t op, uint32_t sg) { return talk.command(x1e_ar_graph_cmd(talk.packet, sizeof(talk.packet), Link::port, talk.token(), op, sg)); }
    template<class A, class B> static void copy(A *to, B *from, unsigned frames)
    {
        // Whole words: the memory is past the caches.
        for (unsigned i = 0; i < frames; ++i) { const uint32_t w = from[i]; __builtin_memcpy(to + 2 * i, &w, 4); }
    }
    // The votes in their order, taken back in the opposite one.
    int power(unsigned want)
    {
        static constexpr uint32_t what[4] = {X1E_AR_HW_MACRO, X1E_AR_HW_DCODEC, X1E_AR_CLK_TX_CORE_MCLK, speakerClock};
        int rc = Fine;
        while (votes != want) {
            const bool up = want > votes;
            const unsigned i = up ? votes : votes - 1;
            auto &out = talk.packet;
            rc = talk.command(i < 2 ? x1e_ar_prm_vote(out, sizeof(out), X1E_AR_PRM_IID, talk.token(), what[i], up)
                                    : x1e_ar_prm_clock(out, sizeof(out), X1E_AR_PRM_IID, talk.token(), what[i], up ? 19200000 : 0, 1));
            if (rc && up) return rc;
            votes = up ? i + 1 : i;
        }
        return rc;
    }
    int begin(Side s)
    {
        Path &p = paths[s];
        auto &out = talk.packet;
        const auto P = Link::port;
        int rc = Fine;
        if (!bound) { if ((rc = codec.bind(platform()))) return rc; bound = true; }
        if ((rc = power(4))) return rc;
        p.power = true;
        if ((rc = codec.prepare(s == Take))) return rc;
        if (!routed) {
            for (uint32_t i = 0; i < need; i += 8) *reinterpret_cast<volatile uint64_t *>(memory.data + i) = 0;
            __asm__ volatile("dsb sy" ::: "memory");
            way.used = 1;
            if ((rc = int(way.map(dataAt, memory.at + tablePages * 4096, 2 * half, Stream::Plain)))) return rc;
            b.alone(true);
            routed = !(rc = int(way.open()));
            if (!rc && !(rc = int(way.route(0x1001, 0x80)))) rc = int(way.route(0x1061, 0x20));
            if (rc && routed) { way.close(); routed = false; }
            b.alone(false);
            if (rc) return rc;
            talk.context = this;
            talk.finished = finished;
        }
        if ((rc = talk.command(x1e_ar_mem_map(out, sizeof(out), P, talk.token(), dataFor + s * half, half), &p.handle))) return rc;
        const auto openDevice = s == Take ? x1e_ar_open_mic_device : x1e_ar_open_speaker_device;
        const auto setDevice = s == Take ? x1e_ar_config_mic_device : x1e_ar_config_speaker_device;
        const auto openStream = s == Take ? x1e_ar_open_capture_stream : x1e_ar_open_playback_stream;
        const auto setStream = s == Take ? x1e_ar_config_capture_stream : x1e_ar_config_playback_stream;
        p.device = true;
        if ((rc = talk.command(openDevice(out, sizeof(out), P, talk.token()))) ||
            (rc = talk.command(setDevice(out, sizeof(out), P, talk.token(), &stereo, 3)))) return rc;
        p.stream = true;
        if ((rc = talk.command(openStream(out, sizeof(out), P, talk.token()))) || (rc = talk.command(setStream(out, sizeof(out), P, talk.token(), &stereo))) ||
            (s == Play && (rc = talk.command(x1e_ar_config_playback_shmem(out, sizeof(out), P, talk.token(), &stereo))))) return rc;
        for (uint32_t op : opening) if ((rc = graph(op, devices[s])) || (rc = graph(op, streams[s]))) return rc;
        if (s == Take && (rc = codec.enable(true))) return rc;
        p.last = b.now();
        for (unsigned i = 0; !rc && i < flight; ++i) rc = submit(s, i);
        return rc;
    }
    int submit(Side s, unsigned slot)
    {
        uint8_t packet[96];
        if (s == Play) {
            Path &p = paths[s];
            // Only what is heard is taken from the other side: nothing gets lost while the amplifiers are still off.
            if (!output || !ports.pull(ports.context, one)) { __builtin_memset(one, 0, sizeof(one)); p.empty += output; }
            auto *to = reinterpret_cast<volatile uint32_t *>(place(s, slot));
            for (unsigned i = 0; i < period; ++i) { uint32_t w; __builtin_memcpy(&w, one + 2 * i, 4); to[i] = w; }
            __asm__ volatile("dsb sy" ::: "memory");
        }
        const auto build = s == Take ? x1e_ar_read : x1e_ar_write;
        return talk.send(packet, build(packet, sizeof(packet), Link::port, talk.token(slot), seen(s, slot), paths[s].handle, periodBytes));
    }
    static void finished(void *self, const X1EArAnswer &a, const uint8_t *, uint32_t)
    {
        auto &e = *static_cast<SoundEngine *>(self);
        Path &p = e.paths[uint32_t(a.address) >= dataAt + half ? Take : Play];
        if (!p.open || p.in - p.out == 16) return;
        ++p.done;
        p.bad += a.status != 0;
        p.last = e.b.now();
        const uint32_t bytes = a.status ? 0 : a.data_bytes > periodBytes ? uint32_t(periodBytes) : a.data_bytes;
        p.queue[p.in++ % 16] = (a.token & 7) | bytes << 8;
    }
    // A supply is switched on and never off: other parts of the machine hang on the same ones, and all votes of this side are one.
    bool rail(uint32_t at, uint32_t millivolts)
    {
        const uint32_t address[3] = {at, at + 8, at + 4}, data[3] = {millivolts, 7, 1};
        return dsp.request(address, data, 3);
    }
    CodecPlatform platform()
    {
        CodecPlatform p{};
        p.context = this;
        p.lease = [](void *, CodecLease, bool) { return true; };
        p.vote = [](void *self, CodecSupply s, bool up) {
            auto &e = *static_cast<SoundEngine *>(self);
            return !up || (s == CodecSupply::L15B_1800 ? e.rail(0x40700, 1800) : s == CodecSupply::L18B_1200 ? e.rail(0x41500, 1200) : e.rail(0x40500, 1800));
        };
        p.reset204 = [](void *self, bool held) {
            auto &b = static_cast<SoundEngine *>(self)->b;
            constexpr uint32_t pin = 0x1000 * 204;
            b.set(Board::Tlmm, pin + 4, held ? 0 : 2);
            const uint32_t before = b.get(Board::Tlmm, pin);
            b.set(Board::Tlmm, pin, (before & 0x800) | (before & 0x800 ? 0x1000 : 0) | 7 << 6 | 1u << 9);
            return bool(b.get(Board::Tlmm, pin + 4) >> 1 & 1) == !held;
        };
        p.read32 = [](void *self, uint64_t at, uint32_t *v) {
            auto &e = *static_cast<SoundEngine *>(self);
            if (!e.votes) return false;
            *v = e.b.get(Board::Lpass, uint32_t(at - Board::address(Board::Lpass)));
            return true;
        };
        p.write32 = [](void *self, uint64_t at, uint32_t v) {
            auto &e = *static_cast<SoundEngine *>(self);
            if (!e.votes) return false;
            e.b.set(Board::Lpass, uint32_t(at - Board::address(Board::Lpass)), v);
            return true;
        };
        p.delayUs = [](void *self, uint32_t us) { static_cast<SoundEngine *>(self)->b.pause(us); };
        p.surface2076 = p.confirmedMicRoute = p.confirmedPair2S4Ohm = true;     // measured; and the amplifiers say themselves that they have 2S
        p.volume = volume;
        // The amplifier's supply for each step of the signal, in hundredths of a volt, for 2S and 4 ohms (omacom/omarchy-pkgs 2154 and 3067, of
        // this very model); its code is (V - 1.5) * 255 / 20 + 1.
        static constexpr unsigned volts[15] = {808, 839, 894, 925, 973, 996, 1051, 1114, 1184, 1255, 1318, 1467, 1616, 1788, 2000};
        for (unsigned i = 0; i < 15; ++i) p.pbr[i] = uint8_t((volts[i] - 150) * 255 / 2000 + 1);
        return p;
    }
};
} // namespace surface8

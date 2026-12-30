// SPDX-License-Identifier: BSD-2-Clause-Patent
// Talking to the NPU once it runs (NpuStart.h): GLINK on the queues in the shared memory, its one channel for calls, and one call at a time to the
// processor's own functions (FastRPC). GLINK and the form of a call are Guoguang's (eb4b443: QcomGlink, X1ECdspCore; BSD-2-Clause-Patent),
// unchanged. The rest was read in Linux's qcom_glink_smem.c and fastrpc.c as specifications.
//
// Different from his X1E ("qcom,glymur-fastrpc", which is "qcom,kaanapali-fastrpc"): the number of a session's memory stands in bits 56 and up of
// an address, not from bit 32 on, and three kinds of streams belong to each session instead of one.
#pragma once
#include "NpuStart.h"
extern "C" {
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-cdsp/X1ECdspCore.h"
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-display/QcomGlink.h"
}

namespace surface12 {
template<class Board> struct NpuLink {
    using Dsp = NpuStart<Board>;
    using Stream = typename Dsp::Stream;
    enum Why : int { Fine = 0, NoQueues = -801, NoChannel = -802, Broken = -803, TooLate = -804, Stopped = -805, Bad = -806, NoWay = -807, Refused = -808 };
    static constexpr uint16_t itemQueues = 478, itemSend = 479, itemReceive = 480;
    static constexpr unsigned dataSignal = 0, intents = 16, intentBytes = 1024;
    static constexpr unsigned numberAt = 56, sessionPages = 4;
    static constexpr uint32_t at = 0x10000000, room = 16384;            // a session's memory for a call, as the NPU sees it
    static constexpr uint32_t limit = 5000000;                          // microseconds for an answer
    static constexpr uint64_t leaving = 0xabcdabcd;                     // comes by itself when a program of the NPU has ended

    Dsp &dsp;
    Board &b;
    explicit NpuLink(Dsp &d) : dsp(d), b(d.b) {}

    QcomGlink glink{};
    QcomGlinkChannel *calls = nullptr;
    uint8_t storage[intents * intentBytes]{};
    typename Board::Memory memory{};
    unsigned session = 0, odd = 0;
    uint64_t serial = 0;
    bool lost = false;          // an answer did not come: the NPU may still write to the memory of that call
    struct { uint64_t mark; int32_t result; bool done; } waiting{};

    // The queues, before the processor starts. The audio processor's are there from the firmware; nobody has made these.
    int queues()
    {
        if (dsp.allocate(itemQueues, 32) || dsp.allocate(itemSend, 16384)) return NoQueues;
        auto *w = reinterpret_cast<volatile uint32_t *>(dsp.item(itemQueues));
        if (!w || !dsp.item(itemSend)) return NoQueues;
        for (unsigned i = 0; i < 4; ++i) w[i] = 0;
        __asm__ volatile("dsb sy" ::: "memory");
        return Fine;
    }
    // Its queue comes when it is ready, and then the channel.
    int open()
    {
        uint32_t send = 0, receive = 0;
        volatile uint8_t *words = dsp.item(itemQueues), *out = dsp.item(itemSend, &send), *in = nullptr;
        for (unsigned i = 0; words && out && !(in = dsp.item(itemReceive, &receive)) && i < 2000; ++i) b.pause(1000);
        if (!words || !out || !in || send % 8 || receive % 8) return NoQueues;
        auto *w = reinterpret_cast<volatile uint32_t *>(words);
        qcom_glink_init(&glink, {w + 1, w, out, send}, {w + 3, w + 2, in, receive}, [](void *self) { static_cast<NpuLink *>(self)->dsp.ring(dataSignal); }, this);
        const QcomGlinkClient client{[](void *, QcomGlinkChannel *, int) {}, [](void *self, QcomGlinkChannel *, const uint8_t *data, uint32_t n) { static_cast<NpuLink *>(self)->take(data, n); }};
        calls = qcom_glink_channel(&glink, "fastrpcglink-apps-dsp", intentBytes, intents, storage, &client, this, 1);
        if (!calls) return NoChannel;
        for (unsigned i = 0; i < 3000 && !calls->up; ++i) {
            if (const int rc = poll()) return rc;
            b.pause(1000);
        }
        return calls->up ? Fine : NoChannel;
    }
    // Memory that the NPU finds by session N (1 to 8, 12 to 14): its three kinds of streams see these pages and nothing else.
    int reach(Stream &way, unsigned n, const typename Board::Memory &m)
    {
        if (!n || n > 14 || (n > 8 && n < 12) || m.bytes < room || !m.data) return Bad;
        unsigned why = way.map(at, m.at, room, Stream::Plain);
        b.alone(true);
        if (!why) why = way.open();
        if (!why) why = way.route(0x2400 | n, 0x440);
        if (!why) why = way.route(0x1960 | n, 0);
        if (!why) why = way.route(0x19c0 | n, 0);
        if (why) way.close();
        b.alone(false);
        b.say("npu session=%u bank=%u number=%u why=%u\n", n, way.bank, way.tag, why);
        if (why) return NoWay;
        memory = m;
        session = n;
        return Fine;
    }
    int poll()
    {
        if (calls && qcom_glink_poll(&glink) < 0) return Broken;
        return dsp.look() & Dsp::Fatal ? Stopped : Fine;
    }
    // METHOD of the processor's own HANDLE, with one piece of memory there and one back. RESULT: its own number, 0 when it is fine.
    int call(uint32_t handle, uint32_t method, const void *in, uint32_t inBytes, void *out, uint32_t outBytes, int32_t *result)
    {
        if (!calls || !calls->up || !session || lost) return NoWay;
        const uint32_t kinds = x1e_cdsp_scalars(0, method, 1, 1, 0, 0);
        X1ECdspPackArg args[2]{};
        X1ECdspPackLayout form{};
        X1ECdspMsg m{};
        args[0].ptr = const_cast<void *>(in);
        args[0].len = inBytes;
        args[1].ptr = out;
        args[1].len = outBytes;
        waiting = {++serial << 16 | 1u << 8, 0, false};         // the low four bits: which of its programs, here the processor's own (0)
        // In ordinary memory first: past the caches only whole words are written.
        uint8_t *copy = b.work();
        if (x1e_cdsp_pack_invoke(copy, uint64_t(session) << numberAt | at, room, 0, 1, waiting.mark, handle, kinds, args, &form, &m)) return Bad;
        Dsp::put(memory.data, copy, form.aligned_size);
        int rc = QcomGlinkAgain;
        for (unsigned waited = 0; (rc = qcom_glink_send(&glink, calls, &m, sizeof(m))) == QcomGlinkAgain && waited < limit; waited += 250) {
            b.pause(250);
            if (const int why = poll()) return why;
        }
        if (rc) return rc == QcomGlinkAgain ? TooLate : Broken;
        for (unsigned waited = 0; !waiting.done; waited += 250) {
            if (waited >= limit) { lost = true; return TooLate; }
            b.pause(250);
            if (const int why = poll()) return why;
        }
        if (result) *result = waiting.result;
        if (waiting.result) return Refused;
        __asm__ volatile("dsb sy" ::: "memory");
        for (uint32_t i = 0; i < form.aligned_size; i += 8) { const uint64_t w = *reinterpret_cast<volatile uint64_t *>(memory.data + i); __builtin_memcpy(copy + i, &w, 8); }
        x1e_cdsp_unpack_outputs(copy, &form, args);
        return Fine;
    }
    // What this NPU can do: words by the numbers of Qualcomm's remote.h (x1e_npu.h, X1E_DSP_*). The first one is not its own to say.
    enum Ability : unsigned { Unsigned = 1, Vectors128 = 3, VtcmPage = 4, VtcmCount = 5, Generation = 6, MatrixDepth = 7, MatrixSpatial = 8, Abilities = 256 };
    int abilities(uint32_t (&words)[Abilities], int32_t *result)
    {
        const uint32_t count = Abilities - 1;
        words[0] = 0;
        return call(X1E_CDSP_HANDLE_UTILITIES, 0, &count, sizeof(count), words + 1, count * 4, result);
    }

private:
    void take(const uint8_t *data, uint32_t n)
    {
        X1ECdspRsp r{};
        if (x1e_cdsp_parse_rsp(data, n, &r)) { ++odd; return; }
        if (r.ctx == leaving) return;
        if (!waiting.mark || waiting.done || r.ctx != waiting.mark) { ++odd; return; }
        waiting.result = r.retval;
        waiting.done = true;
    }
};

// The whole start, up to its first answer. OWN: the processor's own way to its memory, kept for as long as it runs; MINE: that of session 1, whose
// MEMORY it is.
template<class Board> struct NpuBegin {
    using Dsp = NpuStart<Board>;
    using Link = NpuLink<Board>;
    using Stream = typename Dsp::Stream;
    enum Why : int { Fine = 0, NoRights = -751, Late = -752, Died = -753, NoPlace = -754 };
    // WORDS: room for 16384 of them. MARK is told before each step what comes.
    static int run(Dsp &dsp, Link &talk, Stream &own, Stream &mine, const typename Board::Memory &memory, uint32_t *words, uint32_t (&can)[Link::Abilities],
                   int32_t *result, void (*mark)(void *, const char *), void *context)
    {
        auto &b = dsp.b;
        int rc;
        unsigned have = 0;
        mark(context, "prep");
        if ((rc = dsp.prepare()) || (rc = talk.queues())) return rc;
        // Its 64 MiB are seen by the kernel only while they are filled; afterwards they belong to it alone.
        if (!b.show(Board::Cdsp) || !b.show(Board::CdspDtb)) return NoPlace;
        mark(context, "tree");
        if (!(rc = dsp.load(0))) rc = (have = dsp.wants(1, words, 16384)) ? dsp.allow(own, words, have) : int(NoRights);
        if (!rc) {
            mark(context, "strt");
            if (!(rc = dsp.go(0)) && !(rc = dsp.load(1))) rc = dsp.go(1);
        }
        b.hide(Board::Cdsp);
        b.hide(Board::CdspDtb);
        if (rc) return rc;
        uint32_t state = 0;
        for (unsigned i = 0; i < 500 && (state & 7) != 6; ++i) {
            if ((state = dsp.look()) & Dsp::Fatal) return Died;
            b.pause(10000);
        }
        b.say("npu state=%x\n", state);
        if (!(state & Dsp::Ready)) return Late;
        dsp.voted = !dsp.vote(false);               // it votes for itself now
        dsp.running = true;
        mark(context, "link");
        if ((rc = talk.open()) || (rc = talk.reach(mine, 1, memory))) return rc;
        mark(context, "asks");
        return talk.abilities(can, result);
    }
};
} // namespace surface12

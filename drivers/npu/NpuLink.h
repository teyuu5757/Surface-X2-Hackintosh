// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The link to the NPU once it runs (NpuStart.h): GLINK on the queues in the shared memory, and its one channel for calls (FastRPC). GLINK is
// Guoguang's (eb4b443, QcomGlink; BSD-2-Clause-Patent), unchanged; the order was read in Linux's qcom_glink_smem.c as a specification. What goes
// through the channel is in NpuCalls.h.
#pragma once
#include "NpuStart.h"
extern "C" {
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-cdsp/X1ECdspCore.h"
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-display/QcomGlink.h"
}

namespace surface12 {
enum NpuWhy : int { Fine = 0, NoQueues = -801, NoChannel = -802, Broken = -803, TooLate = -804, Stopped = -805, Bad = -806, NoWay = -807, Refused = -808, Full = -809,
                    Closed = -810, NoMemory = -811, InUse = -812, NotAllowed = -813 };

template<class Board> struct NpuLink {
    using Dsp = NpuStart<Board>;
    static constexpr uint16_t itemQueues = 478, itemSend = 479, itemReceive = 480;
    static constexpr unsigned dataSignal = 0, intents = 16, intentBytes = 1024;

    Dsp &dsp;
    Board &b;
    explicit NpuLink(Dsp &d) : dsp(d), b(d.b) {}

    QcomGlink glink{};
    QcomGlinkChannel *calls = nullptr;
    uint8_t storage[intents * intentBytes]{};
    // Who hears the answers, during poll().
    void (*answered)(void *, const uint8_t *data, uint32_t bytes) = nullptr;
    void *context = nullptr;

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
        const QcomGlinkClient client{[](void *, QcomGlinkChannel *, int) {}, [](void *self, QcomGlinkChannel *, const uint8_t *data, uint32_t n) {
            auto &l = *static_cast<NpuLink *>(self);
            if (l.answered) l.answered(l.context, data, n);
        }};
        calls = qcom_glink_channel(&glink, "fastrpcglink-apps-dsp", intentBytes, intents, storage, &client, this, 1);
        if (!calls) return NoChannel;
        for (unsigned i = 0; i < 3000 && !calls->up; ++i) {
            if (const int rc = poll()) return rc;
            b.pause(1000);
        }
        return calls->up ? Fine : NoChannel;
    }
    // What has come. One at a time: later on by whoever holds the gate of NpuCalls.
    int poll()
    {
        if (calls && qcom_glink_poll(&glink) < 0) return Broken;
        return dsp.look() & Dsp::Fatal ? Stopped : Fine;
    }
};

// The start up to the open link. OWN: the processor's own way to its memory, kept for as long as it runs.
template<class Board> struct NpuBegin {
    using Dsp = NpuStart<Board>;
    using Link = NpuLink<Board>;
    using Stream = typename Dsp::Stream;
    enum Why : int { NoRights = -751, Late = -752, Died = -753, NoPlace = -754 };
    // WORDS: room for 16384 of them. MARK is told before each step what comes.
    static int run(Dsp &dsp, Link &link, Stream &own, uint32_t *words, void (*mark)(void *, const char *), void *context)
    {
        auto &b = dsp.b;
        int rc;
        unsigned have = 0;
        mark(context, "prep");
        if ((rc = dsp.prepare()) || (rc = link.queues())) return rc;
        // Its 64 MiB are seen by the kernel only while they are filled; afterwards they belong to it alone.
        if (!b.show(Board::Cdsp) || !b.show(Board::CdspDtb)) { b.hide(Board::Cdsp); b.hide(Board::CdspDtb); return NoPlace; }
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
        return link.open();
    }
};
} // namespace surface12

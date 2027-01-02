// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.1.9. Talking to the audio processor once it runs (AdspStart.h): GLINK on the queues in the shared memory, its channel "adsp_apps" for
// the audio system's packets, and one command at a time with its answer. The protocols are Guoguang's (eaa3489: QcomGlink, X1EGpr,
// X1EAudioReach; BSD-2-Clause-Patent), unchanged; the order is that of our AdspEdge.h and Adsp.h of 2026-12-27 (branch surface-pro-x2e-m8).
#pragma once
#include "AdspStart.h"
extern "C" {
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-display/QcomGlink.h"
}
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-display/X1EQrtrProbe.h"
#include "SurfaceReach.h"

namespace surface8 {
template<class Board> struct AdspLink {
    static constexpr uint16_t itemQueues = 478, itemSend = 479, itemReceive = 480;
    static constexpr unsigned dataSignal = 0, intents = 16;
    static constexpr uint32_t port = 0x2001, limit = 1200000;       // microseconds for an answer
    enum Why : int { Fine = 0, NoQueues = -701, NoChannel = -702, Broken = -703, TooLate = -704, Refused = -705, Bad = -706 };

    AdspStart<Board> &dsp;
    Board &b;
    explicit AdspLink(AdspStart<Board> &d) : dsp(d), b(d.b) {}

    QcomGlink glink{};
    QcomGlinkChannel *audio = nullptr;
    uint8_t storage[intents * X1E_GPR_MAX_PACKET]{}, packet[X1E_GPR_MAX_PACKET]{};
    uint32_t serial = 0, status = 0, odd = 0, state = 0;
    struct { uint32_t op, token, handle; bool done; } waiting{};
    // For what comes by itself: finished buffers.
    void (*finished)(void *, const X1EArAnswer &, const uint8_t *payload, uint32_t bytes) = nullptr;
    void *context = nullptr;

    // The other side makes its queue when it is ready. RETRY: 1 ms each.
    int open()
    {
        uint32_t send = 0, receive = 0;
        volatile uint8_t *words = dsp.item(itemQueues), *out = dsp.item(itemSend, &send), *in = nullptr;
        for (unsigned i = 0; words && out && !(in = dsp.item(itemReceive, &receive)) && i < 2000; ++i) b.pause(1000);
        if (!words || !out || !in || send % 8 || receive % 8) return NoQueues;
        auto *w = reinterpret_cast<volatile uint32_t *>(words);
        qcom_glink_init(&glink, {w + 1, w, out, send}, {w + 3, w + 2, in, receive}, ring, this);
        return Fine;
    }
    // The router between the services of the two sides. The processor's parts ask it where the others are ("service locator") before they
    // begin, so it comes first. X1EQrtrProbe.h, with the answers that it gives for the processor of the same family.
    x1e_qrtr::State router{};
    QcomGlinkChannel *routes = nullptr;
    uint8_t routerStorage[16 * 1024]{};
    int openRouter()
    {
        x1e_qrtr::init(&router, [](void *self, const uint8_t *frame, uint32_t n) {
            auto &l = *static_cast<AdspLink *>(self);
            return l.routes && l.routes->up ? qcom_glink_send(&l.glink, l.routes, frame, n) : -1;
        }, this);
        router.servlocEnabled = 1;
        const QcomGlinkClient client{[](void *self, QcomGlinkChannel *, int up) { x1e_qrtr::onLinkState(&static_cast<AdspLink *>(self)->router, up); },
                                     [](void *self, QcomGlinkChannel *, const uint8_t *data, uint32_t n) {
                                         (void)x1e_qrtr::receive(&static_cast<AdspLink *>(self)->router, data, n);
                                     }};
        routes = qcom_glink_channel(&glink, "IPCRTR", 1024, 16, routerStorage, &client, this, 0);
        if (!routes) return NoChannel;
        for (unsigned i = 0; i < 3000 && !(router.helloRx && router.servlocAnnounced); ++i) {
            if (poll()) return Broken;
            b.pause(1000);
        }
        return router.helloRx ? Fine : NoChannel;
    }
    int openAudio()
    {
        const QcomGlinkClient client{[](void *, QcomGlinkChannel *, int) {}, received};
        audio = qcom_glink_channel(&glink, "adsp_apps", X1E_GPR_MAX_PACKET, intents, storage, &client, this, 1);
        if (!audio) return NoChannel;
        for (unsigned i = 0; i < 2000; ++i) {
            if (qcom_glink_poll(&glink) < 0) return Broken;
            if (audio->up) break;
            b.pause(1000);
        }
        if (!audio->up) return NoChannel;
        // Its framework answers from the beginning, and says 1 as soon as it can be used.
        for (unsigned i = 0; i < 8 && state != 1; ++i) {
            X1EGprPacket q{};
            q.src_domain = X1E_GPR_DOMAIN_APPS;
            q.dst_domain = X1E_GPR_DOMAIN_ADSP;
            q.src_port = q.dst_port = X1E_GPR_PORT_APM;
            q.opcode = X1E_GPR_OP_APM_GET_SPF;
            q.token = token();
            const int rc = command(x1e_gpr_encode(packet, sizeof(packet), &q, nullptr, 0));
            if (rc && rc != Refused && rc != TooLate) return rc;
            if (state != 1) b.pause(20000);
        }
        return state == 1 ? Fine : NoChannel;
    }
    uint32_t token(unsigned low = 0)
    {
        if (++serial > 0x1fffffffu) serial = 1;
        return serial << 3 | low;
    }
    // Whether the other side has written something that POLL has not seen yet, and more than at the last time that this was asked: what cannot be taken now is no news for ever.
    uint32_t written = 0;
    bool brought()
    {
        if (!glink.rx.head) return false;
        const uint32_t at = *glink.rx.head;
        const bool news = at != written && at != *glink.rx.tail;
        written = at;
        return news;
    }
    int poll()
    {
        if (qcom_glink_poll(&glink) < 0) return Broken;
        if (routes) x1e_qrtr::tick(&router);
        return Fine;
    }
    int send(const void *data, uint32_t bytes)
    {
        for (unsigned i = 0; i < 400; ++i) {
            const int rc = qcom_glink_send(&glink, audio, data, bytes);
            if (!rc) return Fine;
            if (rc != QcomGlinkAgain) return Broken;
            b.pause(250);
            if (poll()) return Broken;
        }
        return TooLate;
    }
    // PACKET, BYTES long, and its answer. HANDLE: of the memory that it has mapped.
    int command(uint32_t bytes, uint32_t *handle = nullptr)
    {
        X1EGprPacket p{};
        if (!bytes || x1e_gpr_decode(packet, bytes, &p)) return Bad;
        waiting = {p.opcode, p.token, 0, false};
        status = 0;
        int rc = send(packet, bytes);
        for (unsigned waited = 0; !rc && !waiting.done; waited += 250) {
            if (waited > limit) return TooLate;
            b.pause(250);
            rc = poll();
        }
        if (handle) *handle = waiting.handle;
        return rc ? rc : status ? int(Refused) : int(Fine);
    }

    // Asks the processor to end what it does, as Linux does before it stops one (qcom_sysmon.c: service 43, version 2 of the processor's own
    // number 0x14, message 0x21; then the state "shutdown acknowledged", or the older question by our own state).
    bool leave()
    {
        uint32_t node = 0, to = 0;
        for (unsigned i = 0; i < router.remoteCount; ++i) if (router.remote[i].service == 43 && router.remote[i].instance == 0x1402) {
            node = router.remote[i].node;
            to = router.remote[i].port;
        }
        const uint8_t ready[7] = {QCOM_QMI_REQUEST, 1, 0, 0x21, 0, 0, 0};
        if (to) (void)x1e_qrtr::sendData(&router, 21, node, to, ready, sizeof(ready));
        for (unsigned i = 0; to && i < 3000; ++i) {
            if (poll()) break;
            if (dsp.look() & (AdspStart<Board>::ShutdownAck | AdspStart<Board>::StopAck)) return true;
            b.pause(1000);
        }
        if (qcom_smp2p_update(&dsp.states, 0, 1, 1)) dsp.ring(AdspStart<Board>::stateSignal);
        for (unsigned i = 0; i < 3000; ++i) {
            if (dsp.look() & (AdspStart<Board>::ShutdownAck | AdspStart<Board>::StopAck)) return true;
            b.pause(1000);
        }
        return false;
    }

private:
    static void ring(void *self) { static_cast<AdspLink *>(self)->dsp.ring(dataSignal); }
    static void received(void *self, QcomGlinkChannel *, const uint8_t *data, uint32_t n) { static_cast<AdspLink *>(self)->take(data, n); }
    void take(const uint8_t *data, uint32_t n)
    {
        X1EGprPacket p{};
        X1EArAnswer a{};
        const int kind = x1e_gpr_decode(data, n, &p) ? int(X1EArBad) : x1e_ar_parse(data, n, &a);
        if (kind == X1EArReadDone || kind == X1EArWriteDone) {
            if (finished) finished(context, a, p.payload, p.payload_bytes);
            return;
        }
        if (kind == X1EArBad || !waiting.op || waiting.done || p.token != waiting.token) { ++odd; return; }
        if (kind == X1EArFrameworkState) { state = a.status; waiting.done = true; return; }
        if (kind == X1EArMapped) { waiting.handle = a.handle; waiting.done = true; return; }
        if (kind == X1EArPrmDone) { status = a.status; waiting.done = true; return; }
        if (kind != X1EArBasicResult || a.result_opcode != waiting.op) { ++odd; return; }
        // For these the answer proper is still to come.
        if (!a.status && (waiting.op == X1E_AR_OP_MEM_MAP || waiting.op == X1E_AR_OP_PRM_REQUEST || waiting.op == X1E_AR_OP_PRM_RELEASE ||
                          waiting.op == X1E_GPR_OP_APM_GET_SPF)) return;
        status = a.status;
        waiting.done = true;
    }
};
} // namespace surface8

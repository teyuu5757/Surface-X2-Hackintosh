// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// One sensor of the audio processor's sensor part: found by its kind, asked for readings, and heard. The messages are built and read with
// Guoguang's X1ESensors.h (eaa3489, BSD-2-Clause-Patent); their numbers are Qualcomm's (qualcomm/sensinghub, apis/proto, BSD-3-Clause).
//
// 27.3-0.1.9 to 0.2.x had this for the light sensor alone (LightSensor.h), and it is the same to the byte for it. Each sensor speaks from a port of
// its own and so is a client of its own for the processor, as in Qualcomm's own hosts: what one of them is refused does not concern the others.
#pragma once
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-display/X1ESensors.h"

namespace surface8 {
struct SensorStream {
    static constexpr uint32_t stop = 10, refusal = 130, orientation = 776;      // messages that X1ESensors.h does not name
    static constexpr unsigned most = 16;
    x1e_qrtr::State &router;
    const char *kind;
    const uint32_t port;
    const unsigned least;                       // so many numbers has a reading
    x1e_sns::Suid who{};
    bool known = false, asked = false;
    // REFUSED: requests that were not taken; ERRORS: taken, and then not carried out. SMALL: readings with too few numbers.
    unsigned readings = 0, refused = 0, errors = 0, tries = 0, small = 0;
    uint32_t raw[most]{}, count = 0, last = 0;  // the last reading as it came, floats; LAST: the number of the last event
    uint32_t trust = 0;                         // of the last reading: 0 (none yet) to 3
    // Of the last REFUSAL: its number (1 failed, 2 not supported, 3 type, 4 state, ... sns_std.proto), and who sent it. All five sensors send one two or three minutes after every start,
    // when nothing has been asked for a long time, and go on as before (27.3-1.1.4): whether it is the lookup that ends there, this will tell.
    enum From : uint32_t { Nobody, Sensor, Lookup, Other };
    uint32_t code = 0, from = Nobody;
    uint32_t rate = 0;                          // as a float, a second; 0: when it changes
    void *context = nullptr;
    void (*take)(void *, SensorStream &) = nullptr;

    SensorStream(x1e_qrtr::State &r, const char *k, uint32_t p, unsigned n) : router(r), kind(k), port(p), least(n) {}
    SensorStream(const SensorStream &) = delete;

    // For readings at RATE. The first time this only looks for the sensor, and asks as soon as it is found.
    void ask(uint32_t want)
    {
        using namespace x1e_sns;
        rate = want;
        ++tries;
        if (!known) {
            uint8_t inner[64];
            uint32_t n = pbPutBytes(inner, 0, sizeof(inner), 1, kind, uint32_t(strlen(kind)));
            inner[n++] = 0x10;                  // not again when there are more of them
            inner[n++] = 0;
            (void)request({kSuidLookupWord, kSuidLookupWord}, kMsgSuidReq, inner, n);
            return;
        }
        uint8_t inner[8];
        asked = rate ? request(who, kMsgStreamCfg, inner, pbPutFixed32(inner, 0, sizeof(inner), 1, rate)) : request(who, kMsgOnChangeCfg, nullptr, 0);
    }
    void end() { if (known) (void)request(who, stop, nullptr, 0); asked = false; }

    // A message of the processor to this port.
    void hear(const uint8_t *data, uint32_t n)
    {
        QcomQmiMessage m{};
        uint32_t size = 0;
        if (qcom_qmi_parse(data, n, &m)) return;
        const uint8_t *v = qcom_qmi_tlv(&m, 2, &size);
        if (m.type == QCOM_QMI_RESPONSE) { if (v && size >= 4 && (v[0] | v[1])) ++refused; return; }
        if (v && size > 2) { const uint32_t want = v[0] | v[1] << 8; events(v + 2, want < size - 2 ? want : size - 2); }
    }

private:
    uint16_t serial = 0;
    bool request(x1e_sns::Suid to, uint32_t message, const uint8_t *inner, uint32_t n)
    {
        using namespace x1e_sns;
        const int at = x1e_qrtr::findRemote(&router, x1e_qrtr::kSvcQmiSnsClient);
        if (at < 0) return false;
        uint8_t qmi[256];
        const uint32_t bytes = buildClientReqPb(qmi + 12, sizeof(qmi) - 12, to, message, inner, n);
        if (!bytes) return false;
        const uint16_t number = ++serial, content = uint16_t(2 + bytes), whole = uint16_t(3 + content);
        const uint8_t head[12] = {QCOM_QMI_REQUEST, uint8_t(number), uint8_t(number >> 8), uint8_t(kQmiClientReq), uint8_t(kQmiClientReq >> 8), uint8_t(whole),
            uint8_t(whole >> 8), 1, uint8_t(content), uint8_t(content >> 8), uint8_t(bytes), uint8_t(bytes >> 8)};
        memcpy(qmi, head, sizeof(head));
        return !x1e_qrtr::sendData(&router, port, router.remote[at].node, router.remote[at].port, qmi, 12 + bytes);
    }
    // The events of one message, each a field 2 of it: 1 its number, 2 the time, 3 the content.
    void events(const uint8_t *p, uint32_t n)
    {
        using namespace x1e_sns;
        Suid sender{};                          // field 1, in front of them
        for (uint32_t at = 0; at < n;) {
            uint64_t tag, len;
            if (!pbReadVarint(p, n, &at, &tag)) return;
            if (tag == 0x0a) {
                if (!pbReadVarint(p, n, &at, &len) || len > n - at) return;
                if (len == 18) { sender.lo = rdLe64(p + at + 1); sender.hi = rdLe64(p + at + 10); }
                at += uint32_t(len);
                continue;
            }
            if (tag != 0x12) { if (!pbSkip(p, n, &at, tag & 7)) return; continue; }
            if (!pbReadVarint(p, n, &at, &len) || len > n - at) return;
            const uint8_t *e = p + at, *body = nullptr;
            const uint32_t m = uint32_t(len);
            uint32_t id = 0, size = 0;
            at += m;
            for (uint32_t i = 0; i < m;) {
                uint64_t t, l;
                if (!pbReadVarint(e, m, &i, &t)) break;
                if (t == 0x0d && i + 4 <= m) { id = rdLe32(e + i); i += 4; }
                else if (t == 0x1a) { if (!pbReadVarint(e, m, &i, &l) || l > m - i) break; body = e + i; size = uint32_t(l); i += size; }
                else if (!pbSkip(e, m, &i, t & 7)) break;
            }
            last = id;
            if (id == refusal) {
                uint64_t t = 0, c = 0;
                uint32_t i = 0;
                ++errors;
                code = body && pbReadVarint(body, size, &i, &t) && t == 0x08 && pbReadVarint(body, size, &i, &c) ? uint32_t(c) : 0;
                from = sender.lo == kSuidLookupWord && sender.hi == kSuidLookupWord ? Lookup : known && sender.lo == who.lo && sender.hi == who.hi ? Sensor : Other;
            }
            if (body && id == kMsgSuidEvent) found(body, size);
            if (body && id == kMsgSensorEvent) reading(body, size);
            if (body && id == orientation) position(body, size);
        }
    }
    // The first of its kind. The same number also stands for the settings that a sensor reports; by then it is known.
    void found(const uint8_t *p, uint32_t n)
    {
        using namespace x1e_sns;
        for (uint32_t i = 0; i < n && !known;) {
            uint64_t t, l;
            if (!pbReadVarint(p, n, &i, &t)) return;
            if (t != 0x12) { if (!pbSkip(p, n, &i, t & 7)) return; continue; }
            if (!pbReadVarint(p, n, &i, &l) || l > n - i) return;
            if (l == 18) { who.lo = rdLe64(p + i + 1); who.hi = rdLe64(p + i + 10); known = true; }
            i += uint32_t(l);
        }
        if (known && !asked) ask(rate);
    }
    void reading(const uint8_t *p, uint32_t n)
    {
        using namespace x1e_sns;
        count = 0;
        for (uint32_t i = 0; i < n;) {
            uint64_t t, l;
            if (!pbReadVarint(p, n, &i, &t)) break;
            if (t == 0x0a) { if (!pbReadVarint(p, n, &i, &l) || l > n - i) break; for (uint32_t k = 0; k + 4 <= l && count < most; k += 4) raw[count++] = rdLe32(p + i + k); i += uint32_t(l); }
            else if (t == 0x0d && i + 4 <= n) { if (count < most) raw[count++] = rdLe32(p + i); i += 4; }
            else if (t == 0x10) { if (!pbReadVarint(p, n, &i, &l)) break; trust = uint32_t(l); }
            else if (!pbSkip(p, n, &i, t & 7)) break;
        }
        give();
    }
    // How the machine is held, a small number: field 1.
    void position(const uint8_t *p, uint32_t n)
    {
        uint64_t t, v;
        uint32_t i = 0;
        count = 0;
        if (x1e_sns::pbReadVarint(p, n, &i, &t) && t == 0x08 && x1e_sns::pbReadVarint(p, n, &i, &v)) raw[count++] = uint32_t(v);
        give();
    }
    void give()
    {
        if (count < least) { ++small; return; }
        ++readings;
        if (take) take(context, *this);
    }
};

// What comes for the sensors goes to the one with that port.
struct SensorDesk {
    static constexpr unsigned most = 8;
    SensorStream *all[most]{};
    unsigned count = 0;
    void add(SensorStream &s) { if (count < most) all[count++] = &s; }
    void open(x1e_qrtr::State &router)
    {
        router.onDataRxCtx = this;
        router.onDataRx = [](void *self, uint32_t port, uint32_t, uint32_t, const uint8_t *data, uint32_t n) {
            auto &d = *static_cast<SensorDesk *>(self);
            for (unsigned i = 0; i < d.count; ++i) if (d.all[i]->port == port) d.all[i]->hear(data, n);
        };
    }
};
} // namespace surface8

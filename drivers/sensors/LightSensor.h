// SPDX-License-Identifier: BSD-2-Clause-Patent
// 27.3-0.1.9. The light around the machine, from the sensor part of the audio processor: how bright, and how warm. The messages are built and
// read with Guoguang's X1ESensors.h (eaa3489, BSD-2-Clause-Patent). Different here, as measured on the Surface: this sensor only answers when
// it is asked for a steady stream, and only at certain rates.
#pragma once
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-display/X1ESensors.h"

namespace surface8 {
struct LightSensor {
    struct Reading { uint32_t centilux, kelvin, x, y; };        // x and y: the colour, in ten-thousandths
    x1e_qrtr::State &router;
    x1e_sns::State state{};
    x1e_sns::Suid who{};
    bool known = false, asked = false;
    unsigned readings = 0, refused = 0, tries = 0, small = 0;
    uint32_t raw[16]{}, count = 0, last = 0;         // LAST: the kind of the last event, of those in X1ESensors.h
    void *context = nullptr;
    void (*take)(void *, const Reading &) = nullptr;
    static constexpr uint32_t rate = 0x40800000;                // 4.0 a second, as a float

    explicit LightSensor(x1e_qrtr::State &r) : router(r) {}
    // Until readings come, but no more often than every five seconds: the other side needs a while to find its sensors, and each request
    // starts the wait for the first reading anew (measured).
    void ask()
    {
        using namespace x1e_sns;
        router.onDataRx = heard;
        router.onDataRxCtx = this;
        ++tries;
        if (!known) { (void)sendSuidLookup(&router, &state, "color"); return; }
        uint8_t inner[8], pb[128];
        const uint32_t n = pbPutFixed32(inner, 0, sizeof(inner), 1, rate), all = buildClientReqPb(pb, sizeof(pb), who, kMsgStreamCfg, inner, n);
        asked = all && !sendSnsPb(&router, &state, pb, all);
    }

private:
    static void heard(void *self, uint32_t port, uint32_t, uint32_t, const uint8_t *data, uint32_t n)
    {
        auto &l = *static_cast<LightSensor *>(self);
        QcomQmiMessage m{};
        uint32_t size = 0;
        if (port != x1e_sns::kLocalPort || qcom_qmi_parse(data, n, &m)) return;
        const uint8_t *v = qcom_qmi_tlv(&m, 2, &size);
        if (m.type == QCOM_QMI_RESPONSE) { if (v && size >= 4 && (v[0] | v[1])) ++l.refused; return; }
        if (v && size > 2) { const uint32_t want = v[0] | v[1] << 8; l.events(v + 2, want < size - 2 ? want : size - 2); }
    }
    // The events of one message, each a field 2 of it: 1 its number, 2 the time, 3 the content.
    void events(const uint8_t *p, uint32_t n)
    {
        using namespace x1e_sns;
        for (uint32_t at = 0; at < n;) {
            uint64_t tag, len;
            if (!pbReadVarint(p, n, &at, &tag)) return;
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
            if (body && id == kMsgSuidEvent) found(body, size);
            if (body && id == kMsgSensorEvent) reading(body, size);
        }
    }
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
        if (known && !asked) ask();
    }
    void reading(const uint8_t *p, uint32_t n)
    {
        using namespace x1e_sns;
        count = 0;
        for (uint32_t i = 0; i < n;) {
            uint64_t t, l;
            if (!pbReadVarint(p, n, &i, &t)) break;
            if (t == 0x0a) { if (!pbReadVarint(p, n, &i, &l) || l > n - i) break; for (uint32_t k = 0; k + 4 <= l && count < 16; k += 4) raw[count++] = rdLe32(p + i + k); i += uint32_t(l); }
            else if (t == 0x0d && i + 4 <= n) { if (count < 16) raw[count++] = rdLe32(p + i); i += 4; }
            else if (!pbSkip(p, n, &i, t & 7)) break;
        }
        if (count < 7) { ++small; return; }
        ++readings;
        if (take) take(context, work());
    }
    // Microsoft's own order ("sns_surface_color", measured): the second value is the warmth in kelvin; the fifth, sixth and seventh are the
    // colour's X, Y and Z, and Y is the brightness in lux.
    Reading work() const
    {
        const uint64_t X = x1e_sns::f32BitsToScaled(raw[4], 1000, 200000000), Y = x1e_sns::f32BitsToScaled(raw[5], 1000, 200000000),
                       Z = x1e_sns::f32BitsToScaled(raw[6], 1000, 200000000), sum = X + Y + Z;
        const uint32_t warm = x1e_sns::f32BitsToScaled(raw[1], 1, 100000);
        Reading r{uint32_t(Y / 10), warm >= 1500 && warm <= 25000 ? warm : 6500, 3127, 3290};
        if (sum < 300) return r;                                // too dark for a colour
        const uint32_t x = uint32_t(X * 10000 / sum), y = uint32_t(Y * 10000 / sum);
        if (x >= 1000 && x <= 8000 && y >= 1000 && y <= 8000) { r.x = x; r.y = y; }
        return r;
    }
};
} // namespace surface8

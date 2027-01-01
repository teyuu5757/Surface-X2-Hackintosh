// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Every message of one kind of sensor (default "color"), asked for by change and at a rate: light [KIND [SECONDS [RATE]]]
#include "../Trial.h"
#include "../../../third_party/snapdragon-hackintosh/stage1-kc/native-display/X1ESensors.h"
using namespace x1e_sns;
static State s;
static Bench *bench;
static unsigned shown;
static Suid found[8];
static unsigned count;

// The events of one message: number, time, content. Each is a field 2 of the message, with 1 the number (fixed32), 2 the time, 3 the content.
static void events(const uint8_t *p, uint32_t n)
{
    for (uint32_t at = 0; at < n;) {
        uint64_t tag, len;
        if (!pbReadVarint(p, n, &at, &tag)) return;
        if (tag != 0x12) { if (!pbSkip(p, n, &at, tag & 7)) return; continue; }
        if (!pbReadVarint(p, n, &at, &len) || len > n - at) return;
        const uint8_t *e = p + at, *body = nullptr;
        uint32_t id = 0, size = 0, m = uint32_t(len);
        at += m;
        for (uint32_t i = 0; i < m;) {
            uint64_t t, l;
            if (!pbReadVarint(e, m, &i, &t)) break;
            if (t == 0x0d && i + 4 <= m) { id = rdLe32(e + i); i += 4; }
            else if (t == 0x1a) { if (!pbReadVarint(e, m, &i, &l) || l > m - i) break; body = e + i; size = uint32_t(l); i += size; }
            else if (!pbSkip(e, m, &i, t & 7)) break;
        }
        if (id == kMsgSuidEvent) {
            for (uint32_t i = 0; i < size;) {
                uint64_t t, l;
                if (!pbReadVarint(body, size, &i, &t)) break;
                if (t == 0x12 && pbReadVarint(body, size, &i, &l) && l == 18 && count < 8) { found[count++] = {rdLe64(body + i + 1), rdLe64(body + i + 10)}; i += 18; }
                else if (t != 0x12 && !pbSkip(body, size, &i, t & 7)) break;
            }
        }
        if (++shown > 60) continue;
        printf("%9.1f message %u:", now(), id);
        for (uint32_t i = 0; i < size && i < (id == kMsgAttrEvent ? 700 : 40); ++i) printf(id == kMsgAttrEvent && body[i] >= 32 && body[i] < 127 ? "%c" : " %02x", body[i]);
        if (id == kMsgSensorEvent) {
            printf("  =");
            for (uint32_t i = 0; i < size;) {
                uint64_t t, l;
                if (!pbReadVarint(body, size, &i, &t)) break;
                if (t == 0x0a && pbReadVarint(body, size, &i, &l)) { for (uint32_t k = 0; k + 4 <= l; k += 4) { float f; memcpy(&f, body + i + k, 4); printf(" %.3f", double(f)); } i += uint32_t(l); }
                else if (t == 0x0d) { float f; memcpy(&f, body + i, 4); printf(" %.3f", double(f)); i += 4; }
                else if (!pbSkip(body, size, &i, t & 7)) break;
            }
        }
        printf("\n");
    }
}

extern "C" int trial(Bench &b, int argc, char **argv)
{
    bench = &b;
    const char *kind = argc > 1 ? argv[1] : "color";
    const double seconds = argc > 2 ? atof(argv[2]) : 5;
    const float rate = argc > 3 ? float(atof(argv[3])) : 5;
    auto &router = b.talk.router;
    router.onDataRx = [](void *, uint32_t port, uint32_t, uint32_t, const uint8_t *data, uint32_t n) {
        QcomQmiMessage m{};
        uint32_t size = 0;
        if (port != kLocalPort || qcom_qmi_parse(data, n, &m)) return;
        if (m.type == QCOM_QMI_RESPONSE) {
            const uint8_t *r = qcom_qmi_tlv(&m, 2, &size);
            if (r && size >= 4 && (r[0] | r[1])) printf("%9.1f refused: %u\n", now(), r[2] | r[3] << 8);
            return;
        }
        const uint8_t *v = qcom_qmi_tlv(&m, 2, &size);
        if (v && size > 2) events(v + 2, (v[0] | v[1] << 8) <= int(size) - 2 ? uint32_t(v[0] | v[1] << 8) : size - 2);
    };
    auto wait = [&](double ms) { const double until = now() + ms; int rc = 0; while (!rc && now() < until) { rc = b.step(); usleep(300); } return rc; };
    int rc = sendSuidLookup(&router, &s, kind);
    if (!rc) rc = wait(500);
    printf("%d: %u of the kind %s\n", rc, count, kind);
    uint8_t pb[256], inner[8];
    for (unsigned i = 0; !rc && i < count; ++i) {
        uint32_t n = buildClientReqPb(pb, sizeof(pb), found[i], kMsgAttrReq, nullptr, 0);
        (void)sendSnsPb(&router, &s, pb, n);
        rc = wait(300);
        n = buildClientReqPb(pb, sizeof(pb), found[i], kMsgOnChangeCfg, nullptr, 0);
        (void)sendSnsPb(&router, &s, pb, n);
        rc = wait(seconds * 500);
        uint32_t bits;
        memcpy(&bits, &rate, 4);
        const uint32_t r = pbPutFixed32(inner, 0, sizeof(inner), 1, bits);
        n = buildClientReqPb(pb, sizeof(pb), found[i], kMsgStreamCfg, inner, r);
        (void)sendSnsPb(&router, &s, pb, n);
        rc = wait(seconds * 500);
        n = buildClientReqPb(pb, sizeof(pb), found[i], 10, nullptr, 0);        // no more of it
        (void)sendSnsPb(&router, &s, pb, n);
    }
    rc = wait(200);
    router.onDataRx = nullptr;
    printf("%u messages\n", shown);
    return rc;
}

// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Which sensors the processor knows, and SECONDS of what the light sensor says (default 3).
#include "../Trial.h"
#include "../../../third_party/snapdragon-hackintosh/stage1-kc/native-display/X1ESensors.h"

extern "C" int trial(Bench &b, int argc, char **argv)
{
    auto &router = b.talk.router;
    auto *s = static_cast<x1e_sns::State *>(b.kept[1]);
    if (!s) b.kept[1] = s = new x1e_sns::State{};
    *s = {};
    static struct Seen { x1e_sns::State *s; x1e_qrtr::State *r; unsigned samples; double last; } seen;
    seen = {s, &router, 0, 0};
    s->alsCtx = &seen;
    s->onAlsSample = [](void *c, uint32_t lux, uint16_t kelvin, uint16_t, uint16_t) {
        auto &v = *static_cast<Seen *>(c);
        if (++v.samples < 40) printf("  %8.0f ms: %u.%02u lux, %u K (%u values: %.2f %.2f %.2f %.2f)\n", now() - v.last, lux / 100, lux % 100, kelvin, v.s->lastNData,
                                     v.s->lastCentis[0] / 100.0, v.s->lastCentis[1] / 100.0, v.s->lastCentis[2] / 100.0, v.s->lastCentis[3] / 100.0);
    };
    seen.last = now();
    router.onDataRxCtx = &seen;
    router.onDataRx = [](void *c, uint32_t port, uint32_t, uint32_t, const uint8_t *data, uint32_t n) {
        auto &v = *static_cast<Seen *>(c);
        x1e_sns::onQrtrData(v.r, v.s, port, data, n);
    };
    int rc = x1e_sns::runProbe(&router, s);
    const double until = now() + (argc > 1 ? atoi(argv[1]) : 3) * 1000;
    while (!rc && now() < until) { rc = b.step(); usleep(500); }
    static const char *const more[] = {"gyro", "mag", "gravity", "device_orient", "hinge_angle", "lid_angle", "sar", "ambient_temperature", "timer", "interrupt", "async_com_port"};
    if (!rc) for (const char *m : more) (void)x1e_sns::sendSuidLookup(&router, s, m);
    for (unsigned i = 0; !rc && i < 500; ++i) { rc = b.step(); usleep(500); }
    char text[700];
    x1e_sns::formatStatus(s, text, sizeof(text));
    printf("%d: %s\n", rc, text);
    return rc;
}

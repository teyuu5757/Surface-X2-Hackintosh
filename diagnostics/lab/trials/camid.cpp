// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Gives each camera power, with its light on, asks it what it is, and takes the power away again. No picture is taken: the receivers stay off.
#include "../Trial.h"
#include "../../../drivers/camera/CameraBoard.h"
struct Eyes {
    using Place = LabWhich;
    static constexpr Place Gcc = LabGcc, Camera = LabCamera, Tlmm = LabTlmm, I2c5 = LabI2c5;
    Bench &b;
    uint32_t get(Place p, uint32_t at) { return b.lab.get(p, at); }
    void set(Place p, uint32_t at, uint32_t v) { b.lab.set(p, at, v); }
    void pause(unsigned us) { usleep(us); }
    uint64_t clock() { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1000; }
    bool request(const uint32_t *a, const uint32_t *d, unsigned n) { return b.dsp.request(a, d, n); }
};
extern "C" int trial(Bench &bench, int, char **)
{
    using namespace surfacecam;
    Eyes eyes{bench};
    CameraBoard<Eyes> c{eyes};
    int all = c.openBus();
    printf("power chip: %d (%d)\n", all, c.detail);
    if (!all) { all = c.openBlock(); printf("camera block: %d (%#x), control bus version %#x\n", all, c.detail, all ? 0 : c.get(c.cci)); }
    for (Lens l : {Front, Rear}) if (!all) {
        uint32_t id = 0;
        int rc = c.power(l, true);
        printf("%s camera: power %d (%#x)", l == Front ? "front" : "rear", rc, c.detail);
        if (!rc) { rc = c.identify(l, id); printf(", it is %#x: %d (%#x)", id, rc, c.detail); }
        const int off = c.power(l, false);
        printf(", off %d, light %s\n", off, c.lit[l] ? "ON" : "off");
        if (rc || off) all = rc ? rc : off;
    }
    if (c.busy) geni_i2c_stop(&c.bus);
    printf("%s\n", all ? "FAILED" : "PASS: both cameras answer");
    return all;
}

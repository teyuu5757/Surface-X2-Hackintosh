// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The cameras' power chip (PM8010 on the engine at 0xb94000), step by step: campower look | id | off. No camera gets power here.
#include "../Trial.h"
extern "C" {
#include "../../../drivers/touch/i2c-hid/geni-i2c.h"
}
static Bench *b;
static uint32_t gcc(uint32_t at) { return b->lab.get(LabGcc, at); }
static uint32_t se(uint32_t at) { return b->lab.get(LabI2c5, at); }

static geni_i2c bus;
static int begin()
{
    // 19.2 MHz / 7, 100 kHz (i2c-qcom-geni.c), before the driver of the touch screen's bus looks at the engine.
    b->lab.set(LabI2c5, 0x48, 7 << 4 | 1);
    b->lab.set(LabI2c5, 0x278, 10 << 20 | 12 << 10 | 26);
    geni_i2c_io io{};
    io.read32 = [](void *, uint32_t at) { return se(at); };
    io.write32 = [](void *, uint32_t at, uint32_t v) { b->lab.set(LabI2c5, at, v); };
    io.now_us = [](void *) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1000; };
    io.delay_us = [](void *, uint32_t us) { usleep(us); };
    return geni_i2c_start(&bus, &io, 100000, GENI_I2C_IRQ_MASKED);
}
static int get(uint8_t chip, uint16_t at, uint8_t *to, unsigned n)
{
    const uint8_t a[2] = {uint8_t(at >> 8), uint8_t(at)};
    const int rc = geni_i2c_write(&bus, chip, a, 2, 1);
    return rc ? rc : geni_i2c_read(&bus, chip, to, n);
}
static int put(uint8_t chip, uint16_t at, const uint8_t *v, unsigned n)
{
    uint8_t a[8] = {uint8_t(at >> 8), uint8_t(at)};
    memcpy(a + 2, v, n);
    return geni_i2c_write(&bus, chip, a, n + 2, 0);
}

extern "C" int trial(Bench &bench, int argc, char **argv)
{
    b = &bench;
    const char *what = argc > 1 ? argv[1] : "look";
    // The wrapper's two buses, the core's two clocks, and this engine's (gcc-glymur.c), one word for all of the first wrapper.
    constexpr uint32_t votes = 0x62020, wants = 1u << 9 | 1u << 10 | 1u << 11 | 1u << 12 | 1u << 18;
    printf("clock votes %#x; states: m-ahb %#x s-ahb %#x core %#x core2 %#x engine %#x, its source %#x %#x\n", gcc(votes), gcc(0xc542c), gcc(0xc5430), gcc(0xc5434),
           gcc(0xc5448), gcc(0x283e0), gcc(0x283f0), gcc(0x283f4));
    for (unsigned pin : {20u, 21u, 76u}) printf("pin %u: %#x %#x\n", pin, b->lab.get(LabTlmm, 0x1000 * pin), b->lab.get(LabTlmm, 0x1000 * pin + 4));
    if (!strcmp(what, "look")) return 0;
    const uint32_t way = 0x5003c, one = 1u << 30 | 1u << 29 | 1u << 14 | 1;
    printf("QUP0 vote: %d\n", b->dsp.request(&way, &one, 1));
    b->lab.set(LabGcc, votes, gcc(votes) | wants);
    usleep(200);
    printf("clocks: %#x %#x %#x %#x %#x\n", gcc(0xc542c), gcc(0xc5430), gcc(0xc5434), gcc(0xc5448), gcc(0x283e0));
    if ((gcc(0x283e0) | gcc(0xc5430) | gcc(0xc542c)) >> 31) { printf("a clock does not run\n"); return 1; }
    printf("engine: firmware %#x status %#x fifo off %#x clock %#x counters %#x packing %#x %#x ios %#x hw %#x %#x dma %#x\n", se(0x68), se(0x40), se(0x64), se(0x48),
           se(0x278), se(0x260), se(0x264), se(0x908), se(0xe24), se(0xe28), se(0x258));
    // The chip answers while pin 76 is low. Its supply is BOB1 of the main power chip, 3.4 V (Windows' value).
    const uint32_t boost[3] = {0x40000, 0x40008, 0x40004}, volts[3] = {3400, 6, 1};
    printf("boost vote: %d\n", b->dsp.request(boost, volts, 3));
    b->lab.set(LabTlmm, 0x1000 * 76 + 4, 0);
    b->lab.set(LabTlmm, 0x1000 * 76, 1u << 9);
    for (unsigned pin : {20u, 21u}) b->lab.set(LabTlmm, 0x1000 * pin, 3 | 1 << 2);
    usleep(5000);
    int rc = begin();
    printf("bus: %d (%s), pins %#x %#x ios %#x\n", rc, geni_i2c_result_name(rc), b->lab.get(LabTlmm, 20 * 0x1000 + 4), b->lab.get(LabTlmm, 21 * 0x1000 + 4), se(0x908));
    if (rc) return rc;
    uint8_t v[8] = {};
    for (uint8_t chip : {uint8_t(8), uint8_t(9)}) {
        rc = get(chip, 0x100, v, 8);
        printf("chip %u at 0x100: %d (%s) %02x %02x %02x %02x %02x %02x %02x %02x\n", chip, rc, geni_i2c_result_name(rc), v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7]);
    }
    for (unsigned l = 0; l < 7; ++l) {
        uint8_t kind[2] = {}, set[2] = {}, on = 0, state = 0;
        const uint16_t at = uint16_t(0x4000 + 0x100 * l);
        rc = get(9, at + 4, kind, 2);
        if (!rc) rc = get(9, at + 0x40, set, 2);
        if (!rc) rc = get(9, at + 0x46, &on, 1);
        if (!rc) rc = get(9, at + 8, &state, 1);
        printf("rail %u: %d kind %02x %02x, %u mV, on %02x, state %02x\n", l + 1, rc, kind[0], kind[1], set[0] | set[1] << 8, on, state);
    }
    (void)put;
    geni_i2c_stop(&bus);
    return rc;
}

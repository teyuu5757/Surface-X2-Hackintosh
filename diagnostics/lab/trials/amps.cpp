// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The two amplifiers of the speakers, WITHOUT ANY SOUND: power, who they are, their protection set up and read back, power off again. The
// switch of their output (0x3430) is only ever read here, and no stream is opened.
#include "Amps.h"
// What the public specification says these registers must hold for 2S and 4 ohms (wsa884x.c with patches 2154 and 3067), worked out by a
// program of its own and not by the code that sets them.
static constexpr struct { uint16_t at; uint8_t value; } expected[] = {
    {0x3004, 0x66}, {0x3005, 0x77}, {0x3006, 0x40}, {0x300b, 0xd1}, {0x3020, 0x67}, {0x3021, 0x07}, {0x3040, 0xd2}, {0x3045, 0x06},
    {0x3046, 0x14}, {0x3047, 0x19}, {0x3048, 0x1b}, {0x3049, 0x1c}, {0x304c, 0xf6}, {0x306a, 0x02}, {0x3090, 0x6a}, {0x3091, 0x44},
    {0x30a0, 0xf8}, {0x30aa, 0xe3}, {0x30ba, 0x13}, {0x341a, 0x00}, {0x3430, 0x00}, {0x3432, 0xe6}, {0x3433, 0xc0}, {0x3458, 0x79},
    {0x3459, 0x05}, {0x3460, 0x1d}, {0x3461, 0x11}, {0x3473, 0x0a}, {0x3474, 0x08}, {0x3475, 0xf3}, {0x3476, 0x07}, {0x3477, 0x79},
    {0x3479, 0x0b}, {0x347b, 0x8a}, {0x347c, 0x9b}, {0x347d, 0x68}, {0x347f, 0xf0}, {0x3480, 0x20}, {0x3481, 0x83}, {0x3482, 0x7f},
    {0x3483, 0x9d}, {0x3484, 0x82}, {0x3485, 0x8b}, {0x3486, 0x9b}, {0x3487, 0x3f}, {0x348b, 0x00}, {0x34b0, 0x70}, {0x34b9, 0x0e},
    {0x34d0, 0x67}, {0x34d1, 0x21}, {0x34d2, 0x13}, {0x34e1, 0x54}, {0x34e2, 0x58}, {0x34e3, 0x5f}, {0x34e4, 0x63}, {0x34e5, 0x69},
    {0x34e6, 0x6c}, {0x34e7, 0x73}, {0x34e8, 0x7b}, {0x34e9, 0x84}, {0x34ea, 0x8d}, {0x34eb, 0x95}, {0x34ec, 0xa8}, {0x34ed, 0xbb},
    {0x34ee, 0xd1}, {0x34ef, 0xec}, {0x3504, 0xdd}, {0x38a8, 0x20},
};

extern "C" int trial(Bench &b, int argc, char **)
{
    bench = &b;
    int rc = 0;
    // Nothing of the audio system is touched before its power and clocks have been asked for: a read there without them restarted the machine.
    mark("pin");
    printf("pin 204: %#x, %#x\n", lab.get(LabTlmm, 0x1000 * 204), lab.get(LabTlmm, 0x1000 * 204 + 4));
    if (!talk.audio) rc = step("audio system", talk.openAudio());
    if (!rc) rc = step("macro power", hardware(X1E_AR_HW_MACRO, true));
    if (!rc) rc = step("codec power", hardware(X1E_AR_HW_DCODEC, true));
    if (!rc) rc = step("clock", ticks(X1E_AR_CLK_TX_CORE_MCLK, 19200000));
    if (!rc) rc = step("amplifiers' clock", ticks(0x314, 19200000));
    surface8::Codec codec;
    if (!rc) { const auto p = platform(); rc = codec.bind(p); }
    if (!rc) { mark("prepare"); rc = codec.prepare(false); }
    const auto &d = codec.diagnostics();
    printf("prepared: %d; bus %#x, attached %#x, faults %#x; failing at %#llx\n", rc, d.revision, d.slaveStatus, d.busFaults, d.failingAddress);
    for (unsigned i = 0; i < 2; ++i) printf("  %s: %#llx, kind %#x, supply %u, errors %#x\n", i ? "right" : "left", d.id[i], d.otp[i], d.supply[i], d.paError[i]);
    unsigned wrong = 0;
    for (unsigned i = 0; !rc && i < 2; ++i) {
        unsigned same = 0;
        for (const auto &e : expected) {
            uint8_t v = 0;
            if (!codec.peek(i, e.at, v)) { printf("  %#x cannot be read\n", e.at); rc = -1; break; }
            if (v == e.value) ++same; else { ++wrong; printf("  %s %#x: %#x, should be %#x\n", i ? "right" : "left", e.at, v, e.value); }
        }
        uint8_t v[8]{};
        static constexpr uint16_t more[8] = {0x3430, 0x3435, 0x3436, 0x3438, 0x3439, 0x3505, 0x38a6, 0x38a8};
        for (unsigned k = 0; k < 8; ++k) (void)codec.peek(i, more[k], v[k]);
        printf("  %s: %u of %zu as they must be; output switch %u, state %#x %#x, conditions %#x %#x, others %#x %#x %#x\n", i ? "right" : "left", same,
               sizeof(expected) / sizeof(*expected), v[0] & 1, v[1], v[2], v[3], v[4], v[5], v[6], v[7]);
    }
    if (!rc && argc > 1) {      // amps ports: which of the bus's port registers keep what is written, in the bank that is not in use
        const uint32_t bus = 0x480000, bank = (lab.get(LabLpass, bus + 0x104c) ^ 1) & 1;
        for (unsigned port = 0; port < 8; ++port) {
            printf("  port %u:", port + 1);
            for (unsigned reg = 0; reg < 7; ++reg) {
                const uint32_t at = bus + 0x1224 + port * 0x100 + 4 * reg + (reg == 2 ? 0 : 64 * bank), old = lab.get(LabLpass, at), test = reg == 0 ? 0x00010207 : reg == 4 ? 0xf0 : 1;
                lab.set(LabLpass, at, test);
                const uint32_t soon = lab.get(LabLpass, at);
                usleep(1000);
                printf(" +%x %#x %#x>%#x", 4 * reg, old, soon, lab.get(LabLpass, at));
                lab.set(LabLpass, at, old);
            }
            printf("\n");
        }
    }
    if (!rc && (rc = codec.rehearse())) printf("  the channels: %d at %#llx; %#llx: wanted %#x (of %#x), is %#x\n", rc, d.failingAddress, d.left.at, d.left.before, d.left.mask, d.left.now);
    if (!rc) { uint8_t on[2]{}; for (unsigned i = 0; i < 2; ++i) (void)codec.peek(i, 0x3430, on[i]); printf("  the channels can be opened and closed; output switches %u %u\n", on[0] & 1, on[1] & 1); }
    mark("release");
    const int off = codec.release(false);
    (void)ticks(0x314, 0);
    (void)ticks(X1E_AR_CLK_TX_CORE_MCLK, 0);
    (void)hardware(X1E_AR_HW_DCODEC, false);
    (void)hardware(X1E_AR_HW_MACRO, false);
    if (off) printf("  %#llx was %#x (of %#x), is %#x\n", d.left.at, d.left.before, d.left.mask, d.left.now);
    printf("off: %d, amplifiers held off by their pin: %d\n", off, quiet);
    if (!rc) rc = off ? off : wrong ? -2 : 0;
    printf("%s\n", rc ? "FAILED" : "PASS: both amplifiers answer, their protection is set, nothing was switched on");
    return rc;
}

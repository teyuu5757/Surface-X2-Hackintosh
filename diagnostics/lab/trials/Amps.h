// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// What amps.cpp and play.cpp share: the amplifiers' and microphones' surroundings (drivers/audio/Codec.h), and the audio system's votes.
#pragma once
#include "../Trial.h"
#include "../../../drivers/audio/Codec.h"
static Bench *bench;
#define talk (bench->talk)
#define dsp (bench->dsp)
#define lab (bench->lab)
// What comes next, on the disk before it happens: it is still there after a restart.
static void mark(const char *what) { printf("[%s]\n", what); fflush(stdout); (void)fcntl(1, F_FULLFSYNC); }
static bool rail(uint32_t at, uint32_t millivolts)
{
    const uint32_t address[3] = {at, at + 8, at + 4}, data[3] = {millivolts, 7, 1};
    return dsp.request(address, data, 3);
}
static bool quiet = false;      // held off by their pin
static surface8::CodecPlatform platform()
{
    using namespace surface8;
    CodecPlatform p{};
    p.lease = [](void *, CodecLease, bool) { return true; };
    // Never off again: the disk and the USB ports hang on the first one as well.
    p.vote = [](void *, CodecSupply s, bool on) { mark(on ? "supply" : "supply kept"); return !on || (s == CodecSupply::L15B_1800 ? rail(0x40700, 1800) : s == CodecSupply::L18B_1200 ? rail(0x41500, 1200) : rail(0x40500, 1800)); };
    p.reset204 = [](void *, bool off) {
        constexpr uint32_t pin = 0x1000 * 204;
        mark(off ? "amplifiers held off" : "amplifiers awake");
        lab.set(LabTlmm, pin + 4, off ? 0 : 2);
        const uint32_t before = lab.get(LabTlmm, pin);
        lab.set(LabTlmm, pin, (before & 0x800) | (before & 0x800 ? 0x1000 : 0) | 7 << 6 | 1u << 9);
        quiet = off;
        return (lab.get(LabTlmm, pin + 4) >> 1 & 1) == !off;
    };
    // The first touch of each block.
    static bool known[4];
    memset(known, 0, sizeof(known));
    static auto meet = [](uint64_t at) {
        const unsigned k = at >> 16 == 0x6c8 ? 0 : at >> 16 == 0x6c9 ? 1 : at >> 16 == 0x766 ? 2 : 3;
        if (!known[k]) { known[k] = true; mark(k == 0 ? "wire bus" : k == 1 ? "speaker block" : k == 2 ? "microphone block" : "its pins"); }
    };
    p.read32 = [](void *, uint64_t at, uint32_t *v) { meet(at); *v = lab.get(LabLpass, uint32_t(at - labPlaces[LabLpass].at)); return true; };
    p.write32 = [](void *, uint64_t at, uint32_t v) { lab.set(LabLpass, uint32_t(at - labPlaces[LabLpass].at), v); return true; };
    p.delayUs = [](void *, uint32_t us) { usleep(us); };
    p.surface2076 = p.confirmedMicRoute = true;
    p.confirmedPair2S4Ohm = true;       // for this very model: omacom/omarchy-pkgs 3067; and the amplifiers must say themselves that they have 2S
    // The amplifier's supply for each step of the signal, in hundredths of a volt; its code is (V - 1.5) * 255 / 20 + 1.
    static constexpr unsigned volts[15] = {808, 839, 894, 925, 973, 996, 1051, 1114, 1184, 1255, 1318, 1467, 1616, 1788, 2000};
    for (unsigned i = 0; i < 15; ++i) p.pbr[i] = uint8_t((volts[i] - 150) * 255 / 2000 + 1);
    return p;
}
static int step(const char *name, int rc) { if (rc) printf("  %s: %d (status %#x)\n", name, rc, talk.status); return rc; }
static int hardware(uint32_t block, bool on) { mark(on ? "power on" : "power off"); return talk.command(x1e_ar_prm_vote(talk.packet, sizeof(talk.packet), X1E_AR_PRM_IID, talk.token(), block, on)); }
static int ticks(uint32_t clock, uint32_t hz) { mark(hz ? "clock on" : "clock off"); return talk.command(x1e_ar_prm_clock(talk.packet, sizeof(talk.packet), X1E_AR_PRM_IID, talk.token(), clock, hz, 1)); }


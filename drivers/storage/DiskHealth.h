// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// What the internal disk says of its own state: the log page "SMART / Health Information" (NVMe Base Specification, 5.16.1.3). There is no serial number in
// it. NvmeDisk.h asks for it, HealthNote.h passes it on. Tried by tests/storage/health.cpp.
#pragma once
#include <stdint.h>

namespace surface6 {
struct DiskHealth {
    static constexpr unsigned page = 2, bytes = 512, everywhere = 0xffffffff;       // of the whole disk, not of one of its name spaces
    static constexpr unsigned ask = (bytes / 4 - 1) << 16 | page;                   // the command's tenth word: how many words less one, and which page
    static constexpr unsigned coldest = 233, hottest = 423;                         // kelvins that are believed, -40 to 150 C

    int heat = -1;                                      // tenths of a degree Celsius
    unsigned worn = 0, spare = 0, least = 0, warning = 0;   // percent of its life that is used, of spare blocks left, and below which it warns; its warnings as bits
    uint64_t errors = 0, hours = 0, megabytes = 0;      // that it could not correct; switched on; written by the machine, in millions of bytes

    // P: the page as the disk has written it. False: it is none, and nothing of it is taken.
    bool read(const uint8_t *p)
    {
        const unsigned kelvin = p[1] | p[2] << 8;
        if (kelvin < coldest || kelvin > hottest || p[3] > 100 || p[4] > 100 || p[0] & 0xc0) return false;
        // Numbers of 128 bits of which no disk ever needs more than the lower half: read, written, started, hours, cut off, errors.
        static constexpr unsigned wide[] = {32, 48, 112, 128, 144, 160};
        for (const unsigned at : wide) if (word(p + at + 8)) return false;
        const uint64_t units = word(p + 48);            // of 1000 times 512 bytes
        if (units >> 48 || word(p + 128) >> 32) return false;       // more than 100 exabytes, or than 490 000 years
        *this = {};
        heat = int(kelvin) * 10 - 2731;
        worn = p[5];
        spare = p[3];
        least = p[4];
        warning = p[0];
        errors = word(p + 160);
        hours = word(p + 128);
        megabytes = units * 512 / 1000;
        return true;
    }

private:
    static uint64_t word(const uint8_t *p) { uint64_t v = 0; for (unsigned i = 8; i--;) v = v << 8 | p[i]; return v; }
};

// When to ask. Only after somebody has wanted to know, and no more often than every ten seconds. Times are milliseconds of uptime.
struct HealthPace {
    static constexpr unsigned everyMs = 10000;
    unsigned at = 0;
    bool ever = false;
    bool due(bool wanted, unsigned now) const { return wanted && (!ever || now - at >= everyMs); }
    void asked(unsigned now) { at = now; ever = true; }
};
} // namespace surface6

// SPDX-License-Identifier: MIT
// 27.3-0.7.5. How fast the memory and the system cache are, asked for by the processors. Until now nobody asked for them, and they had what the
// firmware had left, whatever the processors did.
//
// The numbers and the way are Linux's, read as a specification: the points are cpu_bwmon_opp_table of glymur.dtsi (kB/s of one channel), the two
// switches SH0 (the system cache, 16 bytes) and MC0 (the memory, 4 bytes) of interconnect/qcom/glymur.c, the word that of bcm-voter.c. The GPU asks
// in the same way for itself (GpuProtocol.h), and the power processor takes the highest wish of all. When to ask for how much follows Guoguang's
// table for the X1E (X1EMemlat.h, MIT), which goes by the processors' clock.
#pragma once
#include "../../platform/PowerVote.h"

namespace surface6 {
struct MemoryVote {
    static constexpr unsigned places = 12;
    static constexpr unsigned kbps[places] = {800000, 2188800, 5414400, 6220800, 6835200, 8371200, 10944000, 12748800, 14745600, 16896000, 19046400, 21332000};
    static constexpr unsigned databaseBytes = 0x20000;
    enum Switch : unsigned { Cache, Memory, Switches };
    static constexpr const char *names[Switches] = {"SH0", "MC0"};
    static constexpr unsigned bytes[Switches] = {16, 4};

    uint32_t address[Switches]{};
    unsigned unit[Switches]{}, width[Switches]{};
    bool known = false;
    unsigned at[Switches]{places, places};      // what is asked for; PLACES: nothing yet

    // What root may ask for (MemoryClock.h).
    static constexpr bool may(int n) { return n == 0 || n == 1 || (n / 100 >= 1 && n / 100 <= int(places) && n % 100 >= 1 && n % 100 <= int(places)); }
    // DATABASE: a copy of the names' table.
    bool find(const uint8_t *database)
    {
        known = false;
        for (unsigned i = 0; i < Switches; ++i) {
            QcomRpmhResource r{};
            // The list ends with the first zero after a number: the unit is 32 bits, so a small one hides the width, and is not used.
            if (qcom_cmd_db_find(database, databaseBytes, names[i], &r) || r.level_count < 3) return false;
            address[i] = r.address;
            unit[i] = r.levels[0] | unsigned(r.levels[1]) << 16;
            width[i] = r.levels[2];
            // Another kind of switch than of a bus has 3 or 4 there.
            if (r.address >> 16 != 5 || !unit[i] || !width[i] || width[i] > 1024) return false;
        }
        return known = true;
    }
    // Commit, valid, and the highest rate that is wanted, in units of the switch; the mean rate, which Linux does not give here, is 0.
    uint32_t word(unsigned which, unsigned place) const
    {
        const uint64_t n = uint64_t(kbps[place]) * width[which] / bytes[which] * 1000 / unit[which];
        return 1u << 30 | 1u << 29 | uint32_t(n > 0x3fff ? 0x3fff : n ? n : 1);
    }
    template<class Board> bool ask(Board &b, unsigned cache, unsigned memory)
    {
        if (!known || cache >= places || memory >= places) return false;
        if (cache == at[Cache] && memory == at[Memory]) return true;
        const uint32_t data[Switches] = {word(Cache, cache), word(Memory, memory)};
        if (!surface8::powerVote(b, address, data, Switches)) return false;
        at[Cache] = cache;
        at[Memory] = memory;
        return true;
    }
};

// When to ask for how much. NEED: how many MHz the busiest core really uses. Two points are enough on the Surface: the one in the middle was no faster
// than the low one for one thread, and the highest copies 22 percent more, with 13 percent less to wait for a line (measured, 27.3-0.7.8). At the low
// one the memory is as fast as it was without any wish of the processors'. Up at once, down after a while, as the processors' own clock.
struct MemoryPace {
    static constexpr int byDefault = 1;
    static constexpr unsigned rest = 4, most = MemoryVote::places - 1, much = 1200, holdMs = 300;
    unsigned at = rest, since = 0;
    unsigned next(unsigned need, unsigned nowMs)
    {
        if (need >= much) { since = nowMs; return at = most; }
        if (nowMs - since >= holdMs) at = rest;
        return at;
    }
};
} // namespace surface6

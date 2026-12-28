// SPDX-License-Identifier: MIT
// 27.3-0.0.4. What the CPU's and the GPU's clocks depend on and another driver
// knows. SurfacePlatform.cpp keeps it, for as long as the system runs; each word
// has one writer, and nobody waits for one. 0 in POWERAT: no battery reading yet.
#pragma once

namespace surface6 {
struct Shared {
    unsigned frames;            // shown by the display (SurfaceDisplay.cpp)
    unsigned external;          // on external power; the rest from the battery (SurfaceSAM.cpp)
    unsigned percent;
    unsigned drain;             // mW out of the battery, 0 while it is charged or idle
    unsigned powerAt;           // when that was read, in milliseconds of uptime

    static unsigned read(const unsigned &v) { return __atomic_load_n(&v, __ATOMIC_ACQUIRE); }
    static void store(unsigned &v, unsigned to) { __atomic_store_n(&v, to, __ATOMIC_RELEASE); }
    void power(bool ac, unsigned pct, unsigned mw, unsigned now)
    {
        store(external, ac);
        store(percent, pct);
        store(drain, mw);
        store(powerAt, now ? now : 1);
    }
};

// How much power may be used. On external power everything; on the battery less,
// less again when it is nearly empty, and STEPS less while more than BUDGET
// flows out of it. The limits are ours, for a tablet with a battery of about 50 Wh.
//
// 27.3-0.0.5: switched off by the user's decision, who wants the same speed on the
// battery. SUPPLY still says for the journal what the machine runs on. The limits
// by temperature are not part of this. To have them back: LIMITS, true.
struct PowerLimit {
    enum Mode : unsigned { Mains, Battery, Low };
    static constexpr unsigned low = 20, budget = 30000, relaxed = 24000, mostSteps = 6;
    static constexpr bool limits = false;
    bool limited = limits;
    unsigned mode = Mains, supply = Mains, steps = 0, seen = 0;
    void look(const Shared *s)
    {
        const unsigned at = s ? Shared::read(s->powerAt) : 0;
        if (!at || at == seen) return;
        seen = at;
        const unsigned drain = Shared::read(s->drain);
        supply = Shared::read(s->external) ? Mains : Shared::read(s->percent) <= low ? Low : Battery;
        mode = limited ? supply : Mains;
        if (mode == Mains) steps = 0;
        else if (drain > budget) { if (steps < mostSteps) ++steps; }
        else if (drain < relaxed && steps) --steps;
    }
};
} // namespace surface6

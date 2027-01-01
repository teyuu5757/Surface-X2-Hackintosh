// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// What the driver of the SAM (platform/sam/SurfaceSAM.cpp) makes of the battery's readings, apart from the wire and from IOKit:
// how often to ask, what the system is told and when, and when the machine has to be switched off. Times are milliseconds of uptime.
#pragma once
#include <stdint.h>

namespace charge {

// How often. The SAM's port is read by asking and has no interrupt, so that also its notice of a charger (Linux, surface_charger.c) would have
// to be looked for. One short question does the same: the adapter alone, twice a second, and everything else at once when the answer has
// changed. Until 27.3-0.2.3 all was asked every three seconds, and a charger took up to that long to be seen.
// The SAM may say later than the adapter whether the battery is charged (Linux asks again after five seconds), hence the closer look.
struct Pace {
    static constexpr unsigned askMs = 500, restMs = 3000, closeMs = 1000, settleMs = 15000;
    enum Step : unsigned { Seen, Charging, Settled, None };
    unsigned since = 0;
    bool close = false, waits = false;

    // Once for each full reading. EDGE: the adapter's answer is another one than in the last. What is worth a line in the journal: that a
    // charger has come or gone, when the battery began to be charged, and if it did not.
    Step look(bool edge, bool external, unsigned state, unsigned now)
    {
        if (edge) {
            since = now;
            close = true;
            waits = external && !(state & 2);
            return Seen;
        }
        if (close && now - since >= settleMs) close = false;
        if (!waits) return None;
        if (state & 2) { waits = false; return Charging; }
        if (close) return None;
        waits = false;
        return Settled;
    }
    unsigned pause() const { return close ? closeMs : restMs; }
};

// Between two full readings, MS long. WAS: on external power at the last one. ASK gives false when there was no answer; that is left to the next
// full reading, which counts such things. The rest ends early when the adapter has come or gone. True: REST says that all is over.
template<class Rest, class Ask> bool watch(unsigned ms, bool was, Rest rest, Ask ask)
{
    for (unsigned done = 0; done < ms;) {
        const unsigned step = ms - done < Pace::askMs ? ms - done : Pace::askMs;
        if (rest(step)) return true;
        done += step;
        bool on = was;
        if (done >= ms) break;
        if (!ask(on)) return rest(ms - done);
        if (on != was) break;
    }
    return false;
}

// What the system is told. On the charger the SAM calls a full battery "discharging" with some 3 mA (1171 of 1174 readings), and at 99 % it goes
// back and forth between "charging" and "discharging" with the load.
struct View {
    static constexpr unsigned holdMs = 30000, stillFull = 98;
    bool charging = false, full = false, external = false, pausing = false;
    unsigned pausedAt = 0;

    void look(bool ac, unsigned state, unsigned percent, unsigned now)
    {
        if (!ac || !external) charging = full = pausing = false;
        external = ac;
        if (!ac) return;
        // Full once it has been charged to the end, and until it is clearly below that.
        full = percent >= 100 ? full || !(state & 2) : full && percent >= stillFull;
        if (full) charging = pausing = false;
        else if (state & 2) { charging = true; pausing = false; }
        else if (!charging) return;
        // Bit 3: the charge is limited on purpose (ACPI), so there is nothing to wait for.
        else if (state & 8) charging = pausing = false;
        else if (!pausing) { pausing = true; pausedAt = now; }
        else if (now - pausedAt >= holdMs) charging = pausing = false;
    }
};

// When. The voltage and the current are never the same twice, and every notice wakes all programs that show the battery. What can be seen is
// passed on at once, the rest twice a minute.
struct Notice {
    static constexpr unsigned everyMs = 30000;
    unsigned last = 0, at = 0;
    bool any = false;
    bool due(unsigned seen, unsigned now)
    {
        if (any && seen == last && now - at < everyMs) return false;
        any = true;
        last = seen;
        at = now;
        return true;
    }
};

// The end. The machine cannot sleep yet, and without this it would run until its supply breaks off. LIMIT: percent, 0 for never. Several
// readings in a row, and not in the first two minutes: whoever starts with an empty battery has the time to bring the charger.
struct Last {
    static constexpr unsigned percent = 2, readings = 3, earliestMs = 120000;
    unsigned seen = 0;
    bool said = false;
    // True once.
    bool look(bool external, unsigned pct, unsigned limit, unsigned now)
    {
        if (external || !limit || pct > limit) { seen = 0; return false; }
        if (seen < readings) ++seen;
        if (said || seen < readings || now < earliestMs) return false;
        return said = true;
    }
};

// mWh in mAh, by the voltage that the pack is named with. 0: not known.
inline unsigned milliampHours(uint32_t value, uint32_t unit, uint32_t nominalMv)
{
    if (!value || value == UINT32_MAX) return 0;
    if (unit) return value;
    return nominalMv < 3000 || nominalMv > 30000 ? 0 : unsigned(uint64_t(value) * 1000 / nominalMv);
}

} // namespace charge

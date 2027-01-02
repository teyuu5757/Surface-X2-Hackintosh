// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-1.1.11, "sysctl debug.surface_quiet_seen": what the balanced mode by need has done since the start, for everybody. All figures only grow, so the difference of two looks is the time between:
// milliseconds of each arrangement (CpuQuiet in CpuScale.h), what ended or began them, how often a clock was set, and for each group its clock times the time, in MHz times seconds.
#pragma once
#include <libkern/libkern.h>
#include <sys/sysctl.h>

namespace surface6 {
struct QuietNote {
    static constexpr unsigned whos = 3, reasons = 8;
    static inline unsigned who, changes, why, sets;
    static inline uint64_t ms[whos], clock[2], total;       // CLOCK: MHz times milliseconds
    static inline unsigned of[reasons];
    static inline unsigned mean[2], all[2], back[2], utility[2];        // what the busiest core of a group does just now, and all of them together, in MHz; percent of a core for threads in the background, and for longer work
    static inline uint64_t film[2];                         // milliseconds in which the lower floor beside a film was allowed
    // Of the group that works, while debug.surface_film_floor is set: milliseconds for each of CpuGovernor::FilmNo, and how often each of them has ended the time in which it was allowed.
    static constexpr unsigned filmNos = 7;
    static inline uint64_t filmNo[filmNos];
    static inline unsigned filmEnds[filmNos], filmWas;
    static void noFilm(unsigned why, unsigned passed) { if (why >= filmNos) return; filmNo[why] += passed; if (why && !filmWas) ++filmEnds[why]; filmWas = why; }
    static void does(unsigned n, unsigned busiest, unsigned together, unsigned behind, unsigned longer, unsigned passed) { mean[n] = busiest; all[n] = together; back[n] = behind; utility[n] = longer; film[n] += passed; }
    static void add(unsigned now, unsigned passed, unsigned first, unsigned second)
    {
        if (now < whos) ms[now] += passed;
        who = now;
        total += passed;
        clock[0] += uint64_t(first) * passed;
        clock[1] += uint64_t(second) * passed;
    }
    static int show(struct sysctl_oid *, void *, int, struct sysctl_req *req)
    {
        char text[800];
        int n = snprintf(text, sizeof(text), "who=%u changes=%u why=%u sets=%u ms=%llu all=%llu one=%llu little=%llu first=%llu second=%llu calm=%u input=%u program=%u busy=%u crowd=%u work=%u disk=%u "
                 "mean0=%u mean1=%u sum0=%u sum1=%u back0=%u back1=%u util0=%u util1=%u film0=%llu film1=%llu",
                 who, changes, why, sets, (unsigned long long)total, (unsigned long long)ms[0], (unsigned long long)ms[1], (unsigned long long)ms[2],
                 (unsigned long long)(clock[0] / 1000), (unsigned long long)(clock[1] / 1000), of[0], of[1], of[2], of[3], of[4], of[5], of[6],
                 mean[0], mean[1], all[0], all[1], back[0], back[1], utility[0], utility[1], (unsigned long long)film[0], (unsigned long long)film[1]);
        // What has kept the lower floor away: allowed, no pictures, a hand, the disk, two heavy looks, a heavy average, the wait after one of these.
        for (unsigned i = 0; i < filmNos && n > 0 && unsigned(n) < sizeof(text); ++i) n += snprintf(text + n, sizeof(text) - unsigned(n), i ? ",%llu" : " filmno=%llu", (unsigned long long)filmNo[i]);
        for (unsigned i = 0; i < filmNos && n > 0 && unsigned(n) < sizeof(text); ++i) n += snprintf(text + n, sizeof(text) - unsigned(n), i ? ",%u" : " filmends=%u", filmEnds[i]);
        return SYSCTL_OUT(req, text, strlen(text) + 1);
    }
    static void begin();
};
} // namespace surface6
SYSCTL_DECL(_debug);
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_quiet_seen, CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_LOCKED, nullptr, 0, surface6::QuietNote::show, "A", "Surface: what the balanced mode by need has done");
inline void surface6::QuietNote::begin() { sysctl_register_oid(&sysctl__debug_surface_quiet_seen); }

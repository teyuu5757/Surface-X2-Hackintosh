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
        char text[320];
        snprintf(text, sizeof(text), "who=%u changes=%u why=%u sets=%u ms=%llu all=%llu one=%llu little=%llu first=%llu second=%llu calm=%u input=%u program=%u busy=%u crowd=%u work=%u disk=%u",
                 who, changes, why, sets, (unsigned long long)total, (unsigned long long)ms[0], (unsigned long long)ms[1], (unsigned long long)ms[2],
                 (unsigned long long)(clock[0] / 1000), (unsigned long long)(clock[1] / 1000), of[0], of[1], of[2], of[3], of[4], of[5], of[6]);
        return SYSCTL_OUT(req, text, strlen(text) + 1);
    }
    static void begin();
};
} // namespace surface6
SYSCTL_DECL(_debug);
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_quiet_seen, CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_LOCKED, nullptr, 0, surface6::QuietNote::show, "A", "Surface: what the balanced mode by need has done");
inline void surface6::QuietNote::begin() { sysctl_register_oid(&sysctl__debug_surface_quiet_seen); }

// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// "sysctl debug.surface_cpu_clocks": the clock that SurfaceCPU has set for each group of six cores, and the highest that temperature and supply allow it
// now, both in MHz; 0 while a group is not governed. Everybody may read it and nobody may write it. One line of NAME=NUMBER. What is given is what was
// asked for and not a measurement: whoever reads makes nobody wait, and touches no hardware.
#pragma once
#include <IOKit/IOLib.h>
#include <sys/sysctl.h>

SYSCTL_DECL(_debug);
namespace surface6 {
struct ClockNote {
    static constexpr unsigned groups = 2, cores = 6;
    static inline unsigned mhz[groups], cap[groups];
    static void begin();
    static void say(unsigned group, unsigned now, unsigned most)
    {
        __atomic_store_n(&mhz[group], now, __ATOMIC_RELAXED);
        __atomic_store_n(&cap[group], most, __ATOMIC_RELAXED);
    }
    static int show(struct sysctl_oid *, void *, int, struct sysctl_req *req)
    {
        const auto get = [](const unsigned &v) { return __atomic_load_n(&v, __ATOMIC_RELAXED); };
        char text[96];
        snprintf(text, sizeof(text), "v=1 clusters=%u cores=%u mhz0=%u cap0=%u mhz1=%u cap1=%u", groups, cores, get(mhz[0]), get(cap[0]), get(mhz[1]), get(cap[1]));
        return SYSCTL_OUT(req, text, strlen(text) + 1);
    }
};
} // namespace surface6
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_cpu_clocks, CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_LOCKED, nullptr, 0, surface6::ClockNote::show, "A", "Surface: the clock set for each group of cores");
inline void surface6::ClockNote::begin() { sysctl_register_oid(&sysctl__debug_surface_cpu_clocks); }

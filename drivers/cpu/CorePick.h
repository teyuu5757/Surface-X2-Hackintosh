// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.7.6. Which cores work goes to first. The second group reaches 4.03 GHz and the first 3.42, and until now the system took the first free core,
// so that little work always ended on the slower ones. Now it takes a free fast one; if none is free the slower ones work as before. The masks are
// XNU's own (sched_perfcontrol_edge_cpu_rotation_bitmasks_set, by which Apple's power management moves work between cores).
// "sysctl debug.surface_cores": 1 so, 0 as before.
#pragma once
#include <IOKit/IOLib.h>
#include <sys/sysctl.h>
extern "C" void sched_perfcontrol_edge_cpu_rotation_bitmasks_set(uint32_t set, uint64_t preferred, uint64_t avoided);

SYSCTL_DECL(_debug);
static int coresWanted = 1;
// Not SYSCTL_INT: that makes a permanent one, and the kernel ends itself when a driver brings such a thing later (27.3-0.7.6).
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_cores, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED, &coresWanted, 0, sysctl_handle_int, "I", "Surface: the faster cores first");

namespace surface6 {
struct CorePick {
    static constexpr uint64_t slower = 0x03f, faster = 0xfc0;       // one set of twelve for the scheduler, numbered by groups (SurfaceCPU::run checks it)
    int now = 0;
    void begin() { sysctl_register_oid(&sysctl__debug_surface_cores); }
    // CAN: the clock of the faster group is governed. Now and then.
    void follow(bool can)
    {
        const int to = can && __atomic_load_n(&coresWanted, __ATOMIC_RELAXED) == 1;
        if (to == now) return;
        now = to;
        sched_perfcontrol_edge_cpu_rotation_bitmasks_set(0, to ? faster : 0, to ? slower : 0);
    }
};
} // namespace surface6

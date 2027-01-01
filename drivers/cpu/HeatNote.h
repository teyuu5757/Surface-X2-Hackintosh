// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// "sysctl debug.surface_heat": the hottest of the processor's sensors in tenths of a degree, -1 while it is not known. Everybody may read it and nobody
// may write it. It is the value by which SurfaceCPU limits the clocks, twice a second: whoever asks reads no sensor, and makes nobody wait.
#pragma once
#include <IOKit/IOLib.h>
#include <sys/sysctl.h>

SYSCTL_DECL(_debug);
static int heatNow = -1;
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_heat, CTLTYPE_INT | CTLFLAG_RD | CTLFLAG_LOCKED, &heatNow, 0, sysctl_handle_int, "I", "Surface: the hottest processor sensor, tenths of a degree");

namespace surface6 {
struct HeatNote {
    static void begin() { sysctl_register_oid(&sysctl__debug_surface_heat); }
    static void say(int tenths) { __atomic_store_n(&heatNow, tenths, __ATOMIC_RELAXED); }
};
} // namespace surface6

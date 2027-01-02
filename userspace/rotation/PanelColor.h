// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-1.1.21. Whether this session takes the colour profile of the built-in panel that comes with us (userspace/color, installer/panel_profile.py). Once: whoever chooses another one afterwards
// in System Settings keeps it, and so does whoever has one of their own already. The Display P3 that the system comes with is none of those, and neither is the one that macOS makes up.
#pragma once
#include <stdbool.h>
#include <string.h>

#define COLOR_OURS "/Library/ColorSync/Profiles/SurfacePro13OLED.icc"
#define COLOR_P3 "/System/Library/ColorSync/Profiles/Display P3.icc"
enum { kColorLeave, kColorKeep, kColorTake };       // KEEP: nothing is changed, and it is not asked again either

// PANEL: the built-in one is the one that was measured. FILE: our profile is there. DONE: it was seen to before. NOW: the file that is chosen for the panel, or NULL for none.
static inline int color_step(bool panel, bool file, bool done, const char *now)
{
    if (!panel || !file || done) return kColorLeave;
    return !now || !strcmp(now, COLOR_P3) ? kColorTake : kColorKeep;
}

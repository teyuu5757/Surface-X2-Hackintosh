// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// userspace/rotation/PanelColor.h: when the panel's measured profile is chosen.
#undef NDEBUG
#include "../../userspace/rotation/PanelColor.h"
#include <assert.h>
#include <stdio.h>

int main(void)
{
    const char *const own = "/Users/Shared/mine.icc";
    assert(color_step(true, true, false, NULL) == kColorTake && color_step(true, true, false, COLOR_P3) == kColorTake);
    // Somebody's own stays, and ours is chosen already; neither is asked for again.
    assert(color_step(true, true, false, own) == kColorKeep && color_step(true, true, false, COLOR_OURS) == kColorKeep);
    // Done once: nothing any more, whatever is chosen now. Another panel, or no file: nothing, and not noted either.
    const char *const all[] = {NULL, COLOR_P3, own, COLOR_OURS};
    for (int i = 0; i < 4; ++i) assert(color_step(true, true, true, all[i]) == kColorLeave && color_step(false, true, false, all[i]) == kColorLeave && color_step(true, false, false, all[i]) == kColorLeave);
    puts("PASS");
}

// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-1.0.20. The words of debug.surface_mode (ModeSwitch.h), for the kernel and for tests/platform/mode.cpp. A program may rely on "v=1": another form would have another number.
#pragma once
#include "Shared.h"

namespace surface6 {
struct ModeWord {
    static constexpr unsigned room = 64;
    // One of the three numbers as a character, and behind it at most the zero that sysctl(8) writes as well.
    static bool take(const char *word, unsigned length, unsigned &wanted)
    {
        if (!length || length > 2 || (length == 2 && word[1]) || word[0] < '0' || word[0] >= char('0' + Shared::Modes)) return false;
        wanted = unsigned(word[0] - '0');
        return true;
    }
    static int print(const Shared *s, char *text, unsigned size)
    {
        return snprintf(text, size, "v=1 wanted=%u now=%u external=%u", s ? Shared::read(s->wantedMode) : 0, Shared::mode(s), s ? unsigned(Shared::read(s->external) != 0) : 0);
    }
};
} // namespace surface6

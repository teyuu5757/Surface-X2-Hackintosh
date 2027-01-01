// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.9.0. What the system wants to tell the keyboard cover: the light in the caps lock key. The system asks from a thread of its own, and only the
// SAM's thread speaks to the SAM, so it waits here for that. Whoever uses it holds a lock.
#pragma once
#include <stdint.h>

namespace surface6 {
struct CoverMail {
    static constexpr unsigned room = 4, longest = 8;
    struct Letter { uint8_t part, feature, size, bytes[longest]; };
    Letter letters[room]{};
    unsigned put = 0, taken = 0, lost = 0;

    // The last word counts: with no room left the oldest one goes.
    bool post(unsigned part, bool feature, const uint8_t *bytes, unsigned size)
    {
        if (!size || size > longest) return false;
        if (put - taken == room) { ++taken; ++lost; }
        Letter &l = letters[put++ % room];
        l = {uint8_t(part), uint8_t(feature), uint8_t(size), {}};
        for (unsigned i = 0; i < size; ++i) l.bytes[i] = bytes[i];
        return true;
    }
    bool take(Letter &out)
    {
        if (put == taken) return false;
        out = letters[taken++ % room];
        return true;
    }
};
} // namespace surface6

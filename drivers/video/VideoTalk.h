// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-1.1.12. What was last said between the driver and the video unit's firmware, for the journal when that has stopped. It has done so three times since December, out of some
// 2200 films that were opened, each time beside a running one and between the new film's START and its first answer, with an access to address 0x10 of its own (0x5000003).
// No content: when, for which film, which message. With the lock. Who includes this has snprintf().
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace surface9 {
struct VideoTalk {
    static constexpr unsigned kept = 32, line = 8;
    struct Word { uint32_t us, sid, type; uint8_t port, ours; } word[kept];
    unsigned count;

    void said(uint64_t now, uint32_t sid, uint32_t type, uint32_t port, bool ours)
    {
        word[count++ % kept] = {uint32_t(now), sid, type, uint8_t(port), uint8_t(ours)};
    }
    // The Nth line of them, the oldest first: "-1234:117>1000005.1", so many microseconds before NOW, the film, > from us or < from the firmware, the message and the port. False: no more.
    template<size_t Room> bool tell(uint64_t now, unsigned n, char (&text)[Room]) const
    {
        const unsigned all = count < kept ? count : kept, from = n * line;
        if (from >= all) return false;
        size_t at = 0;
        text[0] = 0;
        for (unsigned i = from; i < all && i < from + line; ++i) {
            const Word &w = word[(count - all + i) % kept];
            const int more = snprintf(text + at, Room - at, "%s-%u:%x%c%x.%u", i == from ? "" : " ", uint32_t(now) - w.us, w.sid, w.ours ? '>' : '<', w.type, unsigned(w.port));
            if (more < 0 || size_t(more) >= Room - at) { text[at] = 0; break; }
            at += size_t(more);
        }
        return true;
    }
};
} // namespace surface9

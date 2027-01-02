// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-1.1.8. Whether the Wi-Fi radio may sleep between packets because nothing much is sent, first with a dark display alone. Measured on the dark, idle machine (27.3-1.1.6, five times): 5.27 instead of 5.61 W, and what comes after
// a silence comes 120 ms later instead of 9. Since 27.3-1.1.20 it does so beside a lit display, too, as on a Mac (the user's word, 2027-01-03), and somebody who looks waits those 120 ms for the
// first answer after a silence. Never while something is being sent, and not before a connection has stood for half a minute: joining, changing the network and the start go on undisturbed.
//
// BUSY is 20 packets a second, both ways together. A radio that is awake costs 0.34 W more, and the whole dark machine takes 5.3 W: a transfer that lasts only a fifteenth longer for the radio's sleep has
// cost more than was saved. With full packets 20 a second are 30 KB/s, so every download and every file over ssh counts, and somebody who types over ssh does, too (each key goes and comes back, and is
// answered for). What a network says by itself, a few packets a second, does not. [inferred; the measuring script counts what there is]
//
// It asks at most once in ROUND, on the Wi-Fi driver's own thread, which comes by four times a second anyway: no timer, no thread and no wakeup more. Times are milliseconds since the start.
#pragma once
#include <stdint.h>

namespace surface6 {
struct RadioRest {
    static constexpr unsigned round = 1000, busy = 20, calm = 10000, calmLit = 3000, joined = 30000;
    bool rests = false;
    unsigned lit = 0;               // the last time that the display began to come on, as Shared::litAt has it
    unsigned from = 0;              // dark and not busy since then; 0: it is not
    unsigned at = 0, seen = 0;      // the last round, and the packets until then
    unsigned times = 0, lights = 0, traffics = 0, most = 0;     // how often it went to rest, was called by the display and by traffic; the most packets in a second while it rested

    unsigned up = 0;                // connected since then; 0: it is not
    bool stood = false;             // for long enough

    // CONNECTED: now. Whether it has been for long enough.
    bool stands(bool connected, unsigned now)
    {
        if (!connected) { up = 0; stood = false; }
        else if (!up) up = now ? now : 1;
        else if (int(now - up) >= int(joined)) stood = true;
        return stood;
    }
    // ON: the switch, and a connection that STANDS. LIGHT: also beside a lit display. LITAT: when the display began to come on last. PACKETS: how many there were, both ways.
    bool look(bool on, bool dark, unsigned litAt, unsigned packets, unsigned now, bool light = false)
    {
        if (litAt != lit) {                 // before its first picture, while it still counts as dark
            lit = litAt;
            lights += rests;
            from = 0;
            return rests = false;
        }
        if (!on || !(dark || light)) {
            lights += on && rests;
            from = 0;
            return rests = false;
        }
        if (!from) {
            from = at = now ? now : 1;
            seen = packets;
            return rests;
        }
        const unsigned passed = now - at;
        if (passed < round) return rests;
        const unsigned many = unsigned(uint64_t(packets - seen) * 1000 / passed);
        at = now;
        seen = packets;
        if (rests && many > most) most = many;
        if (many >= busy) {
            traffics += rests;
            from = now ? now : 1;
            return rests = false;
        }
        if (!rests && now - from >= (dark ? calm : calmLit)) {
            rests = true;
            ++times;
        }
        return rests;
    }
};
} // namespace surface6

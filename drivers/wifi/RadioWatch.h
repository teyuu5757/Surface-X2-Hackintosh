// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-1.2.3. Whether a connection that is said to stand carries anything, and the way back if it does not.
//
// Behind a sleep of the machine nobody knows what the access point still thinks of us: one that has given a station up does not have to be heard by it, and while the driver says "connected" macOS has no
// reason to join again. So for a while behind each wake this acts (ACTS). At any other time it only tells the journal, for no such connection has been seen yet.
//
// The sign is that we send and hear nothing at all, not even what the network says to everybody. First the radio is kept awake, for what it misses while it rests between packets (RadioRest.h) comes then. If
// that does not help, the connection is given up, and macOS joins as after any loss. If there is none after that, the radio is switched off and on, twice at the most.
//
// It is asked on the Wi-Fi driver's own thread, four times a second at the least. Times are milliseconds since the start.
#pragma once
#include <stdint.h>

namespace surface6 {
struct RadioWatch {
    enum Act : unsigned { Nothing, Awake, Leave, Off, On, Silent, Heard };      // the last two are for the journal: a silence that nobody does anything about, and its end
    // QUIET: so long nothing is heard although LEAST packets went out. DEAF: so long again, awake, and MORE packets. HOLD: how long it is kept awake. REJOIN: how long macOS has for a new connection. SETTLE: how
    // long the radio stays off.
    static constexpr unsigned quiet = 8000, least = 4, deaf = 12000, more = 6, hold = 60000, rejoin = 45000, settle = 2000, most = 2;
    bool up = false, tried = false, noted = false;      // connected; kept awake because of this silence, or only noted
    unsigned heard = 0, sent = 0, since = 0;        // the packets that came, those that had gone out when the last one came, and when
    unsigned at = 0, until = 0;             // since when it is kept awake, and how long; 0: it is not
    unsigned wanted = 0, tries = 0, off = 0;        // since when a connection is missed, 0: it is not; how often the radio was switched for it; since when it is off
    // How often: kept awake, and that was enough; given up; switched off and on. LONGEST: silence with packets going out.
    unsigned woken = 0, cured = 0, left = 0, cycled = 0, longest = 0;

    static unsigned some(unsigned now) { return now ? now : 1; }
    // There was a connection, and the radio has been switched off for a sleep of the machine.
    void expect(unsigned now) { wanted = some(now); tries = 0; }
    // What it misses while it rests it has missed twice: no rest any more in this start.
    bool spoilt() const { return cured >= 2; }
    bool mayRest(unsigned now)
    {
        if (until && int(now - until) >= 0) until = 0;
        return !until && !spoilt();
    }
    // CONNECTED: the driver says so. JOINING: it is on its way. WISHED: the radio is switched on, and the user has not left the network. CAME and WENT: packets since the start.
    Act look(bool connected, bool joining, bool wished, unsigned came, unsigned went, unsigned now, bool acts = true)
    {
        if (off) {                          // whatever has happened meanwhile, it is not left off
            if (int(now - off) < int(settle)) return Nothing;
            off = 0;
            return wished ? On : Nothing;
        }
        if (!connected) {
            up = tried = noted = false;
            if (!wished) wanted = 0;
            if (!wanted || joining || int(now - wanted) < int(rejoin)) return Nothing;
            if (tries == most) { wanted = 0; return Nothing; }
            ++tries; ++cycled;
            wanted = off = some(now);
            return Off;
        }
        wanted = tries = 0;
        if (!up || came != heard) {
            cured += up && tried;
            const Act end = up && noted ? Heard : Nothing;
            up = true; tried = noted = false;
            heard = came; sent = went; since = now;
            return end;
        }
        const unsigned silent = now - since, out = went - sent;
        if (out >= least && silent > longest) longest = silent;
        if (!tried) {
            if (silent < quiet || out < least || (noted && !acts)) return Nothing;
            if (!acts) { noted = true; return Silent; }
            tried = true;
            sent = went; at = now; until = some(now + hold);
            ++woken;
            return Awake;
        }
        if (now - at < deaf || out < more) return Nothing;
        up = tried = false;
        ++left;
        expect(now);
        return Leave;
    }
};

// What the radio's component says of a fault, for the journal, in which no name and no address may be. Only lines of the parts that know no names (WHO), and none with a quotation mark or with the word SSID;
// addresses are taken out, those of stations (six pairs) and of IP, and long hexadecimal numbers with them.
struct RadioWord {
    static constexpr unsigned room = 140;
    static bool digit(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
    static char small(char c) { return c >= 'A' && c <= 'Z' ? char(c + 32) : c; }
    static const char *find(const char *in, const char *what)
    {
        for (; *in; ++in) {
            unsigned i = 0;
            while (what[i] && small(in[i]) == what[i]) ++i;
            if (!what[i]) return in;
        }
        return nullptr;
    }
    // The bytes in OUT, with a zero behind them; 0: not for the journal.
    static unsigned take(const char *line, char (&out)[room])
    {
        static constexpr const char *who[] = {"ath12k", "mhi", "stuck:", "rddm:", "wifi: radio", "wifi: beacon", "wifi: access point ended", "qmi"};
        bool ours = false;
        for (const char *w : who) ours |= find(line, w) != nullptr;
        if (!ours || find(line, "ssid") || find(line, "\"") || find(line, "'")) return 0;
        unsigned n = 0;
        for (const char *c = line; *c && n + 1 < room;) {
            unsigned run = 0, marks = 0;
            while (digit(c[run]) || ((c[run] == ':' || c[run] == '.') && run && (digit(c[run + 1]) || c[run + 1] == ':'))) { marks += c[run] == ':' || c[run] == '.'; ++run; }
            if (marks >= 3 || run > 8) { out[n++] = '*'; c += run; continue; }      // an address
            if (!run) run = 1;
            for (; run && n + 1 < room; --run, ++c) out[n++] = *c >= ' ' && *c < 127 ? *c : ' ';
        }
        while (n && out[n - 1] == ' ') --n;
        out[n] = 0;
        return n;
    }
};
} // namespace surface6

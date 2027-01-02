// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-1.1.5. Which lines go into the journal once its first file is full (Journal.h, turn). Until then every line does: that file is what is read after a start. Afterwards some eighty
// kinds of line that say the same again every few seconds would fill a file in seventeen minutes, so of those (FIXED) only these are written:
//   - each once at the beginning of every file, so that a file can be read by itself
//   - at once, if a word that stands for trouble or for a state has another value (ALARMS): an error that is counted, the charger, the connection. One that goes on and on waits twice as
//     long each time, from SOON up to SELDOM
//   - otherwise, if something in it is different, after SELDOM; and after MOST in any case
// A line of any other kind tells of something that has happened, and always goes in.
//
// Only lines whose numbers count from the start of the machine may be in FIXED: with a longer distance those stay right. What a driver counts since its last line (cputime) it has to
// space out by itself: Shared::seldom.
#pragma once
#include <stdint.h>

namespace sam {
// Zero is right for all of it but NOW.
struct Thin {
    static constexpr unsigned slots = 128, soon = 30000, seldom = 300000, most = 3600000;       // milliseconds
    static constexpr const char *fixed =
        " sensor directory queues wlan network wifiuc wifilist wifijoin wifiway wifiair wificountry radiobeat transfer startup download preflight delivery forwarding milestones aer traffic eventq boarddata"
        " reserve domain ranges access stage2 walk aliases cmdq binding smmu dpcd panel screen backlight rate vary still panelrest ninety follow followuse ratelink timeline logcost"                     // SurfaceJournal.cpp
        " btscan btpair btair btclassic btsecurity btspeed btwake btflow btos transport qca edl hci bt receive"                                                      // BluetoothDriver.h
        " finger hid layout touchpower touch input touchrate touchwake touchedge touchkinds"                                                                          // TouchDriver.h
        " temp power uart probe link clock fan diskio ";                                                                                                            // SurfaceSAM.cpp, SurfaceNVMe.cpp
    // Parts of a name. What only says when or how often somebody has looked (IDLE, whole names) is no difference.
    static constexpr const char *alarms = " err fail fault lost refus reject stuck miss reset repair drop timeout nak nack wrong bad strange denial cause why stage state ready result disconnect"
                                          " garbage deaf loser unsure reason connection attached linked driver ac given ";
    static constexpr const char *idle = " n at now scan up sam calendar polls sampled passes disk console reports ";
    struct Slot { uint32_t kind, text, alarm; unsigned at, wait; };
    Slot slot[slots];
    unsigned file, left;            // the file that the slots are of; lines that were left out
    unsigned (*now)();              // milliseconds of uptime

    // LINE is whole, with its end. FILE: Journal::turn.
    bool pass(const char *line, unsigned n, unsigned turn)
    {
        if (!turn) return true;
        if (turn != file) { file = turn; for (auto &s : slot) s = {}; }
        static constexpr char head[] = "Surface M61 ";
        constexpr unsigned begin = sizeof(head) - 1;
        for (unsigned i = 0; i < begin; ++i) if (i >= n || line[i] != head[i]) return true;
        unsigned end = begin;
        while (end < n && line[end] != ' ' && line[end] != '\n') ++end;
        if (!word(fixed, line + begin, end - begin)) return true;
        uint32_t kind = hash(first, line + begin, end - begin), text = first, alarm = first;
        for (unsigned at = end; at < n;) {
            while (at < n && (line[at] == ' ' || line[at] == '\n')) ++at;
            unsigned stop = at, is = at;
            while (stop < n && line[stop] != ' ' && line[stop] != '\n') ++stop;
            while (is < stop && line[is] != '=') ++is;
            const unsigned name = is - at;
            if (name == 7 && same(line + at, "channel", 7)) kind = hash(kind, line + at, stop - at);      // of nine sensors each has its own
            if (name && !word(idle, line + at, name)) text = hash(text, line + at, stop - at);
            if (name && part(alarms, line + at, name)) alarm = hash(alarm, line + at, stop - at);
            at = stop;
        }
        Slot *s = nullptr;
        for (auto &one : slot) if (one.kind == kind || !one.kind) { s = &one; break; }
        if (!s) return true;                            // more kinds than there is room for: rather too much
        const unsigned t = now(), since = t - s->at;
        bool goes = true;
        unsigned wait = soon;
        if (s->kind) {
            if (alarm != s->alarm) {
                goes = since >= s->wait;
                if (since < s->wait + seldom) wait = s->wait < seldom / 2 ? s->wait * 2 : seldom;         // it goes on and on
            }
            else goes = since >= most || (text != s->text && since >= seldom);
        }
        if (!goes) { ++left; return false; }
        *s = {kind, text, alarm, t, wait};
        return true;
    }
private:
    friend struct Beat;
    static constexpr uint32_t first = 2166136261u;
    static uint32_t hash(uint32_t h, const char *c, unsigned n) { while (n--) h = (h ^ uint8_t(*c++)) * 16777619u; return h ? h : 1; }
    static bool same(const char *a, const char *b, unsigned n) { while (n--) if (*a++ != *b++) return false; return true; }
    // LIST has a blank before and behind each of its words. WORD: one of them is all of C; PART: one of them is in C, or is all of it if it has two letters or less.
    static bool word(const char *list, const char *c, unsigned n)
    {
        for (const char *w = list; *w; ++w) {
            if (*w != ' ') continue;
            unsigned i = 0;
            while (i < n && w[1 + i] == c[i] && w[1 + i] != ' ') ++i;
            if (i == n && w[1 + i] == ' ') return true;
        }
        return false;
    }
    static bool part(const char *list, const char *c, unsigned n)
    {
        for (const char *w = list; w[1]; ) {
            const char *e = ++w;
            while (*e != ' ') ++e;
            const unsigned k = unsigned(e - w);
            if (k <= 2 ? n == k && same(w, c, k) : n >= k) for (unsigned i = 0; i + k <= n; ++i) if (same(w, c + i, k)) return true;
            w = e;
        }
        return false;
    }
};
} // namespace sam

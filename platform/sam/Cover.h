// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.9.0. The keyboard cover. Its keyboard and its touchpad are HID devices behind the SAM: the SAM says whether a cover is there, and then the
// cover's own controller (target 2, "KIP") gives the devices' descriptors and sends each report as an event. So it is on every Surface Pro from the
// 8th on (Linux: surface_aggregator_hub.c, surface_hid.c, surface_aggregator_registry.c, read as a specification; its list for the Surface Pro 11
// with a Snapdragon has the same three devices). What the reports mean is in the descriptors, and is for the system to say.
//
// These events are not acknowledged and do not come again, and the serial engine keeps 64 bytes: two of them. That is enough for keys and a mouse at 125 a
// second, asked every four milliseconds; the reports of several fingers would need an interrupt that empties the engine.
//
// Not measured on the Surface Pro of the 12th edition yet. The touchpad is left in the mode it starts in, in which such a pad gives the reports of a
// mouse; several fingers would need another mode and somebody who makes gestures of them.
#pragma once
#include <stdint.h>
#include "Sam.h"

namespace sam {

struct Cover {
    enum Part : unsigned { Keyboard, Touchpad, Parts };
    static constexpr uint8_t instance[Parts] = {1, 3};
    static constexpr unsigned settleMs = 250, againMs = 2000, confirmMs = 10000, tries = 3, most = 2048;
    enum State : unsigned { Unasked, Unknown, Away, Settling, Here };
    enum Entry : uint8_t { Hid, Report, Attributes };
    struct Facts {
        uint16_t vendor, product, version;
        uint8_t country;
        unsigned bytes;
        const uint8_t *descriptor;
    };
    unsigned state = Unasked, since = 0, asked = 0, failed = 0;
    unsigned error = 0, why = 0;            // of the last request; of the last part that the system did not get
    unsigned given = 0;                     // the parts that the system has, a bit for each
    unsigned reports[Parts]{}, sizes[Parts]{};      // how many, and the longest: never what was in them
    unsigned arrivals = 0;
    bool wanted = false;                    // what the SAM said last
    uint8_t descriptor[most]{};

    // From the link, for every event: a report goes to the system at once, all else waits for step().
    template<class Host> void hear(const Event &e, unsigned now, Host &host)
    {
        if (e.category == 0x0e && e.target == 1 && e.id == 0x2c && e.size) return said(e.data[0] != 0, now);
        if (e.category != 0x15 || e.target != 2 || e.id || !e.size) return;
        for (unsigned p = 0; p < Parts; ++p) {
            if (e.instance != instance[p] || !(given & 1u << p)) continue;
            ++reports[p];
            if (e.size > sizes[p]) sizes[p] = e.size;
            host.report(p, e.data, e.size);
        }
    }
    // True when something is worth a line in the journal.
    template<class Transport, class Host> __attribute__((noinline)) bool step(Transport &link, Host &host, unsigned now)
    {
        if (state == Unasked) {
            // The question first: a SAM that does not know it has no such cover, and is not asked for anything else.
            if (failed >= tries || (failed && now - since < againMs)) return false;
            since = now;
            if (!ask(link, now) || !events(link, 1, 1, 0x0b, 0x0e, 0)) { state = Unasked; ++failed; return true; }
            failed = 0;
            return true;
        }
        // An event can get lost, and one that says the same again changes nothing.
        if (now - asked >= confirmMs) (void)ask(link, now);
        if (state == Here && !wanted) { leave(host); state = Away; return true; }
        if (state == Away && wanted) { state = Settling; since = now; }
        if (state == Settling && !wanted) { state = Away; failed = 0; }
        // Right after it is put on, the cover does not answer yet.
        if (state != Settling || now - since < (failed ? againMs : settleMs)) return false;
        for (unsigned p = 0; p < Parts; ++p) {
            if (given & 1u << p) continue;
            Facts facts{};
            // The touchpad may be missing on a cover that has none; the keyboard may not.
            if (!read(link, p, facts) || !wanted) { why = error ? error : unsigned(Absent); continue; }
            if (!host.add(p, facts)) { why = Unstable; continue; }
            given |= 1u << p;
            if (events(link, 2, 0x21, 1, 0x15, instance[p])) continue;
            why = error;
            host.remove(p);
            given &= ~(1u << p);
        }
        since = now;
        if (!(given & 1u << Keyboard) && ++failed < tries) return true;
        failed = 0;
        ++arrivals;
        state = Here;
        return true;
    }
    // The end of the system, or of the link.
    template<class Host> void leave(Host &host)
    {
        for (unsigned p = 0; p < Parts; ++p) if (given & 1u << p) host.remove(p);
        given = 0;
        failed = 0;
    }
    // A report of the system's to the cover, its first byte the number: the light in the caps lock key.
    template<class Transport> bool tell(Transport &link, unsigned part, bool feature, const uint8_t *report, unsigned size)
    {
        unsigned got = 0;
        if (part >= Parts || !(given & 1u << part)) return false;
        error = link.ask({0x15, 2, instance[part], uint8_t(feature ? 3 : 1)}, report, size, nullptr, 0, got);
        return !error;
    }

private:
    void said(bool there, unsigned now)
    {
        if (there != wanted) since = now;
        wanted = there;
    }
    template<class Transport> bool ask(Transport &link, unsigned now)
    {
        uint8_t there = 0;
        unsigned got = 0;
        asked = now;
        error = link.ask({0x0e, 1, 0, 0x2c}, nullptr, 0, &there, 1, got);
        if (error || got != 1) return false;
        said(there != 0, now);
        if (state == Unasked) state = Away;
        return true;
    }
    // Asks REGISTRY of TARGET for the events of one instance of a category. The answer is a byte, 0 if it is done.
    template<class Transport> bool events(Transport &link, uint8_t target, uint8_t registry, uint8_t enable, uint8_t category, uint8_t which)
    {
        const uint8_t order[5] = {category, 0, category, 0, which};
        uint8_t refused = 1;
        unsigned got = 0;
        error = link.ask({registry, target, 0, enable}, order, sizeof(order), &refused, 1, got);
        if (!error && (got != 1 || refused)) error = Rejected;
        return !error;
    }
    // One of the three descriptors, in slices as Windows and Linux ask for them. SIZE has to come out exactly.
    template<class Transport> bool fetch(Transport &link, unsigned part, Entry entry, uint8_t *out, unsigned size)
    {
        constexpr unsigned slice = 0x76, head = 10;
        uint8_t answer[head + slice];
        for (unsigned at = 0, i = 0; at < size; ++i) {
            uint8_t order[head] = {entry, uint8_t(at), uint8_t(at >> 8), 0, 0, slice};
            unsigned got = 0;
            error = link.ask({0x15, 2, instance[part], 4}, order, sizeof(order), answer, sizeof(answer), got);
            if (error) return false;
            const unsigned length = got < head ? 0 : le32(answer + 5);
            if (!length || length > got - head || answer[0] != entry || le32(answer + 1) != at || i >= most / 8) { error = BadSize; return false; }
            for (unsigned k = 0; k < length && at < size; ++k) out[at++] = answer[head + k];
            if (answer[9] && at < size) { error = BadSize; return false; }
        }
        return true;
    }
    template<class Transport> __attribute__((noinline)) bool read(Transport &link, unsigned part, Facts &facts)
    {
        uint8_t hid[9] = {}, attributes[32] = {};
        if (!fetch(link, part, Hid, hid, sizeof(hid)) || !fetch(link, part, Attributes, attributes, sizeof(attributes))) return false;
        const unsigned bytes = le16(hid + 7);
        if (hid[0] != 9 || hid[1] != 0x21 || hid[5] != 1 || hid[6] != 0x22 || bytes < 8 || bytes > most || le32(attributes) != 32) { error = BadInfo; return false; }
        if (!fetch(link, part, Report, descriptor, bytes)) return false;
        facts = {le16(attributes + 4), le16(attributes + 6), le16(attributes + 8), hid[4], bytes, descriptor};
        return true;
    }
};

} // namespace sam

// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-1.1.7. Which of the power chips' supplies are on, and in which mode: read once, when root asks. Nothing is switched, and nothing here could: PmicRead.h goes
// over the arbiter's observer channels, which take read commands only.
//
// Every block of a power chip says at 0x04 and 0x05 what it is. The supplies among them have at 0x08 their state (bit 7: the voltage is there), at 0x40 what they were
// told for the voltage, at 0x45 the mode and at 0x46 whether they are on (bit 7). Read as a specification, nothing copied: Linux's qcom_spmi-regulator.c, whose chips are
// older. That the X2's have the same places is an assumption; so the bytes are given as they are, and diagnostics/rails.py says what they would mean.
//
// IO: that of PmicRead, and note(word): on the disk before the first read of each power chip, or false.
#pragma once
#include "PmicRead.h"

namespace surface6 {
template<class IO> struct RailLook {
    using Chips = PmicRead<IO, 1>;
    // A switched supply, a linear one, a switch, a booster, a fast switched one, a booster with a way past it, and the two small kinds.
    static constexpr uint8_t kinds[] = {0x03, 0x04, 0x05, 0x1b, 0x1c, 0x1f, 0x21, 0x22};
    static constexpr unsigned most = 224, letters = 8, line = 46, room = most * line + 128;
    enum Why : unsigned { Fine, Chip = Chips::Absent + 1, NoNote, Full };
    struct Rail { uint16_t page; uint8_t kind, form, state[4], set[8]; } rails[most];
    unsigned count, pages, refused, silent, why, took;

    // The pages that other drivers read while the machine runs: two at once on one channel would get each other's answers. The buttons' (Buttons.h) and the record of
    // resets (PowerLog.h).
    static constexpr bool others(unsigned page) { return page == 0x013 || page == 0x18d || page == 0x2b8c || (page >= 0x70 && page < 0x80) || page == 0x191; }
    static constexpr bool supply(unsigned kind) { for (const uint8_t k : kinds) if (k == kind) return true; return false; }

    unsigned run(IO &io)
    {
        count = pages = refused = silent = 0;
        Chips chips(io);
        why = chips.survey();
        if (why) return why;
        unsigned last = ~0u;
        chips.each([&](unsigned page, unsigned channel) {
            if (why || others(page)) return;
            if (page / 256 != last) {
                last = page / 256;
                char word[letters + 1] = "chip 00";
                word[5] = char('0' + last / 32);        // the bus
                word[6] = digit(last % 32);
                if (!io.note(word)) { why = NoNote; return; }
            }
            uint32_t w[2];
            ++pages;
            if (const unsigned no = chips.readChannel(channel, 0, w)) { ++(no == Chips::Busy ? silent : refused); if (silent > 8) why = Chips::Busy; return; }
            const uint8_t kind = uint8_t(w[1]), form = uint8_t(w[1] >> 8);
            if (!supply(kind)) return;
            if (count == most) { why = Full; return; }
            Rail &r = rails[count];
            r = {uint16_t(page), kind, form, {}, {}};
            uint32_t state[2], set[2];
            if (chips.readChannel(channel, 8, state) || chips.readChannel(channel, 0x40, set)) { ++refused; return; }
            for (unsigned i = 0; i < 4; ++i) { r.state[i] = uint8_t(state[0] >> 8 * i); r.set[i] = uint8_t(set[0] >> 8 * i); r.set[i + 4] = uint8_t(set[1] >> 8 * i); }
            ++count;
        });
        if (!why && !io.note("fine")) why = NoNote;
        return why;
    }
    // A line for each: bus, chip and block; kind and form; the four bytes from 0x08 on; the eight from 0x40 on.
    template<class Print> unsigned say(Print print, char *to, unsigned size) const
    {
        unsigned n = unsigned(print(to, size, "v=1 why=%u supplies=%u pages=%u refused=%u silent=%u us=%u\n", why, count, pages, refused, silent, took));
        for (unsigned i = 0; i < count && n + line < size; ++i) {
            const Rail &r = rails[i];
            n += unsigned(print(to + n, size - n, "%u %02x%02x %02x%02x %02x%02x%02x%02x %02x%02x%02x%02x%02x%02x%02x%02x\n", r.page / Chips::bus, r.page % Chips::bus >> 8, r.page & 0xff, r.kind, r.form,
                                r.state[0], r.state[1], r.state[2], r.state[3], r.set[0], r.set[1], r.set[2], r.set[3], r.set[4], r.set[5], r.set[6], r.set[7]));
        }
        return n;
    }
private:
    static constexpr char digit(unsigned v) { return char(v < 10 ? '0' + v : 'a' + v - 10); }
};
} // namespace surface6

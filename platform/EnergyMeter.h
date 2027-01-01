// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-1.1.1. What the chip itself counts of its energy: one counter of 32 bits for each part, in parts of a joule, which begins again when it is full. From two
// looks and the time between them come milliwatts, also on the charger, where the battery says nothing.
//
// Read as a specification only, no line is taken over: Qualcomm's driver for Linux as it was posted for this chip (glymur), "powercap: qcom: Add SPEL powercap driver", version 3
// of 2026-07-02, and its "power-limits@ef3b000" for glymur.dtsi. Nothing of it was measured on a Surface when this was written: neither whether these places may be read, nor
// whether the counters run, nor whether the unit is right. "sys" is meant to be the whole machine; on a Surface the charger hangs on the SAM, so it may stay at 0. Then "soc" and
// "dram" are the chip and its memory, without the screen, the radio and what is lost on the way, and nobody may call that the whole machine.
//
// READ ONLY. Between the two blocks here lies a third one, at 0x0ef3d000, which holds the limits for the power: it has no name in this code and is never read or written. IO has no
// way to write at all, and its windows are open for reading only; tests/platform/test_energy.py sees to it that it stays so.
//
// Root turns it on the first time, with a word on the disk before each single read. When all of them have gone through, a mark stays there, and from then on everybody may turn it
// on, the control center for one: nobody is asked for a password, and still nothing is read before somebody wants it. Before those reads the mark is taken away and it is put back
// behind them. So a machine that ends by them does it once, and not each time that somebody looks. The mark is for these places: others have another number (MARK), and then root
// has to go first again.
//
// IO: open(block) and close(), get(block, at), us() the system's clock in microseconds, note(text) which has the word on the disk before it returns true, recall(word) the last one.
#pragma once
#include <stdint.h>

namespace surface6 {
// Zero is right for all of it: off.
struct EnergyMeter {
    enum Block : unsigned { Config, Nodes, Blocks };
    enum Why : unsigned { Fine, NoWindow, NotSaid, NoUnit };
    enum Answer : unsigned { Done, NotAllowed, Failed };
    static constexpr const char *mark = "fine 1";
    static constexpr unsigned letters = 8;              // of a word on the disk, with blanks behind it
    struct Domain { const char *name; uint32_t at; };
    static constexpr uint64_t places[Blocks] = {0x0ef3b000, 0x0ef3e000};
    static constexpr unsigned bytes = 0x1000, count = 16, words = 3, room = 760;
    // The chip first, for it is the one that is most likely there.
    static constexpr Domain domains[count] = {{"soc", 0x00}, {"sys", 0x40}, {"dram", 0x1c}, {"cl0", 0x5c}, {"cl1", 0x60}, {"cl2", 0x64}, {"gpu", 0x08}, {"nsp", 0x0c}, {"mmcx", 0x10},
                                              {"infra", 0x18}, {"wlan", 0x4c}, {"mdm", 0x48}, {"dgpu", 0x44}, {"usb1", 0x50}, {"usb2", 0x54}, {"usb3", 0x58}};
    // Units of power and time, unit of energy, what the limits can do.
    static constexpr uint32_t config[words] = {0x00, 0x04, 0x20};
    // At most one look a second. Over a longer pause a counter may have gone round more than once: then the look is a first one again.
    static constexpr uint64_t least = 1000000, longest = 60000000;
    // More than this machine can ever take: the counter has begun anew, after a sleep for one.
    static constexpr uint32_t most = 500000;

    bool on, known;                     // KNOWN: there are figures, from two looks
    unsigned why, unit;                 // UNIT n: the counters go in steps of 1 J / 2^n
    uint32_t head[words], last[count], milliwatts[count];
    uint32_t moved, odd;                // one bit for each part: has it moved since it was turned on; was its last figure none
    uint64_t at, took;                  // the last look, and the time from the one before, microseconds

    template<class IO> Answer turn(IO &io, bool wish, bool root)
    {
        if (!wish) {
            if (!root) return NotAllowed;
            io.close();
            *this = {};
            return Done;
        }
        if (on) return Done;
        if (!root && !tried(io)) return NotAllowed;
        *this = {};
        why = !root && !io.note("again") ? unsigned(NotSaid) : first(io, root);
        on = !why;
        if (!on) io.close();
        // Where the disk does not take it the last step stays there, and only root may go on.
        if (why != NotSaid) (void)io.note(on ? mark : "none");
        return on ? Done : Failed;
    }
    // Whoever asks. What was found less than a second ago is the answer once more, and then nothing is read.
    template<class IO> void look(IO &io)
    {
        if (!on) return;
        const uint64_t now = io.us();
        if (now < at + least) return;
        const uint64_t passed = now - at;
        known = passed <= longest;
        odd = 0;
        for (unsigned i = 0; i < count; ++i) {
            const uint32_t n = io.get(Nodes, domains[i].at), steps = n - last[i];       // right also when it has begun again
            last[i] = n;
            if (!known) continue;
            if (steps) moved |= 1u << i;
            const uint64_t mw = (uint64_t(steps) * 1000000000u >> unit) / passed;       // below 2^64: 2^32 * 10^9
            if (mw > most) odd |= 1u << i;
            milliwatts[i] = mw > most ? 0 : uint32_t(mw);
        }
        at = now;
        took = known ? passed : 0;
    }
    // One line of NAME=VALUE. A part that has never moved is named behind "still" and one without a figure behind "odd"; neither has milliwatts. RAW: the counters themselves, in the
    // order of DOMAINS, at the time AT: with two such lines anybody can reckon over a time of his own.
    int print(char *text, unsigned size) const
    {
        Line l{text, size, 0};
        l.add("v=1 on=%u why=%u", unsigned(on), why);
        if (!on && !head[0] && !head[1] && !head[2]) return int(l.used);
        l.add(" unit=%u config=%x,%x,%x", unit, head[0], head[1], head[2]);
        if (!on) return int(l.used);
        l.add(" ms=%u", unsigned(took / 1000));
        for (unsigned i = 0; known && i < count; ++i) if (moved & ~odd & 1u << i) l.add(" %s=%u", domains[i].name, milliwatts[i]);
        if (known) { names(l, " still=", ~moved); names(l, " odd=", odd); }
        l.add(" at=%llu raw=", static_cast<unsigned long long>(at));
        for (unsigned i = 0; i < count; ++i) l.add(i ? ",%u" : "%u", last[i]);
        return int(l.used);
    }
private:
    struct Line {
        char *text;
        unsigned size, used;
        template<class... A> void add(const char *form, A... a)
        {
            if (used + 1 >= size) return;
            const int n = snprintf(text + used, size - used, form, a...);
            if (n > 0) used = used + unsigned(n) < size ? used + unsigned(n) : size - 1;
        }
    };
    static void names(Line &l, const char *title, uint32_t which)
    {
        bool any = false;
        for (unsigned i = 0; i < count; ++i) if (which & 1u << i) { l.add("%s%s", any ? "," : title, domains[i].name); any = true; }
    }
    template<class IO> static bool tried(IO &io)
    {
        char word[letters + 1]{};
        if (!io.recall(word)) return false;
        unsigned n = 0;
        for (; mark[n]; ++n) if (word[n] != mark[n]) return false;
        return n == letters || word[n] == ' ' || !word[n];
    }
    // STEPS: the address of each read is on the disk before it.
    template<class IO> static bool step(IO &io, bool steps, uint64_t address)
    {
        if (!steps) return true;
        char word[16];
        snprintf(word, sizeof(word), "%llx", static_cast<unsigned long long>(address));
        return io.note(word);
    }
    template<class IO> unsigned first(IO &io, bool steps)
    {
        if (!io.open(Config)) return NoWindow;
        for (unsigned i = 0; i < words; ++i) {
            if (!step(io, steps, places[Config] + config[i])) return NotSaid;
            head[i] = io.get(Config, config[i]);
        }
        unit = head[1] >> 16 & 15;
        // A block that nobody has filled, or that the firmware keeps for itself: then the counters are left alone.
        if ((!head[0] && !head[1]) || head[1] == ~0u) return NoUnit;
        if (!io.open(Nodes)) return NoWindow;
        for (unsigned i = 0; i < count; ++i) {
            if (!step(io, steps, places[Nodes] + domains[i].at)) return NotSaid;
            last[i] = io.get(Nodes, domains[i].at);
        }
        at = io.us();
        return Fine;
    }
};
} // namespace surface6

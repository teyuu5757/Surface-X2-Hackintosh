// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// For how much of the time the links to the internal disk and to the Wi-Fi card rest (PCI Express ports 5 and 4), by looking some thousand times at the state that the port is in. Nothing is
// written to a register, and nothing is mapped or read until root asks (LinkSwitch.h).
//
// Read as specifications, no line taken over, all of Linux's main line: pcie-qcom.c at 82b2a2eebcde, qcom_pcie_get_ltssm(): bits 5:0 of 0x1b0 in the port's wrapper are the state now.
// pcie-designware.h at 650b0119998a, enum dw_pcie_ltssm: what the numbers mean. pci_regs.h: the L1 PM substates. gcc-glymur.c at 2944e385122f: the clocks and who has asked for them.
// Every page here is one that our drivers of the two reach today (NvmeDisk.h, Radio.h), and so is each place in it but for the upper part of the configuration spaces, where the substates
// are. The wrappers are the pages of glymur.dtsi (pcie@1b40000, pcie@1bf0000); the DSDT names 0x01bf01b0 itself. The pages with the counters of the substates, 3 x 4096 bytes further on, are not in the DSDT and have not been read by anybody here: they are left alone.
//
// The state is read in the port, on this side of the link: no packet goes over it, so looking does not wake it. What does is a read from the configuration space of the device behind it. That is
// done once, before the looks begin, and then there is a second's rest. The looks are 1 to 9 ms apart by a row of numbers without a rhythm, so that they do not fall in step with something.
#pragma once
#include <stdint.h>

namespace surface6 {
struct LinkSleep {
    enum Page : unsigned { Clocks, Bus, Votes, Wrapper, Port, Device, Pages };
    enum Why : unsigned { Fine, NotAsked, NoMapping, NotSaid, Trail, ClocksOff, OtherRoute, NoPort, NoLink, Stopped };
    static constexpr unsigned bytes = 4096, letters = 8, looks = 4000, states = 64, room = 1400, state = 0x1b0;
    // at: in PAGE, whose bit 31 says that it stands still; vote: of the word at 0x30 of the votes, for one that switches itself off while nobody needs it (bit 1). 0: it does not.
    struct Clock { Page page; unsigned at, vote; };
    struct Place { const char *name; uint64_t at[Pages]; unsigned clocks; Clock clock[5]; };
    static constexpr unsigned ports = 2;
    static constexpr Place places[ports] = {
        {"disk", {0x001c3000, 0x001ba000, 0x00162000, 0x01b40000, 0x7a0000000, 0x7a0100000}, 5, {{Clocks, 0x01c, 0}, {Clocks, 0x024, 2}, {Clocks, 0x038, 3}, {Clocks, 0x04c, 0}, {Bus, 0x4f8, 4}}},
        {"radio", {0x00188000, 0x001ba000, 0x00162000, 0x01bf0000, 0x780000000, 0x780100000}, 4, {{Clocks, 0x020, 14}, {Clocks, 0x030, 15}, {Clocks, 0x040, 0}, {Bus, 0x4fc, 16}}}};
    struct End { uint32_t link, can, one, two; bool has; };         // link status and control, and the substates: what there is, control 1 and 2

    unsigned port = 0, why = NotAsked, taken = 0, count[states]{};
    uint64_t took = 0;
    uint32_t seen = 0;              // what did not fit, where WHY says so
    End end[2]{};
    bool opened[Pages]{};

    // IO: open(page, address) for reading only, get(page, offset), note(word), recall(word), rest(ms), us(), leave(): whoever asked has gone. Returns WHY.
    template<class IO> unsigned run(IO &io, unsigned which)
    {
        *this = {};
        port = which;
        const unsigned rc = work(io);
        if (rc != NotSaid && rc != Trail && rc != NoMapping) (void)io.note(mark);     // it went through, whatever was found
        return why = rc;
    }
    static constexpr const char *mark = "fine";
    template<class IO> unsigned work(IO &io)
    {
        const Place &p = places[port];
        // A word that is not MARK: the last reading did not come to its end. Nobody tries the same again by himself: root has to remove the file.
        char word[letters + 1]{};
        if (io.recall(word) && !is(word, mark)) return Trail;
        static constexpr Page asked[] = {Clocks, Bus, Votes}, ends[] = {Port, Device};
        static constexpr unsigned bases[] = {0x350, 0x380};
        for (const Page page : asked) if (const unsigned rc = first(io, page)) return rc;
        if (!runs(io)) return ClocksOff;
        if (const unsigned rc = first(io, Wrapper)) return rc;
        // That the port is where the drivers have it, and that it may have a link at all.
        for (const unsigned at : bases) {
            const uint64_t base = io.get(Wrapper, at) | uint64_t(io.get(Wrapper, at + 4)) << 32;
            if (base != p.at[Port]) { seen = uint32_t(base); return OtherRoute; }
        }
        if (!((seen = io.get(Wrapper, state)) >> 8 & 1)) return NoPort;
        for (const Page page : ends) {
            if (!runs(io)) return ClocksOff;
            if (const unsigned rc = first(io, page)) return rc;
            End &e = end[page - Port];
            const uint32_t id = io.get(page, 0);
            if (id == ~0u || !id) { if (page == Port) return NoPort; break; }
            e.link = express(io, page);
            // Who asks the device while the link is down may wait for ever. As both drivers have it: the link is up and not in training, and the bus behind the port is number 1.
            if (page == Port) {
                const uint32_t buses = io.get(Port, 0x18), status = e.link >> 16;
                if ((id & 0xffff) != 0x17cb || (buses & 0xffff) != 0x100 || !(buses >> 16 & 255)) { seen = buses; return OtherRoute; }
                if ((status & 0x2800) != 0x2000 || !(status & 0x3f0) || !(status & 15)) { seen = e.link; return NoLink; }
            }
            // Our drivers have the upper part of the same page mapped, but do not read it in the device: another word.
            if (!say(io, page, 'x')) return NotSaid;
            substates(io, page, e);
        }
        io.rest(1000);
        const uint64_t begin = io.us();
        uint32_t row = 0x2f6e2b1;
        for (; taken < looks; ++taken) {
            row ^= row << 13; row ^= row >> 17; row ^= row << 5;
            io.rest(1 + row % 9);
            if (io.leave()) { took = io.us() - begin; return Stopped; }
            if (!runs(io)) { took = io.us() - begin; return ClocksOff; }
            ++count[io.get(Wrapper, state) & (states - 1)];
        }
        took = io.us() - begin;
        return Fine;
    }
    // One line; the states by their numbers, so that nobody has to believe our names for them.
    template<class Print> int say(Print print, char *text, unsigned size) const
    {
        static constexpr const char *reasons[] = {"fine", "not-asked", "no-mapping", "not-written-down", "last-reading-did-not-end", "clocks-off", "other-route", "no-port", "no-link", "stopped"};
        int n = print(text, size, "v=1 port=%s why=%s seen=%x looks=%u ms=%u", places[port].name, reasons[why], seen, taken, unsigned(took / 1000));
        for (unsigned i = 0; i < 2; ++i) {
            const End &e = end[i];
            n += print(text + n, size - n, " %s=%x,%u,%x,%x,%x", i ? "far" : "near", e.link, unsigned(e.has), e.can, e.one, e.two);
        }
        n += print(text + n, size - n, " states=");
        bool any = false;
        for (unsigned i = 0; i < states; ++i) if (count[i]) { n += print(text + n, size - n, "%s%x:%u", any ? "," : "", i, count[i]); any = true; }
        return n;
    }
private:
    static bool is(const char *a, const char *b) { while (*b) if (*a++ != *b++) return false; return !*a || *a == ' '; }
    template<class IO> bool say(IO &io, Page page, char more)
    {
        char word[letters + 1]{};
        unsigned n = 0;
        for (const char *c = places[port].name; *c; ++c) word[n++] = *c;
        word[n++] = char('0' + page);
        word[n] = more;
        return io.note(word);
    }
    // Maps a page, with the word on the disk before anything in it is read.
    template<class IO> unsigned first(IO &io, Page page)
    {
        if (!say(io, page, 0)) return NotSaid;
        if (!io.open(page, places[port].at[page])) return NoMapping;
        opened[page] = true;
        return Fine;
    }
    // The port's power domain is on and its sequencer has ended, and its clocks run or come by themselves. As both drivers ask before they touch the port.
    template<class IO> bool runs(IO &io)
    {
        const uint32_t power = io.get(Clocks, 4), order = io.get(Clocks, 8), votes = io.get(Votes, 0x30);
        bool good = power != ~0u && power >> 31 && order != ~0u && (order & 0x18000) == 0x10000 && votes != ~0u;
        if (!good) seen = power;
        for (unsigned i = 0; good && i < places[port].clocks; ++i) {
            const Clock &c = places[port].clock[i];
            const uint32_t v = io.get(c.page, c.at);
            good = v != ~0u && (!(v >> 31) || (c.vote && v & 2 && votes >> c.vote & 1));
            if (!good) seen = v;
        }
        return good;
    }
    template<class IO> uint32_t express(IO &io, Page page)
    {
        if (!(io.get(page, 4) >> 20 & 1)) return 0;
        unsigned at = io.get(page, 0x34) & 255;
        for (unsigned n = 0; n < 48 && at >= 0x40 && at <= 0xec && !(at & 3); ++n) {
            const uint32_t h = io.get(page, at);
            if ((h & 255) == 0x10) return io.get(page, at + 0x10);
            at = h >> 8 & 255;
        }
        return 0;
    }
    template<class IO> void substates(IO &io, Page page, End &e)
    {
        for (unsigned at = 0x100, n = 0; n < 96 && at >= 0x100 && at <= bytes - 16 && !(at & 3); ++n) {
            const uint32_t h = io.get(page, at);
            if (!h || h == ~0u) break;
            if ((h & 0xffff) == 0x1e) { e = {e.link, io.get(page, at + 4), io.get(page, at + 8), io.get(page, at + 12), true}; return; }
            at = h >> 20;
        }
    }
};
} // namespace surface6

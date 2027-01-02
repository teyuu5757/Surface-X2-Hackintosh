// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Reads registers of the power management chips, and cannot write one: the arbiter's observer channels take read commands only.
// 27.3-0.1.1 read the record of resets like this (PowerLog.h, where this comes from), the buttons use the same way.
//
// Read as specifications, nothing copied: Linux's drivers/spmi/spmi-pmic-arb.c (arbiter version 8). The addresses are those of
// glymur.dtsi (arbiter@c400000), and the table of a sister machine (DSDT, a published sample, device SPMI) gives Windows the same: 0x0c400000, 9 MiB.
//
// The only writes are the read commands to the observer channels of the application processors (EE 0). Every page of a chip has a channel
// of its own, so two drivers that read different pages do not disturb each other.
#pragma once
#include <stdint.h>

namespace surface6 {
// A page is 256 registers: the chip's number in the upper digit, the block in the two lower ones (0x18d: chip 1, 0x8d00). The chips are on up
// to three buses, whose channels follow each other (pmic_arb_init_apid_v8()): BUS is added for each one behind the first.
// IO: core(at), map(at), channel(at), channel(at,value), pause(us).
template<class IO, unsigned Pages> struct PmicRead {
    static constexpr uint64_t coreAt = 0x0c400000, mapAt = 0x0c403000, channelsAt = 0x0c4c0000;
    static constexpr unsigned coreSize = 0x1000, mapSize = 0x8000, channelsSize = 0x40000;
    static constexpr unsigned most = 8192, pageBytes = 256, bus = 0x2000, buses = 3;
    // VERSION: not the arbiter this was written for. EMPTY: it serves no peripherals.
    enum Why : unsigned { Fine, Version, Empty, Busy, Refused, Absent };
    IO &io;
    uint16_t pages[Pages];
    uint16_t channel[Pages];                // of each page, 0xffff none
    unsigned version = 0, count = 0, status = 0;        // COUNT: of the first bus
    explicit PmicRead(IO &bus) : io(bus) { for (auto &c : channel) c = 0xffff; }

    unsigned index(unsigned page) const
    {
        unsigned n = 0;
        while (n < Pages && pages[n] != page) ++n;
        return n;
    }
    // Which channel serves which page.
    unsigned survey()
    {
        version = io.core(0);
        if (version >> 28 != 8) return Version;
        count = io.core(4) & 0x1fff;
        if (!count || count > most) return Empty;
        each([this](unsigned page, unsigned at) {
            const unsigned n = index(page);
            if (n < Pages && channel[n] == 0xffff) channel[n] = uint16_t(at);
        });
        return Fine;
    }
    // F(page, channel) for every page of every bus.
    template<class F> void each(F f)
    {
        for (unsigned b = 0, first = 0; b < buses; ++b) {
            const unsigned n = io.core(4 + 4 * b) & 0x1fff;
            if (!n || first + n > most) return;
            for (unsigned i = first; i < first + n; ++i) f((io.map(4 * i) & 0x1fff) + b * bus, i);
            first += n;
        }
    }
    // Eight bytes of PAGE from AT on.
    unsigned read(unsigned page, unsigned at, uint32_t (&words)[2])
    {
        const unsigned n = index(page);
        words[0] = words[1] = 0;
        return n >= Pages || channel[n] == 0xffff ? unsigned(Absent) : readChannel(channel[n], at, words);
    }
    unsigned readChannel(unsigned number, unsigned at, uint32_t (&words)[2])
    {
        words[0] = words[1] = 0;
        if (number >= most || at > pageBytes - 8) return Absent;
        const unsigned c = 0x20u * number;
        io.channel(c, 1u << 27 | at << 4 | 7);
        for (unsigned i = 0; i < 1000; ++i) {
            status = io.channel(c + 8);
            if (status & 1) {
                if (status & ~1u) return Refused;
                words[0] = io.channel(c + 0x18);
                words[1] = io.channel(c + 0x1c);
                return Fine;
            }
            io.pause(1);
        }
        return Busy;
    }
};
} // namespace surface6

// SPDX-License-Identifier: MIT
// 27.3-0.1.1. Why the machine was reset the last times, as the power management chip has it. The PMK8850 keeps a record of every
// power-on, power-off and fault in memory of its own, which outlives a reset: a supply that collapsed, a rail that gave too much
// current, heat, a watchdog. Here it is copied to the journal as it is, and diagnostics/power_report.py says what it means.
//
// Read as specifications, nothing copied: Linux's drivers/spmi/spmi-pmic-arb.c (arbiter version 8, whose observer channels can only
// read) and Qualcomm's pmic-pon-log.c (the record: two of the chip's memory pages, 0x74 and 0x75 on the PMK8550). The addresses are
// those of glymur.dtsi (arbiter@c400000), and the Surface's own table (DSDT, device SPMI) gives Windows the same: 0x0c400000, 9 MiB.
//
// The only writes are the read commands to the observer channels of the application processors (EE 0). Nothing is written to the chip.
#pragma once
#include <stdint.h>

namespace surface6 {
// IO: core(at), map(at), channel(at), channel(at,value), pause(us).
template<class IO> struct PowerLog {
    static constexpr uint64_t coreAt = 0x0c400000, mapAt = 0x0c403000, channelsAt = 0x0c4c0000;
    static constexpr unsigned coreSize = 0x1000, mapSize = 0x8000, channelsSize = 0x40000;
    static constexpr unsigned most = 8192, pageBytes = 256, first = 0x70, last = 0x7f;
    // 27.3-0.1.7. The input that had the machine started again after each shutdown, by that record (0x1910): chip 1, block 0x91, which is pin 10
    // where such a chip has its pins (pinctrl-spmi-gpio.c). Its state is read as well, as one more page.
    static constexpr unsigned pin = 0x191, all = last - first + 2;
    // VERSION: not the arbiter this was written for. EMPTY: it serves no peripherals.
    enum Why : unsigned { Fine, Version, Empty, Busy, Refused, Absent };
    IO &io;
    unsigned version = 0, count = 0, status = 0;
    uint16_t channel[all];                  // of each page, the pin last, 0xffff none
    static unsigned index(unsigned page) { return page >= first && page <= last ? page - first : page == pin ? all - 1 : all; }
    explicit PowerLog(IO &bus) : io(bus) { for (auto &c : channel) c = 0xffff; }

    // Which channel serves which page of the chip with the number 0 on the first bus.
    unsigned survey()
    {
        version = io.core(0);
        if (version >> 28 != 8) return Version;
        count = io.core(4) & 0x1fff;
        if (!count || count > most) return Empty;
        for (unsigned i = 0; i < count; ++i) {
            const unsigned served = io.map(4 * i) & 0x1fff;
            const unsigned n = index(served);
            if (n < all && channel[n] == 0xffff) channel[n] = uint16_t(i);
        }
        return Fine;
    }
    // Eight bytes of PAGE from AT on.
    unsigned read(unsigned page, unsigned at, uint32_t (&words)[2])
    {
        words[0] = words[1] = 0;
        const unsigned n = index(page);
        if (n >= all || at > pageBytes - 8 || channel[n] == 0xffff) return Absent;
        const unsigned c = 0x20u * channel[n];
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

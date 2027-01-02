// SPDX-License-Identifier: MIT
// 27.3-0.0.3. ARM's SCMI performance protocol (0x13) over shared memory and
// Qualcomm's CPUCP mailbox, asked by looking and without interrupts. The order of
// a request and the layout are those of Guoguang's X1ECpuFreq.h (eaa3489, MIT);
// the messages and their fields are those of ARM DEN0056 and Linux's scmi/perf.c.
//
// Not his: every address, and the number of domains. glymur.dtsi, which
// mahua.dtsi (this chip) leaves as it is, has the mailbox pdp0_mbox with its
// transmit half at 0x19980000, and both channels in 0x300 bytes at 0x81e08600, the
// one for requests second (cpu_scp_lpri1). mahua.dtsi has two clusters of six.
//
// 27.3-0.0.4. Nor the number of a message: his kMsgDescLevels is 5, and 5 is
// PERFORMANCE_LIMITS_SET. 27.3-0.0.3 took it over, and so set the highest level of
// the first cluster to 0: 354 MHz on the Surface. The levels are asked for with 4.
#pragma once
#include <stdint.h>

namespace surface6 {
struct Scmi {
    static constexpr uint64_t memory = 0x81e08600, mailbox = 0x19980000;
    static constexpr unsigned request = 0x180, area = 0x180;    // the channel's part of the memory
    static constexpr unsigned doorbell = 0x104;                 // of channel 0: 0x100 + 8 * channel + 4
    static constexpr unsigned domains = 2, words = 88, mostLevels = 32;
    static constexpr unsigned protocol = 0x13;
    enum Ask : unsigned { Version = 0, Protocol = 1, Domain = 3, Levels = 4, Level = 8, Limits = 6, Fast = 11,
                          SetLimits = 5, SetLevel = 7 };        // the last two change something
    // Offsets of the channel (DEN0056, shared memory transport).
    enum : unsigned { Status = 4, Flags = 16, Length = 20, Header = 24, Payload = 28 };
    enum Why : unsigned { Fine, Busy, Silent, Broken, Short, Odd, Denied };
    static_assert(Payload + 4 + 4 * words <= area);
    static constexpr uint32_t header(unsigned message, unsigned token)
    {
        return message | protocol << 10 | (token & 0x3ff) << 18;
    }
    struct Answer { unsigned why, status, count, waited, w[words]; };   // COUNT words after the status

    // IO: get(offset), set(offset, value) of the channel; ring(); pause(n), the
    // n-th wait: short ones first, a millisecond later.
    template<class IO> static unsigned ask(IO &io, Ask message, unsigned token, const uint32_t *send, unsigned n, Answer &a)
    {
        a.status = a.count = 0;
        // The platform owns the channel until it is free. Another owner's
        // request is not disturbed: this memory is only written when it is free.
        for (a.waited = 0; !(io.get(Status) & 1); ++a.waited) {
            if (a.waited == 200) return a.why = Busy;
            io.pause(a.waited);
        }
        if (io.get(Status) == ~0u || n > 4) return a.why = Broken;
        io.set(Status, 0);
        io.set(Flags, 0);
        io.set(Length, 4 + 4 * n);
        io.set(Header, header(message, token));
        for (unsigned i = 0; i < n; ++i) io.set(Payload + 4 * i, send[i]);
        io.ring();
        for (a.waited = 0; !(io.get(Status) & 1); ++a.waited) {
            if (a.waited == 200) return a.why = Silent;
            io.pause(a.waited);
        }
        const uint32_t length = io.get(Length);
        if (io.get(Status) & 2) return a.why = Broken;
        if (io.get(Header) != header(message, token)) return a.why = Odd;
        if (length < 8 || length > area - Header) return a.why = Short;
        a.status = io.get(Payload);
        a.count = (length - 8) / 4;
        if (a.count > words) a.count = words;
        for (unsigned i = 0; i < a.count; ++i) a.w[i] = io.get(Payload + 4 + 4 * i);
        return a.why = a.status ? Denied : Fine;
    }
};

// One cluster of the CPU.
// 27.3-0.0.6. A level without a message (PERFORMANCE_DESCRIBE_FASTCHANNEL): it is
// written to a word of the platform's, and a doorbell is rung. The Surface's first
// cluster follows messages. The second answers them and stays where it is
// (27.3-0.0.5); its fast channel is in a second mailbox, 0x01000000 above the first,
// at the same place. The platform names the place, and it has to be the one that
// is written here: no address is taken from an answer.
struct FastChannel {
    static constexpr uint64_t second = 0x1a980000;
    // 27.3-1.1.14. The first cluster's. The firmware of this machine named it once when it was asked (cpufast n=0 w0=5 w1=0 w2=0x19980118 w3=0 w4=4 w5=0x1998011c w6=0 w7=15): four bytes in the page whose
    // word 0x104 rings for the messages (Scmi::mailbox), 0x1000 bytes that this driver has used since 27.3-0.0.4. Nobody had written these two words when this was written.
    static constexpr uint64_t first = Scmi::mailbox;
    static constexpr unsigned level = 0x118, bell = 0x11c;
    unsigned ring = 0;
    // As Linux's scmi_common_fastchannel_init(): attributes (bit 0 a doorbell, bits 1
    // and 2 its width), rate limit, channel (two words), size, doorbell (two),
    // bits to set (two), bits to keep (two).
    bool fits(const Scmi::Answer &a, uint64_t page = second)
    {
        if (a.why || a.count < 11 || (a.w[0] & 7) != 5 || a.w[2] != uint32_t(page + level) || a.w[3] || a.w[4] != 4 ||
            a.w[5] != uint32_t(page + bell) || a.w[6] || a.w[8] || a.w[9] || a.w[10]) return false;
        ring = a.w[7];
        return ring != 0;
    }
};

struct CpuDomain {
    unsigned why = 0, attributes = 0, sustainedKhz = 0, sustained = 0, count = 0, left = 0;
    unsigned highest = 0, lowest = 0;       // the limits that are set
    unsigned level[Scmi::mostLevels]{}, khz[Scmi::mostLevels]{}, index[Scmi::mostLevels]{};
    unsigned cost[Scmi::mostLevels]{};      // what the firmware says that a level costs, in its own measure (PERFORMANCE_DESCRIBE_LEVELS); for the journal only

    bool indexed() const { return attributes >> 25 & 1; }
    bool settable() const { return attributes >> 30 & 1; }
    bool limited() const { return attributes >> 31 & 1; }
    // What the platform calls the level at place I of the table.
    unsigned name(unsigned i) const { return indexed() ? index[i] : level[i]; }
    // The place of a level by that name, COUNT if there is none.
    unsigned place(unsigned named) const
    {
        unsigned i = 0;
        while (i < count && name(i) != named) ++i;
        return i;
    }

    // PERFORMANCE_DOMAIN_ATTRIBUTES: attributes, rate limit, sustained frequency and level, name.
    bool describe(const Scmi::Answer &a)
    {
        why = a.why;
        if (why) return false;
        if (a.count < 4) { why = Scmi::Short; return false; }
        attributes = a.w[0];
        sustainedKhz = a.w[2];
        sustained = a.w[3];
        return true;
    }
    // PERFORMANCE_DESCRIBE_LEVELS: how many are here and how many are left, then
    // for each three words, or five from version 4 on, with a frequency and an
    // index in the last two. True: ask again from COUNT.
    bool add(const Scmi::Answer &a, unsigned version)
    {
        why = a.why;
        if (why) return false;
        const unsigned here = a.count ? a.w[0] & 0xffff : 0, each = version >> 16 >= 4 ? 5 : 3;
        left = a.count ? a.w[0] >> 16 : 0;
        if (!here || a.count < 1 + here * each) { why = Scmi::Short; return false; }
        for (unsigned i = 0; i < here && count < Scmi::mostLevels; ++i, ++count) {
            const unsigned *w = a.w + 1 + i * each;
            level[count] = w[0];
            khz[count] = each == 5 && w[3] ? w[3] : w[0];
            index[count] = each == 5 ? w[4] : count;
            cost[count] = w[1];
        }
        return left && count < Scmi::mostLevels;
    }
    // Rising from a few hundred MHz to a few GHz, and no name twice. Without
    // that nothing is set: the level would not be the one that is meant.
    bool usable() const
    {
        if (why || left || !settable() || count < 4 || khz[0] < 100000 || khz[0] > 1500000 ||
            khz[count - 1] < 2000000 || khz[count - 1] > 6000000) return false;
        for (unsigned i = 1; i < count; ++i) if (khz[i] <= khz[i - 1] || place(name(i)) != i) return false;
        return true;
    }
};

// The clock of the CPU that this runs on, by additions that wait for each other:
// one in each cycle on this core (3432 MHz on the Surface where the table's level
// says as much). No counter of the CPU is set up for it. ROUNDS of 16 took TICKS
// of the timer.
inline unsigned cpuMHz(uint64_t rounds, uint64_t ticks, unsigned timerHz)
{
    return ticks ? unsigned(rounds * 16 * timerHz / ticks / 1000000) : 0;
}
} // namespace surface6

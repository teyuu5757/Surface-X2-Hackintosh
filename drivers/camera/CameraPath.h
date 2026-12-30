// SPDX-License-Identifier: BSD-2-Clause-Patent
// 27.3-0.1.9. From a camera's wires to the memory: the receiver (CSIPHY), the unpacker (CSID "lite" 0) and the writer (VFE "lite" 0), with the
// clocks between them. One picture at a time is asked for: arm() with an address, then done().
//
// The order of the steps and the unpacker's and writer's registers are as in Guoguang's X1ECameraLadder.h and X1ECameraHw.h (eaa3489,
// BSD-2-Clause-Patent), which brought pictures on the Yoga: the X2 has the same parts at the same places ("glymur-camss", omacom/omarchy-pkgs
// #5188). Other than there:
//   - the clock controller is the X2's (camcc-glymur.c), and so are the numbers for its PLL and its switches;
//   - the front camera has three-phase wires (C-PHY, one set of three), which upstream does not have. What the receiver needs for that is known
//     from watching it at work (Linux, x1e80100-cphy-observed.h, of the Surface Pro 11): here by rule, as the three sets get the same;
//   - the rear one has four pairs (D-PHY) at 592.8 MHz.
// Nothing here gives a camera power or light: that is CameraBoard's.
#pragma once
#include "CameraBoard.h"

namespace surfacecam {
template<class Board> struct CameraPath {
    using Base = CameraBoard<Board>;
    static constexpr uint32_t cc = Base::cc, wrapper = 0xb6000, csid = 0xc6000, vfe = 0xc7000, black = 64;
    enum Why : int { Fine = 0, NoVote = -951, NoPll = -952, NoSource = -953, NoSwitch = -954, NoReset = -955, NoPicture = -956 };
    // 32 bits of the unpacker's errors for a stream: lost lines, wrong width or height, overflow.
    static constexpr uint32_t wrong = 0x3e0c6004;
    struct Lane { uint32_t phy, number, timer, timerOn, phyOn; };
    static constexpr Lane lanes[2] = {{0xec000, 4, 0x15124, 0x15250, 0x15254}, {0xe6000, 1, 0x15104, 0x1511c, 0x15120}};
    struct Counts { unsigned begun = 0, ended = 0, written = 0, again = 0; uint32_t errors = 0, receiver = 0, packets = 0, crc = 0, ecc = 0, refused = 0, overflow = 0, image = 0, at = 0; };

    Base &c;
    Board &b;
    Counts counts{};
    int detail = 0;
    bool on = false;
    uint32_t wanted = 0;
    unsigned since = 0;
    Lens lens = Front;
    uint32_t versions[3]{};
    explicit CameraPath(Base &board) : c(board), b(board.b) {}
    uint32_t get(uint32_t at) { return c.get(at); }
    void set(uint32_t at, uint32_t v) { c.set(at, v); }

    struct Feed { uint32_t rcg, source, half; };
    // All at 400 MHz: the PLL's main output (1200) by 3, or its odd one (400).
    static constexpr Feed feeds[5] = {{0x11168, 1, 5}, {0x1378c, 1, 5}, {0x13000, 3, 1}, {0x13140, 3, 1}, {0x137b4, 3, 1}};
    static constexpr uint32_t switches[10] = {0x137cc, 0x137e0, 0x1377c, 0x1313c, 0x13280, 0x1312c, 0x1326c, 0x1327c, 0x137a4, 0x15100};

    // BANDWIDTH: the address of the vote for the way from the cameras to the memory ("MM1"), which the display uses too.
    int open(Lens which, uint32_t bandwidth)
    {
        lens = which;
        const Lane &l = lanes[lens];
        // The receivers' two supplies, 904 and 1200 mV, as they are for others already; and the way to the memory. Never taken back: other parts
        // of the machine need them, and the votes of this processor are one.
        const uint32_t rails[2][3] = {{0x42e00, 0x42e08, 0x42e04}, {0x41800, 0x41808, 0x41804}}, volts[2][3] = {{904, 7, 1}, {1200, 7, 1}};
        const uint32_t way = 1u << 30 | 1u << 29 | 1;
        if (!b.request(rails[0], volts[0], 3) || !b.request(rails[1], volts[1], 3) || !b.request(&bandwidth, &way, 1)) return NoVote;
        for (uint32_t at : List{0x26014u, 0x26028u}) b.set(Board::Gcc, at, b.get(Board::Gcc, at) | 1);
        on = true;
        if (!pll()) return NoPll;
        for (const Feed &f : feeds) if (!c.feeds(f.rcg, f.source, f.half)) { detail = int(f.rcg); return NoSource; }
        if (!c.feeds(l.timer, 3, 1)) { detail = int(l.timer); return NoSource; }
        for (uint32_t at : switches) if (!c.runs(at)) { detail = int(at); return NoSwitch; }
        const uint32_t own[2] = {l.timerOn, l.phyOn};
        for (uint32_t at : own) if (!c.runs(at)) { detail = int(at); return NoSwitch; }
        set(l.phy + 0x1018, 2);
        versions[0] = 0;
        for (unsigned i = 0; i < 4; ++i) versions[0] |= (get(l.phy + 0x10b0 + 4 * (12 + i)) & 255) << 8 * i;
        versions[1] = get(csid);
        versions[2] = get(vfe);
        if (lens == Front) three(l.phy); else pairs(l.phy);
        return reset() ? int(Fine) : int(NoReset);
    }
    // BYTES of a line, LINES: how the picture lies in memory.
    void shape(uint32_t bytes, uint32_t rows)
    {
        set(csid + 0x18, 0);
        set(vfe + 0x40c, rows << 16 | bytes >> 4);
        set(vfe + 0x410, 0);
        set(vfe + 0x414, bytes);
        set(vfe + 0x418, 0);
        set(vfe + 0x408, bytes * rows);
        set(vfe + 0x460, 1);
        set(vfe + 0x464, ~0u);
        set(vfe + 0x43c, 1);            // every picture, and a sign for each
        set(vfe + 0x438, 0);
        set(vfe + 0x434, 1);
        set(vfe + 0x430, 0);
        for (uint32_t at : List{0x24u, 0x28u, 0x218u, 0x21cu}) set(vfe + at, 0);
        set(csid + 0x544, 0);
        const uint32_t kind = 15u << 12 | 0x2bu << 16;      // the bytes as they come, of the kind RAW10, channel 0
        set(csid + 0x500, kind);
        set(csid + 0x510, 0x81f5);
        set(csid + 0x54c, 0);
        set(csid + 0x548, 1);
        set(csid + 0x504, 0);
        set(csid + 0x500, kind | 1u << 31);
        const uint32_t number = lanes[lens].number + 1;
        set(csid + 0x200, lens == Front ? number << 20 | 1u << 24 : 3u | 0x3210u << 4 | number << 20);
        set(csid + 0x204, 1);
        set(csid + 0x504, 1);
    }
    // Counts only from the next picture's beginning. A request that comes while one begins may be lost, and the writer then stays idle, as
    // Guoguang found; so done() makes it again when two pictures have begun and none has come.
    void arm(uint32_t at)
    {
        wanted = at;
        since = counts.begun;
        set(vfe + 0x400, 1);
        set(vfe + 0x404, at);
        set(csid + 0x18, 1u << 4 | 1u << 20);
    }
    // Looks once: true when the picture that was asked for is in memory.
    bool done()
    {
        const uint32_t stream = get(csid + 0xec), written = get(csid + 0x8c), rx = get(csid + 0x9c), top = get(csid + 0x7c);
        if (stream) set(csid + 0xf4, stream);
        if (written) set(csid + 0x94, written);
        if (rx) set(csid + 0xa4, rx);
        if (top) set(csid + 0x84, top);
        if (stream | written | rx | top) set(csid + 0x14, 1);
        counts.begun += stream >> 12 & 1;
        counts.ended += stream >> 9 & 1;
        counts.errors |= stream & wrong;
        counts.receiver |= rx;
        const bool full = written >> 1 & 1;
        counts.written += full;
        if (!full && wanted && counts.begun >= since + 2) { arm(wanted); ++counts.again; }
        if (full) wanted = 0;
        return full;
    }
    void look()
    {
        counts.packets = get(csid + 0x240);
        counts.ecc = get(csid + 0x244);
        counts.crc = get(csid + 0x248);
        counts.refused = get(vfe + 0x264);
        counts.overflow = get(vfe + 0x268);
        counts.image = get(vfe + 0x270);
        counts.at = get(vfe + 0x470);
    }
    // After the camera has been told to stop, and while its clocks still run. Afterwards nothing is written to memory any more.
    void close()
    {
        if (!on) return;
        const Lane &l = lanes[lens];
        set(csid + 0x504, 0);
        set(csid + 0x500, get(csid + 0x500) & ~(1u << 31));
        set(vfe + 0x400, 0);
        b.pause(70000);                 // two pictures long
        for (uint32_t at : List{0x1014u, 0x101cu, 0x1018u}) set(l.phy + at, 0);
        (void)c.runs(l.phyOn, false);
        (void)c.runs(l.timerOn, false);
        for (unsigned i = sizeof(switches) / sizeof(*switches); i-- > 0;) (void)c.runs(switches[i], false);
        (void)c.feeds(l.timer, 0, 1);
        for (const Feed &f : feeds) (void)c.feeds(f.rcg, 0, 1);
        set(cc, get(cc) & ~1u);
        set(cc + 0x18, get(cc + 0x18) & ~7u);
        set(cc + 4, 0);
        set(cc, get(cc) & ~4u);
        on = false;
    }

private:
    bool pll()          // 1200 MHz, its half and its third
    {
        const uint32_t mode = get(cc);
        if ((mode & 1) && get(cc + 4) == 1 && mode >> 31) return true;
        static constexpr uint32_t values[][2] = {{0x10, 0x3e | 0x44 << 16}, {0x14, 0x8000}, {0x20, 0x25c400e7}, {0x24, 0x0a8060e0}, {0x28, 0xf51dea20},
            {0x18, 0x8408}, {0x1c, 2}};
        for (const auto &v : values) set(cc + v[0], v[1]);
        set(cc, get(cc) & ~1u);
        set(cc + 4, 0);
        set(cc, get(cc) | 4);
        b.pause(10);
        set(cc + 4, 1);
        bool locked = false;
        for (unsigned i = 0; i < 200 && !(locked = get(cc) >> 31); ++i) b.pause(10);
        if (!locked) { detail = int(get(cc)); return false; }
        set(cc + 0x18, get(cc + 0x18) | 7);
        set(cc, get(cc) | 1);
        return true;
    }
    bool reset()
    {
        set(csid + 0x80, 1);            // the end of it shows only if it may interrupt
        set(csid + 0x14, 1);
        set(csid + 0xc, 0x11);
        set(csid + 0x10, 3);
        bool ended = false;
        for (unsigned i = 0; i < 500 && !(ended = get(csid + 0x7c) & 1); ++i) b.pause(200);
        set(csid + 0x84, get(csid + 0x7c));
        set(csid + 0x14, 1);
        set(csid + 0xf0, 1u << 23 | 1u << 12 | 1u << 9 | wrong);
        set(csid + 0x94, ~0u);
        for (uint32_t at : List{0x90u, 0xa0u, 0x80u}) set(csid + at, ~0u);
        set(wrapper + 4 * 3, 0x101);    // the third unpacker's output goes to its own writer
        return ended;
    }
    void put(uint32_t phy, const uint16_t (*list)[2], unsigned n) { for (unsigned i = 0; i < n; ++i) set(phy + list[i][0], list[i][1]); }
    // Three-phase wires, 2.406 G symbols a second. Only the first of the three sets has a camera, all are set up.
    void three(uint32_t phy)
    {
        static constexpr uint16_t speed[][2] = {{0x68, 0xf1}, {0x94, 1}, {0x78, 0x20}, {0x88, 0x20}, {0x6c, 0x3d}, {0x8c, 0x30}, {0x70, 0}, {0x74, 3}},
            tune[][2] = {{0x94, 9}, {0xf4, 0}, {0xf8, 0}, {0xfc, 0}, {0xf0, 0xef}},
            rest[][2] = {{0x0c, 0x22}, {0x08, 0}, {0x10, 0}, {0x14, 0}, {0x04, 0}, {0xe4, 0}, {0xe8, 0x7f}, {0xec, 0x7f}, {0x18, 0x3e}, {0x1c, 0x41}, {0x20, 0x41},
                {0x24, 0x7f}, {0x28, 0}, {0x2c, 0}, {0x64, 1}, {0x44, 0xb2}, {0x110, 0x35}, {0xbc, 0xd0}, {0x54, 0}, {0x40, 0}, {0x60, 0xa8}, {0x84, 0}, {0x90, 2}};
        const uint32_t sets[3] = {phy + 0x200, phy + 0x600, phy + 0xa00};
        set(phy + 0x1000, 1);
        b.pause(1);
        set(phy + 0x1000, 0);
        for (uint32_t s : sets) { set(s + 0x5c, 0x10); b.pause(1); set(s + 0x5c, 0); }
        set(phy + 0x1084, 0);
        set(phy + 0x108c, 0);
        b.pause(1);
        for (uint32_t s : sets) set(s + 0xf0, 0);
        set(phy + 0x1014, 2);           // the first set
        set(phy + 0x101c, 0x7a);
        set(phy + 0x1018, 1);
        set(phy + 0x101c, 0x7a);
        for (uint32_t s : sets) put(s, speed, sizeof(speed) / sizeof(*speed));
        b.pause(10000);
        for (unsigned i = 0; i < 3; ++i) { put(sets[i], tune, sizeof(tune) / sizeof(*tune)); b.pause(i == 0 ? 1000 : i == 2 ? 10000 : 1); }
        set(sets[2], 0);
        for (uint32_t s : sets) put(s, rest, sizeof(rest) / sizeof(*rest));
        for (uint32_t at = 0x102c; at <= 0x1054; at += 4) set(phy + at, 0);     // no interrupts
        set(phy + 0x1000, 0x0e);
    }
    // Four pairs and the clock's. 30: 85 ns and 6 bits at 1185.6 M bits, in ticks of 400 MHz, less 6.
    void pairs(uint32_t phy)
    {
        static constexpr uint16_t data[][2] = {{0x30, 0}, {0x00, 0x8e}, {0x38, 0xfe}, {0x2c, 1}, {0x34, 0x0f}, {0x1c, 0x0a}, {0x14, 0x60}, {0x3c, 0xb8}, {0x04, 0x0c},
                {0x20, 0}, {0x08, 30}, {0x10, 0x52}},
            clock[][2] = {{0x30, 0}, {0x28, 4}, {0x00, 0x80}, {0x0c, 0xff}, {0x38, 0x1f}, {0x2c, 1}, {0x34, 0x0f}, {0x1c, 0x0a}, {0x14, 0x60}, {0x3c, 0xb8}, {0x04, 0x0c},
                {0x20, 0}, {0x08, 30}, {0x10, 0x52}},
            wake[][2] = {{0x94, 0}, {0xa0, 0}, {0x90, 0x0f}, {0x98, 8}, {0x94, 7}};
        set(phy + 0x1000, 1);
        b.pause(5000);
        set(phy + 0x1000, 0);
        set(phy + 0x1014, 0xd5);
        set(phy + 0x1018, 1);
        set(phy + 0x101c, 2);
        set(phy + 0x1000, 0);
        set(phy + 0x101c, 0x7a);
        set(phy + 0x1018, 1);
        for (uint32_t s : List{0x000u, 0xe00u, 0x400u, 0x800u, 0xc00u}) {
            put(phy + s, wake, sizeof(wake) / sizeof(*wake));
            b.pause(1);
            if (s == 0xe00) put(phy + s, clock, sizeof(clock) / sizeof(*clock)); else put(phy + s, data, sizeof(data) / sizeof(*data));
        }
        for (uint32_t at = 0x102c; at <= 0x1054; at += 4) set(phy + at, 0);
    }
};
} // namespace surfacecam

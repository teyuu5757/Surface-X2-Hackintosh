// SPDX-License-Identifier: BSD-2-Clause-Patent
// The PHY of a USB-C port as USB4 or Thunderbolt 3, and back as it was. After Guoguang's X1EUsb4Qmp.h (eaa3489, BSD-2-Clause-Patent), which does
// it for the X1E: the common part is the same, but the X2's PHY is a newer one (Qualcomm's v8 on N3), with other blocks and other values.
//
// The values are facts of the hardware: what Qualcomm's Windows driver writes on the Surface Laptop 8, which has this chip's sister, as it was
// written down for Linux (omarchy-pkgs 72b9136, 2400 and 2906). The order is kept, with that later correction: the PHY is let go only when all is
// written. Started a third of the way through, as Windows does it, it never came up when the writing was held up for a millisecond.
//
// BUS: phyRd(offset), phyWr(offset, value), auxWr(which, offset, value), udelay(microseconds).
#pragma once
#include "Usb4Ports.h"

namespace surface_usb4 {

struct Value { uint16_t at; uint8_t value; };

static constexpr Value plls[] = {                       // from 0x3000
    {0x000, 0xcc}, {0x004, 0x01}, {0x00c, 0xff}, {0x010, 0x06}, {0x014, 0x16}, {0x018, 0x36}, {0x01c, 0x02}, {0x020, 0x24}, {0x024, 0x43},
    {0x028, 0x43}, {0x030, 0xab}, {0x034, 0x02}, {0x038, 0x02}, {0x03c, 0x11}, {0x040, 0xff}, {0x048, 0x0f}, {0x04c, 0x03}, {0x050, 0x8c},
    {0x054, 0x1f}, {0x058, 0x96}, {0x05c, 0x1e}, {0x060, 0x9c}, {0x064, 0x01}, {0x06c, 0xff}, {0x070, 0x06}, {0x074, 0x16}, {0x078, 0x36},
    {0x07c, 0x02}, {0x080, 0x1a}, {0x084, 0x41}, {0x088, 0x41}, {0x090, 0x55}, {0x094, 0x75}, {0x098, 0x01}, {0x09c, 0x00}, {0x0a0, 0xff},
    {0x0a8, 0x4d}, {0x0ac, 0x03}, {0x0c0, 0x01}, {0x0cc, 0x76}, {0x0d0, 0x02}, {0x0d8, 0x60}, {0x0e0, 0x10}, {0x0e4, 0x82}, {0x0e8, 0x0a},
    {0x0f4, 0x7f}, {0x0f8, 0x7f}, {0x0fc, 0x0a}, {0x110, 0x1a}, {0x120, 0x04}, {0x124, 0x04}, {0x13c, 0x00}, {0x140, 0x00}, {0x170, 0xf0},
    {0x174, 0xf6}, {0x180, 0x2a}, {0x188, 0x88}, {0x18c, 0x05}, {0x19c, 0x07}, {0x1bc, 0x0f}, {0x2d8, 0x40}, {0x2dc, 0x03}, {0x2e0, 0x60},
    {0x300, 0x20}, {0x308, 0x20}, {0x2f0, 0x25}, {0x2f4, 0x33}, {0x2fc, 0xaf},
};
static constexpr Value coding[] = {                     // from 0x3800
    {0x040, 0x01}, {0x0ac, 0xcf}, {0x0b0, 0x0f}, {0x0e4, 0x03}, {0x0e8, 0xc1}, {0x118, 0x51}, {0x144, 0x51}, {0x29c, 0x55}, {0x2e0, 0x36},
    {0x300, 0x4b}, {0x310, 0x00}, {0x314, 0x28}, {0x340, 0x83}, {0x344, 0xdb}, {0x348, 0x26}, {0x350, 0x18}, {0x35c, 0x83}, {0x364, 0x2a},
    {0x36c, 0x18}, {0x3a0, 0x0f}, {0x3a8, 0xff},
};
// Both lanes are alike, from 0x4000 and 0x5000. The first ones of lane A, then two for both lanes, the others of A, and all of B.
static constexpr Value sending[] = {
    {0x05c, 0x85}, {0x084, 0x0d}, {0x0a8, 0x80}, {0x0ac, 0x8e}, {0x0cc, 0x0c}, {0x0d0, 0x40}, {0x0d8, 0x01}, {0x0ec, 0x20}, {0x0f4, 0x10},
    {0x100, 0x02}, {0x10c, 0x13}, {0x110, 0x09},
};
static constexpr Value usb4Only[] = {{0x5c4, 0x05}, {0x470, 0x09}};
static constexpr Value receiving[] = {
    {0x128, 0x1c}, {0x130, 0x50}, {0x174, 0x1c}, {0x17c, 0x7c}, {0x180, 0x64}, {0x184, 0x04}, {0x188, 0x57}, {0x18c, 0x12}, {0x190, 0x1a},
    {0x194, 0xce}, {0x198, 0xc4}, {0x19c, 0xce}, {0x1a0, 0x60}, {0x1a4, 0x04}, {0x1a8, 0x24}, {0x1ac, 0x5b}, {0x1b0, 0x1b}, {0x1d8, 0x0c},
    {0x250, 0x26}, {0x254, 0x26}, {0x258, 0x26}, {0x25c, 0x26}, {0x278, 0x11}, {0x2a4, 0x32}, {0x2bc, 0x19}, {0x2c4, 0x14}, {0x2f4, 0xff},
    {0x2fc, 0xff}, {0x314, 0x0a}, {0x318, 0x10}, {0x358, 0x55}, {0x3ac, 0xa3}, {0x3b4, 0x0e}, {0x3b8, 0x14}, {0x3bc, 0x00}, {0x3c0, 0x66},
    {0x3d0, 0xff}, {0x3d4, 0xff}, {0x410, 0x04}, {0x414, 0x02}, {0x428, 0x55}, {0x434, 0x02}, {0x44c, 0x51}, {0x454, 0xff}, {0x45c, 0x17},
    {0x460, 0x1f}, {0x468, 0xd0}, {0x46c, 0x08}, {0x48c, 0xc8}, {0x4ac, 0x18}, {0x4b0, 0x28}, {0x4c4, 0x44}, {0x50c, 0x00}, {0x518, 0x2c},
    {0x5a4, 0x58}, {0x5ac, 0x11}, {0x5e8, 0x10}, {0x624, 0x1f}, {0x670, 0x20}, {0x684, 0x02}, {0x898, 0x77},
};
// Thunderbolt 3 differs in these, and has none of USB4ONLY.
static constexpr Value plls3[] = {{0x0cc, 0x46}, {0x140, 0x54}};
static constexpr Value coding3[] = {{0x0b0, 0x1f}};
static constexpr Value receiving3[] = {{0x250, 0x57}, {0x254, 0x27}, {0x258, 0x57}, {0x25c, 0x27}};

// What USB 3 has in the blocks that USB4 writes too, or that its reset empties: kept, and written back.
struct Range { uint16_t from, bytes; };
static constexpr Range common[] = {{0x1000, 0x310}, {0x1400, 0x100}, {0x1600, 0x300}, {0x1900, 0x80}, {0x4000, 0x700}, {0x4800, 0x100}, {0x5000, 0x700}, {0x5800, 0x100}};
static constexpr unsigned commonWords = (0x310 + 0x100 + 0x300 + 0x80 + 2 * 0x800) / 4;

template<class Bus> struct Phy {
    static constexpr unsigned Mode = 0x00, Reset = 0x04, Power = 0x08, Switch = 0x0c, Side = 0x10, Override = 0x1c;        // the common block
    static constexpr unsigned Clamp3 = 0x100, Clamp4 = 0x104, Toggle3 = 0x108, Toggle4 = 0x10c, ToggleDp = 0x110;           // the block that is always on
    static constexpr unsigned Plls = 0x3000, Usb3 = 0x1600, Usb4 = 0x3800, LaneA = 0x4000, LaneB = 0x5000;
    static constexpr unsigned Status = 0x14, Again = 0x1c, PowerDown = 0x40, Start = 0x44;                                  // of a coding block
    static constexpr uint8_t isUsb4 = 1 << 2, tunnelClock = 1 << 3;
    static constexpr unsigned kept[] = {Mode, Reset, Power, Switch, Side, Override, Clamp3, Clamp4, Toggle3, Toggle4, ToggleDp};
    static constexpr unsigned keptCount = sizeof(kept) / sizeof(*kept);

    Bus &b;
    const Port &p;
    uint8_t before[keptCount]{}, shared[commonWords]{};
    bool saved = false;
    uint32_t status = 0, laneA = 0, laneB = 0;          // for the journal
    unsigned rounds = 0;                                // of the calibration
    explicit Phy(Bus &bus, const Port &port) : b(bus), p(port) {}

    // Registers of one byte; some answer with it four times.
    uint8_t get(unsigned at) { return uint8_t(b.phyRd(at)); }
    void set(unsigned at, uint8_t v) { b.phyWr(at, v); }
    void bits(unsigned at, uint8_t mask, uint8_t v) { set(at, uint8_t((get(at) & ~mask) | v)); }
    template<unsigned N> void put(unsigned base, const Value (&t)[N]) { for (const Value &v : t) set(base + v.at, v.value); }
    static bool control(unsigned at) { return at == Usb3 || at == Usb3 + Status || at == Usb3 + PowerDown || at == Usb3 + Start; }

    // False: it does not answer, or it is USB4's already and there is nothing of USB 3 to keep.
    bool keep()
    {
        if (saved) return true;
        const uint32_t mode = b.phyRd(Mode);
        if (mode == UINT32_MAX || mode & (isUsb4 | tunnelClock)) return false;
        for (unsigned i = 0; i < keptCount; ++i) before[i] = get(kept[i]);
        unsigned n = 0;
        for (const Range &r : common) for (unsigned i = 0; i < r.bytes; i += 4) shared[n++] = get(r.from + i);
        return saved = true;
    }
    bool ready()
    {
        for (unsigned i = 0; i < 100; ++i) {
            status = b.phyRd(Usb4 + Status);
            if (status != UINT32_MAX && !(status & 1 << 6)) return true;
            b.udelay(200);
        }
        return false;
    }
    // The caller has set CLAMP4, given the resets a pulse and turned the clocks on. 0, or which part failed.
    int start(bool turned, bool thunderbolt3)
    {
        bits(Power, 1, 1);
        bits(Override, 0x3f, 0x3f);                     // our resets instead of the hardware's
        bits(Toggle3, 1, 0);
        bits(ToggleDp, 1, 0);
        set(Side, turned ? 3 : 2);                      // the router decides itself; as Linux has it all the same
        set(Mode, isUsb4);
        bits(Override, 0x33, 0);                        // USB4's and DisplayPort's parts out of reset, USB 3's stays in it
        bits(Switch, 3, 0);
        bits(Reset, 1, 0);
        bits(Usb4 + PowerDown, 1, 1);

        // The source of a display's clock: the second port has a block of its own for it, before the one that both have.
        if (p.aux2) { b.auxWr(1, 0x1c, 0); b.auxWr(1, 0x24, 0x4e); }
        b.auxWr(0, 0x1c, 0);
        b.auxWr(0, 0x24, 0x4e);

        const uint8_t tunnel = get(Mode) & tunnelClock;
        set(Usb4, 1);
        set(Reset, 1);
        set(Usb3, 1);
        set(Mode, isUsb4 | tunnel);
        set(Reset, 0);
        set(Power, 1);
        set(Override, 0x15);
        set(Toggle4, 0);
        put(Plls, plls);
        if (thunderbolt3) put(Plls, plls3);
        put(Usb4, coding);
        if (thunderbolt3) put(Usb4, coding3);
        put(LaneA, sending);
        if (!thunderbolt3) { put(LaneB, usb4Only); put(LaneA, usb4Only); }
        put(LaneA, receiving);
        if (thunderbolt3) put(LaneA, receiving3);
        put(LaneB, sending);
        put(LaneB, receiving);
        if (thunderbolt3) put(LaneB, receiving3);
        static constexpr unsigned both[] = {LaneA, LaneB};
        for (const unsigned lane : both) {
            set(lane + 0x1a4, receiver);
            if (get(lane + 0x1a4) != receiver) return -2;
        }
        set(Reset, 0);
        set(Usb4, 0);
        set(Usb4 + Start, 3);
        b.udelay(1000);
        if (!ready()) return -3;
        return calibrate();
    }
    // Its receivers measure themselves. When they ask for it, once more, and at most twice.
    int calibrate()
    {
        b.udelay(100);
        if (!(b.phyRd(Usb4 + Again) & 6)) return 0;
        set(LaneA + 0x350, 0x22);
        set(LaneB + 0x350, 0x22);
        int why = -4;
        for (rounds = 1; rounds <= 2 && why == -4; ++rounds) {
            set(Usb4, 1);
            b.udelay(1);
            set(Usb4, 0);
            if (!ready()) { why = -5; break; }
            laneA = b.phyRd(LaneA + 0x728);
            laneB = b.phyRd(LaneB + 0x728);
            if ((laneA & 0x3f) == 0x20 && (laneB & 0x3f) == 0x20) why = 0;
        }
        set(LaneA + 0x350, 0);
        set(LaneB + 0x350, 0);
        return why;
    }
    void stop()
    {
        set(Usb4, 1);
        bits(Usb4 + Start, 3, 0);
        bits(Usb4 + PowerDown, 1, 0);
    }
    uint8_t was(unsigned at) const { for (unsigned i = 0; i < keptCount; ++i) if (kept[i] == at) return before[i]; return 0; }
    // USB 3's registers as they were kept, but for the four that start and stop it. How many were otherwise.
    int rewrite(uint8_t &reset, uint8_t &power, uint8_t &go)
    {
        int written = 0;
        unsigned n = 0;
        for (const Range &r : common) for (unsigned i = 0; i < r.bytes; i += 4, ++n) {
            const unsigned at = r.from + i;
            if (control(at)) { (at == Usb3 ? reset : at == Usb3 + PowerDown ? power : at == Usb3 + Start ? go : status8) = shared[n]; continue; }
            if (get(at) == shared[n]) continue;
            set(at, shared[n]);
            ++written;
        }
        return written;
    }
    // USB 3 on the other pair of lanes, for a plug that is the other way round (UCSI says which). A plug has two of them, USB 3 has one in use, and
    // until 27.3-0.9.44 it was always the same: turned over, a disk came up as USB 2 [measured]. The order is that of Linux's
    // qmp_combo_typec_switch_set: off, the side, on. There the whole PHY is reset and set up from tables. Here only USB 3's part is, and what it had
    // is written back. The caller knows that nothing uses the fast side of the port.
    // 0: it was so already. 1: turned. Below 0: refused, or it did not start; then it is as it was.
    bool is(bool turned) { return (get(Side) & 3) == (turned ? 3 : 2); }
    int turn(bool turned)
    {
        const uint8_t side = turned ? 3 : 2, now = get(Side) & 3;
        lost = 0;
        if (now == side) return 0;
        if (saved || !keep()) return -1;
        const int rc = swing(side);
        if (rc < 0) (void)swing(now);
        saved = false;
        return rc;
    }
    int swing(uint8_t side)
    {
        constexpr uint8_t ours = 3 << 2;                // USB 3's reset, and that it is ours and not the hardware's
        uint8_t reset = 0, power = 0, go = 0;
        set(Usb3, 1);
        bits(Usb3 + Start, 3, 0);
        bits(Usb3 + PowerDown, 1, 0);
        bits(Override, ours, ours);
        set(Side, side);
        b.udelay(10);
        set(Override, was(Override));
        lost += unsigned(rewrite(reset, power, go));
        set(Usb3 + PowerDown, power);
        b.udelay(20);
        set(Usb3, reset);
        set(Usb3 + Start, go);
        for (unsigned i = 0; i < 100; ++i) {
            status = b.phyRd(Usb3 + Status);
            if (status != UINT32_MAX && !(status & 1 << 6)) return (get(Side) & 3) == side ? 1 : -2;
            b.udelay(200);
        }
        return -3;
    }
    unsigned lost = 0;                                  // registers that turn() had to write again
    // After somebody has written over what USB 3 shares with a display (ScreenLink.h): as keep() found it, on the side that it has. As turn().
    int renew()
    {
        if (!saved) return -1;
        lost = 0;
        const int rc = swing(get(Side) & 3);
        saved = false;
        return rc;
    }

    // After another pulse of the resets. How many registers had to be written back, or -1.
    int restore()
    {
        if (!saved) return -1;
        set(Power, was(Power) | 1);
        set(Override, 0x3f);
        set(Reset, 1);
        set(Usb3, 1);
        uint8_t reset = 0, power = 0, go = 0;
        const int written = rewrite(reset, power, go);
        static constexpr unsigned back[] = {Clamp3, Clamp4, Toggle3, Toggle4, ToggleDp, Side, Mode, Switch, Override};
        for (const unsigned at : back) set(at, was(at));
        // The microcontroller takes the USB4 part out of the hardware's hands and leaves it so, which outlasts everything but a restart: USB 3
        // did not come up any more after that on the Laptop 8 (omarchy-pkgs, 2403). So this one is set whatever it was.
        bits(Toggle4, 1, 1);
        set(Usb3 + PowerDown, power);
        b.udelay(20);
        set(Reset, was(Reset));
        set(Usb3, reset);
        set(Usb3 + Start, go);
        set(Power, was(Power));
        saved = false;
        return written;
    }
    uint8_t status8 = 0;                                // USB 3's status, which is only read
};
} // namespace surface_usb4

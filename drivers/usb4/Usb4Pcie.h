// SPDX-License-Identifier: BSD-2-Clause-Patent
// The PCIe that goes through a USB4 or Thunderbolt cable. Each router has a root port of its own in the chip, whose only link is the tunnel: no PHY
// and no pin for the reset, the router stands for both. This starts it once the tunnel's paths are there, looks for a disk behind any bridges, gives it
// an address, and takes everything down again.
//
// Sources, read as specifications: Linux's driver for this chip's root ports (omarchy-pkgs 2895 and 2896, whose order and values are those of
// Windows' driver), gcc-glymur.c, and the description of this very model (0104: the same places). Guoguang's X1EUsb4PcieTunnel.h (eaa3489,
// BSD-2-Clause-Patent) does the same on the X1E and showed that it works with a disk; his way of numbering the buses is kept. Different here:
//   - every clock, vote and switch is elsewhere, and there are fewer of them; the address translation is where the hardware has it, as in Linux
//   - before the training the router has to show a card in the slot
//   - the bridges are not taken for those of one case: any number of them, with any number of ports, down to four levels
//
// Nothing here is the disk's: that is drivers/storage/NvmeDisk.h. One thread. No interrupt.
//
// BUS: gccRd, gccWr, rtrRd, rtrWr, udelay, mark as Usb4Router.h. REACH: open(Slot), close(Slot), get(Slot, at), set(Slot, at, value), now(). An access to
// one of these places without its clocks, or to a device without a link, restarts the machine.
#pragma once
#include "Usb4Ports.h"

namespace surface_usb4 {

enum class Slot : unsigned { Parf, Dbi, Atu, Config, Count };          // the port's wrapper, its own registers, its address translation, the devices'

struct Tunnel {
    uint64_t parf, dbi, atu;
    uint32_t window;                                    // where the processors reach what is behind it; the first MiB is for the devices' registers
    uint32_t auxRoot, aux, config, slave, slaveToo, votes;      // GCC
    uint32_t stream;                                    // the SMMU's number for bus 0, device 0
    uint32_t patience;                                  // of the link for an acknowledgement; the two routers differ
    bool second;                                        // the newer router wants one bit more
};
static constexpr uint32_t windowBytes = 0x10000000, memoryAt = 0x01000000, memoryBytes = 0x100000;     // of it, what the disk gets
static constexpr Tunnel tunnel[ports] = {
    {0x01c28000, 0x400000000, 0x410000000, 0x40000000, 0xc8168, 0xc8018, 0xba4a8, 0xba488, 0xba484, 0x3fu << 21, 0x00000, 0x1f, false},
    {0x01c20000, 0x500000000, 0x510000000, 0x50000000, 0x2e168, 0x2e018, 0xba480, 0xba460, 0xba45c, 0x3fu << 14, 0x10000, 0x04, true},
};
static constexpr struct { unsigned bytes; } slotBytes[unsigned(Slot::Count)] = {{0x3000}, {0x1000}, {0x1000}, {0x1000}};
static constexpr uint64_t slotAt(unsigned i, Slot s)
{
    const Tunnel &t = tunnel[i];
    return s == Slot::Parf ? t.parf : s == Slot::Dbi ? t.dbi : s == Slot::Atu ? t.atu : t.window;
}

template<class Bus, class Reach> struct RootPort {
    static constexpr unsigned levels = 4, buses = 15, mostBridges = 16;
    struct Device { uint8_t bus = 0, device = 0; uint32_t id = 0, link = 0; uint64_t bar = 0; bool found = false; };
    Bus &b;
    Reach &io;
    const unsigned index;
    const Port &p;
    const Tunnel &t;
    const char *step = "off";                           // the one that failed, or "ready"
    uint32_t value = 0;                                 // the register that it was about
    uint32_t id = 0, state = 0;                         // the port's own number; how far the link came
    uint32_t errors = 0;                                // what it did with accesses that nobody answers
    unsigned bridges = 0, others = 0;
    Device disk{};

    RootPort(Bus &bus, Reach &reach, unsigned i) : b(bus), io(reach), index(i), p(port[i]), t(tunnel[i]) {}
    bool linked() { return on && io.get(Slot::Dbi, 0xf48) >> 10 & 1; }
    unsigned stream() const { return t.stream | unsigned(disk.bus) << 8 | unsigned(disk.device) << 3; }

    // The tunnel's paths are set up. On a failure it stays as it is; then stop().
    bool start()
    {
        b.mark("tunnel");
        if (!until([&] { return b.rtrRd(0x8200c); }, 1u << 2, 1u << 2, 500000)) return fail("the router says no tunnel");
        b.mark("clocks of PCIe");
        if (!(b.gccRd(p.tunnelGdscr + 4) & 1u << 16)) return fail("the tunnel has no power");
        b.gccWr(t.auxRoot + 4, 0);                      // the crystal
        b.gccWr(t.auxRoot, b.gccRd(t.auxRoot) | 1);
        if (!until([&] { return b.gccRd(t.auxRoot); }, 1, 0, 1000)) return fail("its auxiliary clock");
        votesWas = b.gccRd(pipeVotes) & t.votes;
        voted = true;
        b.gccWr(pipeVotes, b.gccRd(pipeVotes) | t.votes);
        // The clock towards the memory and the one from the PHY rest while nothing moves; nobody waits for those two in Linux either.
        const uint32_t running[] = {t.aux, t.config, t.slave, t.slaveToo};
        for (const uint32_t c : running) if (!until([&] { return b.gccRd(c); }, 1u << 31, 0, 2000)) return fail("its clocks");
        b.mark("registers of PCIe");
        if (!io.open(Slot::Parf)) return fail("no mapping");
        if (value = io.get(Slot::Parf, 0x1000); value == UINT32_MAX) return fail("its registers");
        on = true;
        reset();
        b.mark("the root port");
        if (!io.open(Slot::Dbi) || !io.open(Slot::Atu) || !io.open(Slot::Config)) return fail("no mapping");
        id = value = io.get(Slot::Dbi, 0);
        if ((id & 0xffff) != 0x17cb || (io.get(Slot::Dbi, 12) >> 16 & 127) != 1) return fail("not a root port");
        if (!configure()) return fail("the root port has no such capability");
        return train();
    }
    // Everything that is behind the port gets its number, and the first disk an address. False: there is none, or the link went.
    bool scan(unsigned patience = 3000000)
    {
        b.mark("devices");
        disk = {};
        count = bridges = others = 0;
        next = 2;
        for (const uint64_t from = io.now();;) {
            // What needs a while after its reset is not there yet, or says "later".
            if (!walk()) return fail("the link went");
            if (disk.found || io.now() - from > patience) break;
            b.udelay(50000);
        }
        return disk.found ? open() : fail("no disk");
    }
    // Neither the processors nor the disk reach the other side any more. The clocks as before.
    void stop()
    {
        if (on) {
            b.mark("PCIe off");
            io.set(Slot::Parf, 0x360, 0);
            io.set(Slot::Parf, 0x364, 0);
            io.set(Slot::Parf, 0x370, 0);
            io.set(Slot::Parf, 0x374, 0);
            io.set(Slot::Parf, 0x368, ~0u);
            io.set(Slot::Parf, 0x36c, ~0u);
            io.set(Slot::Parf, 0x378, ~0u);
            io.set(Slot::Parf, 0x37c, ~0u);
            parf(0, 1u << 26, 1u << 26);
            parf(0x1b0, 1u << 8, 0);
            (void)perst(1);                             // a tunnel that is gone already does not answer
        }
        on = false;
        if (voted) b.gccWr(pipeVotes, (b.gccRd(pipeVotes) & ~t.votes) | votesWas);
        voted = false;
        for (unsigned s = 0; s < unsigned(Slot::Count); ++s) io.close(Slot(s));
        step = "off";
    }
    // The registers of one device: bus, device, function 0. Its first page is in Slot::Config until another is asked for.
    uint32_t read(unsigned bus, unsigned device, unsigned at) { return aim(bus, device) ? io.get(Slot::Config, at) : UINT32_MAX; }
    void write(unsigned bus, unsigned device, unsigned at, uint32_t v) { if (aim(bus, device)) io.set(Slot::Config, at, v); }

private:
    // MOST: how many devices there can be behind it. DEEP: bridges between it and the root port, itself among them.
    struct Bridge { uint8_t bus, device, behind, last, most, deep; int8_t above; } bridge[mostBridges]{};
    unsigned count = 0, next = 2;
    uint32_t votesWas = 0, target = 0;
    uint8_t express = 0;
    bool on = false, voted = false;

    bool fail(const char *what) { step = what; return false; }
    template<class Look> bool until(Look look, uint32_t mask, uint32_t want, unsigned us)
    {
        const unsigned pause = us > 20000 ? 1000 : 20;
        for (unsigned waited = 0;; waited += pause) {
            value = look();
            if (value != UINT32_MAX && (value & mask) == want) return true;
            if (waited >= us) return false;
            b.udelay(pause);
        }
    }
    void parf(unsigned at, uint32_t mask, uint32_t v) { io.set(Slot::Parf, at, (io.get(Slot::Parf, at) & ~mask) | v); }
    void dbi(unsigned at, uint32_t mask, uint32_t v) { io.set(Slot::Dbi, at, (io.get(Slot::Dbi, at) & ~mask) | v); }
    // A request to the router, which passes it on: 1 holds the devices in their reset, 2 lets them go.
    bool perst(uint32_t bit)
    {
        b.rtrWr(0xe008, b.rtrRd(0xe008) | bit);
        return until([&] { return b.rtrRd(0xe008); }, bit, 0, 10000);
    }
    // The router lets go of the port while it is reset. The port comes out of it as a device; it has to be told that it is the root.
    void reset()
    {
        parf(0x1b0, 1u << 8, 0);
        b.rtrWr(0x82000, 1);
        (void)b.rtrRd(0x82000);
        b.gccWr(p.tunnelBcr, b.gccRd(p.tunnelBcr) | 1);
        b.udelay(5000);
        b.gccWr(p.tunnelBcr, b.gccRd(p.tunnelBcr) & ~1u);
        b.udelay(5000);
        parf(0x1000, 15, 4);
        b.rtrWr(0x82000, 0);
        (void)b.rtrRd(0x82000);
        b.udelay(5000);
        if (t.second) b.rtrWr(0xe000, b.rtrRd(0xe000) | 1u << 22);
    }
    bool configure()
    {
        // Where its own registers and those of the translation are, as the processors see them.
        io.set(Slot::Parf, 0x350, uint32_t(t.dbi));
        io.set(Slot::Parf, 0x354, uint32_t(t.dbi >> 32));
        parf(0x1b4, 0xfff, 0xf40);
        io.set(Slot::Parf, 0x634, uint32_t(t.atu));
        io.set(Slot::Parf, 0x638, uint32_t(t.atu >> 32));
        io.set(Slot::Parf, 0x64c, ~0u);
        io.set(Slot::Parf, 0x650, ~0u);
        io.set(Slot::Parf, 0x358, 0);
        io.set(Slot::Parf, 0x35c, 0x200);
        parf(0, 1u << 26, 0);
        parf(0x20, 1u << 5, 0);
        dbi(0x644, 1, 0);
        dbi(0xb90, 1u << 8, 1u << 8);
        dbi(0xb4c, 15u << 8, 4u << 8);
        dbi(0x718, 31u << 14, t.patience << 14);
        dbi(0x71c, 0xffffu << 16, 0x0400u << 16);
        // An access to a device whose cable has just gone ends with ones and not with an error, which would end the machine: between the look at the link and
        // the access there is always a moment. Bit 0 forwards the errors (Linux, pci-layerscape.c, PCIE_ABSERR; pcie-tegra194.c has the same register).
        errors = io.get(Slot::Dbi, 0x8d0);
        dbi(0x8d0, 1, 0);

        express = 0;
        unsigned at = io.get(Slot::Dbi, 0x34) & 255;
        for (unsigned n = 0; n < 48 && at >= 0x40 && !(at & 3) && !express; ++n) {
            const uint32_t h = io.get(Slot::Dbi, at);
            if ((h & 255) == 16) express = uint8_t(at);
            at = h >> 8 & 255;
        }
        if (!express) return false;
        // What it says of itself may be written for a moment: a slot whose card comes and goes, with none of the lamps and buttons; and a bridge.
        dbi(0x8bc, 1, 1);
        dbi(express + 0x14, 0x2005fu, 0x40060u);
        dbi(express, 1u << 24, 1u << 24);
        dbi(8, 0xffffff00u, 0x06040000u);
        dbi(0x8bc, 1, 0);
        // It has no memory of its own.
        io.set(Slot::Dbi, 0xfe4, 1);
        io.set(Slot::Dbi, 0x10, 0);
        io.set(Slot::Dbi, 0x14, 0);
        io.set(Slot::Dbi, 0xfe4, 0);
        io.set(Slot::Dbi, 0x10, 0);
        io.set(Slot::Dbi, 0x14, 0);
        io.set(Slot::Parf, 0x22c, 0);                   // nobody listens to its interrupt
        parf(0x4a0, 1, 0);

        dbi(0x18, 0xffffff, buses << 16 | 1u << 8);
        io.set(Slot::Dbi, 0x20, passes(true));
        io.set(Slot::Dbi, 0x24, 0x0000fff0);
        io.set(Slot::Dbi, 0x28, 0);
        io.set(Slot::Dbi, 0x2c, 0);
        io.set(Slot::Dbi, 4, io.get(Slot::Dbi, 4) & 0xfff8);    // the disk's driver opens it; the bits above end when they are written
        // The disk's registers go through as they are, and all else of the window is nobody's.
        const uint32_t from = t.window + memoryAt;
        region(1, 0, from, from + memoryBytes - 1, from);
        target = 0;
        return until([&] { return io.get(Slot::Atu, 0x204); }, 1u << 31, 1u << 31, 50000);
    }
    void region(unsigned n, uint32_t kind, uint32_t from, uint32_t to, uint32_t out)
    {
        const unsigned at = n * 0x200;
        io.set(Slot::Atu, at + 4, 0);
        io.set(Slot::Atu, at + 8, from);
        io.set(Slot::Atu, at + 0xc, 0);
        io.set(Slot::Atu, at + 0x10, to);
        io.set(Slot::Atu, at + 0x20, 0);
        io.set(Slot::Atu, at + 0x14, out);
        io.set(Slot::Atu, at + 0x18, 0);
        io.set(Slot::Atu, at, kind);
        io.set(Slot::Atu, at + 4, 1u << 31);
    }
    // Which device the window's first MiB shows. Bus 1 is asked directly, the others through the bridges.
    bool aim(unsigned bus, unsigned device)
    {
        if (!linked()) return false;
        const uint32_t want = bus << 24 | device << 19;
        if (want == target) return true;
        target = 0;
        region(0, bus == 1 ? 4 : 5, t.window, t.window + 0xfffff, want);
        if (!until([&] { return io.get(Slot::Atu, 4); }, 1u << 31, 1u << 31, 50000)) return false;
        target = want;
        return true;
    }
    bool train()
    {
        b.mark("training");
        if (!until([&] { return io.get(Slot::Dbi, express + 0x18); }, 1u << 22, 1u << 22, 5000)) return fail("no card in the slot");
        if (!perst(1)) return fail("the reset is not taken");
        b.udelay(1000);
        if (!perst(2)) return fail("the reset is not let go of");
        b.udelay(20000);
        static constexpr uint32_t words[] = {0, 2, 0, 5};
        for (const uint32_t v : words) io.set(Slot::Parf, 0x494, v);
        parf(0x1b0, 1u << 8, 1u << 8);
        const bool up = until([&] { return io.get(Slot::Dbi, 0xf48); }, 1u << 10, 1u << 10, 150000);
        io.set(Slot::Parf, 0x494, 0);
        const bool good = up && until([&] { return io.get(Slot::Parf, 0x1b0); }, 0x3f, 0x11, 150000);
        state = io.get(Slot::Parf, 0x1b0);
        if (!good) return fail("no link");
        step = "ready";
        return true;
    }

    // Where a device describes its link.
    unsigned capability(unsigned bus, unsigned device)
    {
        unsigned at = read(bus, device, 0x34) & 255;
        for (unsigned n = 0; n < 48 && at >= 0x40 && at <= 0xec && !(at & 3); ++n) {
            const uint32_t h = read(bus, device, at);
            if ((h & 255) == 16) return at;
            at = h >> 8 & 255;
        }
        return 0;
    }
    uint32_t passes(bool yes) const
    {
        const uint32_t from = t.window + memoryAt;
        return yes ? ((from + memoryBytes - 1) & 0xfff00000) | from >> 16 : 0x0000fff0;
    }
    // One round over all buses that are known. False: the link is gone.
    bool walk()
    {
        others = 0;
        if (!look(1, 0, -1, 1)) return false;
        for (unsigned i = 0; i < count && !disk.found; ++i)
            for (unsigned d = 0; d < bridge[i].most && !disk.found; ++d) if (!look(bridge[i].behind, d, int(i), bridge[i].deep + 1u)) return false;
        return true;
    }
    // What answers at BUS, DEVICE. A bridge that is new gets the next number.
    bool look(unsigned bus, unsigned device, int above, unsigned deep)
    {
        for (unsigned i = 0; i < count; ++i) if (bridge[i].bus == bus && bridge[i].device == device) return true;
        const uint32_t who = read(bus, device, 0);
        if (who == UINT32_MAX || !who || (who & 0xffff) == 1 || (who & 0xffff) == 0xffff) return linked();
        const uint32_t klass = read(bus, device, 8) >> 8, form = read(bus, device, 12) >> 16 & 127;
        if (form == 1 && klass >> 8 == 0x0604) {
            if (count == mostBridges || next > buses || deep > levels) return true;
            const uint8_t behind = uint8_t(next++);
            // The upper end of a switch has its ports behind it. A port has a cable or a wire behind it, and so one device (PCI Express 7.5.3.2).
            const unsigned at = capability(bus, device);
            const bool upper = at && (read(bus, device, at) >> 20 & 15) == 5;
            bridge[count++] = {uint8_t(bus), uint8_t(device), behind, behind, uint8_t(upper ? 32 : 1), uint8_t(deep), int8_t(above)};
            ++bridges;
            write(bus, device, 0x18, (read(bus, device, 0x18) & 0xff000000) | uint32_t(behind) << 16 | uint32_t(behind) << 8 | bus);
            write(bus, device, 0x20, passes(false));
            write(bus, device, 0x24, 0x0000fff0);
            // All above it have to pass its bus on.
            for (int a = above; a >= 0; a = bridge[a].above) {
                Bridge &up = bridge[a];
                up.last = behind;
                write(up.bus, up.device, 0x18, (read(up.bus, up.device, 0x18) & 0xff000000) | uint32_t(up.last) << 16 | uint32_t(up.behind) << 8 | up.bus);
            }
            return linked();
        }
        if (!form && klass == 0x010802) {
            disk.bus = uint8_t(bus);
            disk.device = uint8_t(device);
            disk.id = who;
            disk.found = true;
            parent = above;
        } else ++others;
        return linked();
    }
    int parent = -1;
    // The disk's address, and all bridges on the way to it let its accesses through, both ways.
    bool open()
    {
        const unsigned bus = disk.bus, device = disk.device;
        write(bus, device, 4, 0);
        write(bus, device, 0x10, ~0u);
        const uint32_t size = read(bus, device, 0x10);
        if ((size & 7) != 4 || !(size & ~15u) || ~(size & ~15u) >= memoryBytes) { value = size; return fail("its address"); }
        const uint32_t to = t.window + memoryAt;
        write(bus, device, 0x10, to);
        write(bus, device, 0x14, 0);
        if ((read(bus, device, 0x10) & ~15u) != to || read(bus, device, 0x14)) return fail("its address is not kept");
        disk.bar = to;
        for (int a = parent; a >= 0; a = bridge[a].above) {
            write(bridge[a].bus, bridge[a].device, 0x20, passes(true));
            write(bridge[a].bus, bridge[a].device, 4, 6);
            if (((read(bridge[a].bus, bridge[a].device, 0x20) ^ passes(true)) & 0xfff0fff0) || (read(bridge[a].bus, bridge[a].device, 4) & 6) != 6) return fail("a bridge");
        }
        if (const unsigned at = capability(bus, device)) disk.link = read(bus, device, at + 16) >> 16;
        // Its page stays in the window from here on.
        return read(bus, device, 0) == disk.id ? true : fail("the disk went");
    }
};
} // namespace surface_usb4

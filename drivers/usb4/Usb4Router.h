// SPDX-License-Identifier: BSD-2-Clause-Patent
// Start and stop of one of the X2's USB4 host routers: power, clocks, pads, resets, the microcontroller's program, the PHY, and the commands
// that the microcontroller takes. From Guoguang's X1EUsb4McuRuntime.h (eaa3489, BSD-2-Clause-Patent), whose routers these are, with
//   - the X2's own places (Usb4Ports.h), one table for each port, since the distances between the registers are not the same in both;
//   - the resets as this chip has them, and one switch more: the tunnel's. Router 1 has registers (0xe030 and on) that restart the whole
//     machine when they are touched without it (measured on a Surface Laptop 8, omarchy-pkgs 72b9136, 2851);
//   - the second port's newer microcontroller: other places in its RAM and a routine of 17 registers before it starts.
// The order after the resets is the one of Qualcomm's Windows driver, as written down for Linux there (2425, 2851), read as a specification.
//
// Nothing here looks whether something is plugged in, or whether macOS uses the port: the caller does, and keeps everybody else away.
//
// BUS: gccRd/gccWr, tcsrRd/tcsrWr, tlmmRd/tlmmWr, rtrRd/rtrWr, phyRd/phyWr (offset[, value]), auxWr(which, offset, value), udelay(us), and
// mark(text): what comes next, to be on the disk before it does. A wrong step here does not fail, it restarts the machine.
#pragma once
#include "Usb4Phy.h"
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-usb4/X1EUsb4Drom.h"
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-usb4/X1EUsb4Identity.h"
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-usb4/X1EUsb4Tlmm.h"

namespace surface_usb4 {

static inline uint32_t word(const uint8_t *p) { return p[0] | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }

// The router's description of itself. Upstream composes the X1E's; this chip's differs in the model's letter and in the product's version.
static inline bool describe(uint32_t serial, unsigned router, x1e_usb4::LocalDrom &out)
{
    if (!x1e_usb4::composePort(serial, uint8_t(router), out)) return false;
    uint8_t *d = out.data;
    if (d[77] != 'A' || d[89] != 0x33 || d[90] != 0x28) return false;
    d[77] = 'B';
    d[89] = 0xeb;
    d[90] = 0x34;
    const uint32_t sum = x1e_usb4::crc32c(d + 13, sizeof(out.data) - 13);
    for (unsigned i = 0; i < 4; ++i) d[9 + i] = uint8_t(sum >> (8 * i));
    x1e_usb4::DromIdentity check{};
    return x1e_usb4::parseDrom(d, sizeof(out.data), check) && check.hasUid;
}

// The program: pieces of (place, number of words, words), to the end of the file. EACH(place, words, count) gets them.
template<class Each> static inline bool pieces(const uint8_t *program, size_t bytes, uint32_t room, Each each)
{
    if (!program || !bytes || bytes % 4) return false;
    uint32_t after = 0;
    for (size_t at = 0; at < bytes;) {
        if (bytes - at < 8) return false;
        const uint32_t to = word(program + at), count = word(program + at + 4);
        at += 8;
        if (!count || count > (bytes - at) / 4 || to % 4 || to < after || to > room || count * 4 > room - to) return false;
        after = to + count * 4;
        if (!each(to, program + at, count)) return false;
        at += size_t(count) * 4;
    }
    return true;
}

template<class Bus> struct Router {
    enum : uint32_t { on = 1, gated = 1u << 1, keepMemory = 1u << 14, off = 1u << 31 };                     // a branch of a clock
    enum : uint32_t { collapse = 1, powered = 1u << 31, whole = 1u << 16 };                                 // a switch, and the word after it
    enum : unsigned { State = 0x18, Host = 0x8018, UidHigh = 0x801c, UidLow = 0x8020, Sideband = 0x1200c }; // of the router
    static constexpr uint32_t up = 1u << 24;
    enum : unsigned { Mailbox = 0xc, Shared = 0x10, Enable = 0x1c };                                        // from the microcontroller's control

    Bus &b;
    const unsigned index;
    const Port &p;
    const Micro &m;
    Phy<Bus> phy;
    const char *step = "off";                           // the one that failed, or "ready"
    int why = 0;                                        // what the step says about it
    uint32_t value = 0;                                 // the register it was about
    uint32_t caps = 0, shared = 0;
    uint32_t found[5]{};                                // what the router said before the start: control, state, shared memory, mailbox, enable
    bool taken = false, routed = false, lanes = false, running = false;
    x1e_usb4::SidebandSnapshot pads{};
    int restored = 0;

    Router(Bus &bus, unsigned which) : b(bus), index(which), p(port[which]), m(*port[which].mcu), phy(bus, port[which]) {}

    void gcc(uint32_t at, uint32_t mask, uint32_t v) { b.gccWr(at, (b.gccRd(at) & ~mask) | (v & mask)); }
    void rtr(uint32_t at, uint32_t mask, uint32_t v) { b.rtrWr(at, (b.rtrRd(at) & ~mask) | (v & mask)); }
    template<class Look> bool wait(Look look, uint32_t mask, uint32_t want, unsigned us, unsigned pause = 10)
    {
        for (unsigned t = 0;; t += pause) {
            value = look();
            if (value != UINT32_MAX && (value & mask) == want) return true;
            if (t >= us) return false;
            b.udelay(pause);
        }
    }
    bool gccWait(uint32_t at, uint32_t mask, uint32_t want, unsigned us) { return wait([&] { return b.gccRd(at); }, mask, want, us); }
    bool clock(uint32_t at) { gcc(at, on, on); return gccWait(at, off, 0, 2000); }
    bool root(uint32_t at, uint32_t setting)
    {
        b.gccWr(at + 4, setting);
        gcc(at, 1, 1);
        return gccWait(at, 1, 0, 1000);
    }
    void pulse(uint32_t one, uint32_t two, bool level) { gcc(one, 1, level); gcc(two, 1, level); }
    // The receivers' clocks: from the crystal (2) while the PHY is reset, from the PHY (0) else. Never changed while they run.
    bool receivers(uint32_t source)
    {
        gcc(p.rx0, on, 0);
        gcc(p.rx1, on, 0);
        gcc(p.rx0Mux, 3, source);
        gcc(p.rx1Mux, 3, source);
        const bool good = (b.gccRd(p.rx0Mux) & 3) == source && (b.gccRd(p.rx1Mux) & 3) == source;
        gcc(p.rx0, on, on);
        gcc(p.rx1, on, on);
        return good;
    }
    int fail(const char *at, int code) { step = at; why = code; return code; }

    // Touching a router that has no clock hangs the bus, and the machine restarts (measured on Guoguang's Yoga). GCC always answers.
    bool reachable()
    {
        if (!(b.gccRd(p.gdscr) & powered) || b.gccRd(p.bcr) & 1) return false;
        const uint32_t needed[] = {p.cfgAhb, p.aggre, p.master, p.sys};
        for (const uint32_t c : needed) if (!(b.gccRd(c) & on) || b.gccRd(c) & off) return false;
        return true;
    }

    // SUM(bytes, count, out[32]): SHA-256. SERIAL: the chip's own number, from the shared memory; it makes the router's identity. TURNED: how the
    // plug sits. On a failure everything stays as it is, so that it can be looked at; then stop().
    template<class Sum> int start(const uint8_t *program, size_t bytes, Sum sum, uint32_t serial, bool turned = false, bool thunderbolt3 = false)
    {
        if (taken) return fail("already started", -1);
        why = 0;
        b.mark("program");
        uint8_t digest[32]{};
        if (!program || bytes != p.firmwareBytes) return fail("program: length", -1);
        sum(program, bytes, digest);
        for (unsigned i = 0; i < 32; ++i) if (digest[i] != p.firmwareSum[i]) return fail("program: checksum", -1);
        if (!pieces(program, bytes, m.ramBytes, [](uint32_t, const uint8_t *, uint32_t) { return true; })) return fail("program: pieces", -1);
        x1e_usb4::LocalDrom drom{};
        if (!describe(serial, index, drom)) return fail("identity", -1);

        // USB 3 and its PHY have power already, from the firmware. Without it the PHY must not be touched.
        const uint32_t theirs[] = {p.usb30Gdscr, p.phyGdscr};
        for (const uint32_t at : theirs) if (value = b.gccRd(at); value == UINT32_MAX || !(value & powered)) return fail("the PHY has no power", -1);
        for (unsigned i = 0; i < branches; ++i) was[i] = b.gccRd(branch(i));
        pipeWas = b.gccRd(pipeVotes) & p.pciePipeVote;
        taken = true;
        b.mark("power and clocks");
        if (int rc = power()) return rc;
        b.mark("first look at the router");
        if (int rc = idle()) return rc;

        b.mark("first look at the PHY");

        // Its own clocks, then what USB 3 has in it, and the pads.
        if (p.clkref) b.tcsrWr(p.clkref, b.tcsrRd(p.clkref) | 1);
        if (!phyClocks()) return fail("PHY clocks", -1);
        if (!phy.keep()) return fail("the PHY is in use for USB4", -1);
        x1e_usb4::saveSidebandPins(b, index, pads);
        if (!pads.valid) return fail("pads", -1);

        using Pad = x1e_usb4::SbPinStep;
        static constexpr Pad first3[] = {Pad::RxPrepare, Pad::TxbPrepare, Pad::TxaPrepare}, then3[] = {Pad::RxActive, Pad::TxbActive, Pad::TxaActive};
        b.mark("reset");
        for (const Pad pad : first3) x1e_usb4::applySidebandPin(b, index, pad);
        if (!receivers(2)) return fail("receivers' clocks", -1);
        gcc(p.bcr, 1, 1);
        gcc(p.usb4PhyBcr, 1, 1);
        gcc(p.dpPhyBcr, 1, 1);
        b.udelay(101);
        gcc(p.dpPhyBcr, 1, 0);
        gcc(p.usb4PhyBcr, 1, 0);
        gcc(p.bcr, 1, 0);
        if (!gccWait(p.sys, off, 0, 100000)) return fail("system clock after the reset", -1);
        b.udelay(100);
        if (!receivers(0)) return fail("receivers' clocks from the PHY", -1);

        b.mark("router after the reset");
        for (unsigned i = 0; (value = b.rtrRd(Sideband)) & 1u << 31; ++i) {
            if (i == 11) return fail("sideband", -1);
            rtr(Sideband, 1u << 31, 0);
            b.udelay(1);
        }
        b.udelay(10000);
        for (const Pad pad : then3) x1e_usb4::applySidebandPin(b, index, pad);

        // The way to the USB 3 controller is reset by itself, by its bit in the port's own word.
        rtr(0x81000, 1, 1);
        gcc(p.misc, 1u << 3, 1u << 3);
        b.udelay(1100);
        rtr(0x81018, 1, 1);
        gcc(p.misc, 1u << 3, 0);
        b.udelay(1100);
        rtr(0x81000, 1, 0);

        b.mark("load");
        if (int rc = load(program, bytes, drom)) return rc;
        b.mark("route");
        b.tcsrWr(route, b.tcsrRd(route) | 1u << index);
        routed = true;
        gcc(p.usbPipe, gated, 0);
        rtr(0x81004, 1, 1);
        b.rtrWr(0x80c8, 0x00040000);                    // its clock for the time: 4 ns a step
        b.rtrWr(0x8148, 250000);
        b.rtrWr(0x8144, 4000);

        b.mark("PHY for USB4");
        phy.bits(Phy<Bus>::Clamp4, 1, 1);
        pulse(p.usb3PhyBcr, p.usb3PhyPhyBcr, true);
        b.udelay(20);
        pulse(p.usb3PhyBcr, p.usb3PhyPhyBcr, false);
        b.udelay(20);
        if (!phyClocks()) return fail("PHY clocks after the reset", -1);
        lanes = true;
        if (int rc = phy.start(turned, thunderbolt3)) { value = phy.status; return fail("PHY", rc); }

        b.mark("set up");
        for (const unsigned bit : m.second ? late : early) rtr(0xd000, 1u << bit, 0);
        if (m.second) for (const Setup &s : routine) rtr(s.at, s.mask, s.value);
        b.mark("microcontroller");
        if (int rc = launch()) return rc;
        b.mark("preset");
        if (int rc = command(2 | uint32_t(preset) << 8)) return fail("preset", rc);
        rtr(0x82010, 0xc, 0xc);                         // tunnels for PCIe are allowed
        b.mark("ready");
        step = "ready";
        return 0;
    }

    // One command, and until the microcontroller has taken it.
    int command(uint32_t what, unsigned ms = 50)
    {
        const uint32_t box = m.control + Mailbox;
        if (!running) return -1;
        if (value = b.rtrRd(box); value) return -2;
        b.rtrWr(box, what);
        return wait([&] { return b.rtrRd(box); }, ~0u, 0, ms * 1000, ms > 100 ? 1000 : 10) ? 0 : -3;
    }
    // The other end speaks USB4 or Thunderbolt 3. FAST: 20 Gbit/s a lane and not 10. CABLE: 0 a plain one, 1 with a retimer, 3 with one that is only for
    // Thunderbolt 3's own rates. Bit 10: the board has a retimer.
    static constexpr uint32_t connected(bool thunderbolt3, bool turned, bool fast, uint32_t cable)
    {
        return 1u | uint32_t(!thunderbolt3) << 8 | uint32_t(turned) << 9 | 1u << 10 | (cable & 3) << 11 | uint32_t(fast) << 13;
    }
    static constexpr uint32_t gone = 6, halt = 4;

    // To where start() began. The switches stay on: on Guoguang's Yoga the router's did not come back before a restart once it was off.
    void stop()
    {
        if (!taken) return;
        b.mark("stop");
        const bool there = reachable();
        if (there) {
            if (running) {
                rtr(0x81018, 1, 0);
                if (!command(halt, 10)) b.udelay(20000);
            }
            rtr(m.control, 1, 0);
            rtr(Host, up, 0);
            b.rtrWr(m.control + Enable, 0);
            (void)b.rtrRd(Host);
        }
        running = false;
        if (lanes) phy.stop();
        (void)receivers(2);
        if (routed) b.tcsrWr(route, b.tcsrRd(route) & ~(1u << index));
        if (phy.saved) {
            b.mark("PHY for USB 3");
            pulse(p.usb3PhyBcr, p.usb3PhyPhyBcr, true);
            b.udelay(20);
            pulse(p.usb3PhyBcr, p.usb3PhyPhyBcr, false);
            b.udelay(20);
            (void)phyClocks();
            restored = phy.restore();
        }
        b.mark("clocks as before");
        x1e_usb4::restoreSidebandPins(b, index, pads);
        // Empty for the next start, while it still has clocks; and the reset must not be held when a switch is turned on.
        gcc(p.bcr, 1, 1);
        b.udelay(100);
        gcc(p.bcr, 1, 0);
        gcc(p.misc, 1u << 3, 0);
        gcc(pipeVotes, p.pciePipeVote, pipeWas);
        for (unsigned i = 0; i < branches; ++i) gcc(branch(i), on | gated | keepMemory, was[i]);
        taken = routed = lanes = false;
        b.mark("off");
        step = "off";
        shared = 0;
    }

private:
    // The clocks in the order in which they are given back.
    static constexpr unsigned branches = 13;
    uint32_t was[branches]{}, pipeWas = 0;
    uint32_t branch(unsigned i) const
    {
        const uint32_t all[branches] = {p.rx1, p.rx0, p.usbPipe, p.p2rr2p, p.dp1, p.dp0, p.micro, p.sys, p.tmu, p.sideband, p.master, p.cfgAhb, p.aggre};
        return all[i];
    }

    struct Setup { uint32_t at, mask, value; };
    static constexpr unsigned early[3] = {23, 22, 21}, late[3] = {21, 20, 19};
    // Before the newer microcontroller starts. What the registers mean is not known.
    static constexpr Setup routine[] = {
        {0x8010, 0xff000000, 0x20000000}, {0x8018, 0x00100000, 0}, {0x9304, 0x00ff0000, 0}, {0x9290, 0x00500000, 0}, {0xd000, 0x0c0e7800, 0x6000},
        {0xe030, 0x00500000, 0}, {0xf030, 0x00500000, 0}, {0x84058, 0x00500000, 0}, {0x84070, 0x000e000f, 4}, {0x87058, 0x00500000, 0},
        {0x87070, 0x000e000f, 4}, {0x2058, 0xc0, 0}, {0x3058, 0xc0, 0}, {0x82008, 6, 0}, {0xd000, 0x7800, 0x6000}, {0x2058, 0xf, 0xc}, {0x3058, 0xf, 0xc},
    };

    int power()
    {
        // No reset may be held when a switch is turned on, or it never gets there; and the system clock from the source that always runs.
        gcc(p.tunnelBcr, 1, 0);
        gcc(p.bcr, 1, 0);
        gcc(p.sysMux, 3, 0);
        b.udelay(10);
        if (b.gccRd(p.tunnelBcr) & 1 || b.gccRd(p.bcr) & 1 || b.gccRd(p.sysMux) & 3) return fail("resets", -1);
        gcc(tunnelVotes, p.tunnelVote, 0);              // this register takes votes against
        if (!gccWait(p.tunnelGdscr + 4, whole, whole, 50000)) return fail("tunnel's power", -1);
        gcc(p.gdscr, collapse, 0);
        if (!gccWait(p.gdscr + 4, whole, whole, 50000)) return fail("router's power", -1);
        if (!gccWait(p.gdscr, powered, powered, 1000)) return fail("router's power", -2);

        gcc(pllVotes, 3u << 7, 3u << 7);
        if (!gccWait(pll7, 1u << 31, 1u << 31, 5000) || !gccWait(pll8, 1u << 31, 1u << 31, 5000)) return fail("PLLs", -1);
        // Half of 710.667 and of 500 MHz, and the crystal.
        if (!root(p.masterRoot, 2u << 8 | 3) || !root(p.tmuRoot, 2u << 8 | 3) || !root(p.sidebandRoot, 0)) return fail("clocks' roots", -1);
        gcc(busVotes, busBits, busBits);
        const uint32_t needed[] = {p.aggre, p.cfgAhb, p.master, p.sideband, p.tmu, p.sys, p.micro}, fromPhy[] = {p.dp0, p.dp1, p.usbPipe};
        for (const uint32_t c : needed) if (!clock(c)) return fail("clocks", -1);
        // These come from the PHY, which does not run yet: nobody waits for them.
        for (const uint32_t c : fromPhy) gcc(c, on, on);
        gcc(pipeVotes, p.pciePipeVote, p.pciePipeVote);
        return 0;
    }
    // Somebody else's router is left alone.
    int idle()
    {
        if (!reachable()) return fail("not reachable", -1);
        // In use is what runs. The newer kind has bit 20 set in one of its words from the moment it has power (measured 2026-12-31, port 1 of the
        // Surface): until then every word had to be empty, and that port was refused.
        const uint32_t places[] = {m.control, State, m.control + Shared, m.control + Mailbox, m.control + Enable};
        const uint32_t used[] = {1, up, ~0u, ~0u, 1};
        for (unsigned i = 0; i < 5; ++i) if ((found[i] = b.rtrRd(places[i])) & used[i]) { value = found[i]; return fail("the router is in use", int(i) + 1); }
        caps = value = b.rtrRd(hostCaps);
        return caps && caps != UINT32_MAX ? 0 : fail("the host interface", -1);
    }
    bool phyClocks()
    {
        if (b.gccRd(p.usb3PhyPhyBcr) & 1 || b.gccRd(p.usb4PhyBcr) & 1) return false;
        if (!root(p.usb3AuxRoot, 0) || !clock(p.usb3Aux) || !clock(p.usb3ComAux)) return false;
        gcc(p.usb3Pipe, on, on);
        gcc(p.p2rr2pMux, 3, 0);
        gcc(p.p2rr2p, on, on);
        return true;
    }
    int load(const uint8_t *program, size_t bytes, const x1e_usb4::LocalDrom &drom)
    {
        b.rtrWr(m.control, 0);
        (void)pieces(program, bytes, m.ramBytes, [&](uint32_t to, const uint8_t *from, uint32_t count) {
            for (uint32_t i = 0; i < count; ++i) b.rtrWr(m.ram + to + 4 * i, word(from + 4 * i));
            return true;
        });
        (void)b.rtrRd(m.control);
        gcc(p.sys, keepMemory, keepMemory);
        if (m.second) gcc(p.micro, keepMemory, keepMemory);
        if (!pieces(program, bytes, m.ramBytes, [&](uint32_t to, const uint8_t *from, uint32_t count) {
                for (uint32_t i = 0; i < count; ++i) if (value = b.rtrRd(m.ram + to + 4 * i); value != word(from + 4 * i)) return false;
                return true;
            })) return fail("program: read back", -1);
        b.rtrWr(UidHigh, word(drom.data + 5));
        b.rtrWr(UidLow, word(drom.data + 1));
        for (uint32_t i = 0; i < sizeof(drom.data); i += 4) b.rtrWr(m.ram + m.drom + i, word(drom.data + i));
        for (uint32_t i = 0; i < sizeof(drom.data); i += 4) if (b.rtrRd(m.ram + m.drom + i) != word(drom.data + i)) return fail("identity: read back", -1);
        return 0;
    }
    int launch()
    {
        rtr(Host, up, 0);
        rtr(m.control, 1, 1);
        const bool ran = wait([&] { return b.rtrRd(State); }, up, up, 1000000, 5000);
        shared = b.rtrRd(m.control + Shared);
        if (ran && !(shared % 4) && shared <= m.ramBytes - 12) { running = true; return 0; }
        if (ran) value = shared;
        rtr(m.control, 1, 0);
        return fail(ran ? "microcontroller: shared memory" : "microcontroller", -1);
    }
};
} // namespace surface_usb4

// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// A display on a USB-C port in DisplayPort's alternate mode, the first step (27.3-0.10.0): it is asked what it is. Only the narrow channel beside the
// picture (AUX) is opened for that. The picture's own lanes, their clock and everything of the built-in panel stay as they are, and USB goes on.
//
// The talk itself, and what a display's description means, is Guoguang's X1ETypecDp.h (eaa3489, BSD-2-Clause-Patent), which knows no addresses when it
// is used like this. Different on the X2, each from Linux's tables for it (glymur.dtsi, dispcc-glymur.c, phy-qcom-qmp-combo.c, as specifications):
//   - the controllers: 0xaf54000 for port 0, 0xaf5c000 for port 1 (0xaf6c000 is the panel's), and the parts in them lie further apart, see place();
//   - the clocks' places, and the PHY: the eighth version, where the display's part begins at 0x2000;
//   - no chip between the socket and the processor has to be set up: on this board the firmware does it, as for USB4.
//
// To be known before more is done (Linux's dp_display.c): on this chip the machine restarts without a word when the picture's link is taken down, or told
// to be idle, that never came up. Nothing here touches it.
//
// BUS: phyRd, phyWr as for the PHY; dispRd, dispWr: the display's clocks; dpRd, dpWr: both controllers from 0xaf54000 on; udelay, mark.
#pragma once
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-display/X1ETypecDp.h"
#include "Usb4Phy.h"

namespace surface_usb4 {

struct ScreenPort { uint32_t controller, auxRoot, auxClock; };
static constexpr uint64_t displayClocksAt = 0x0af00000, controllersAt = 0x0af54000;
static constexpr ScreenPort screenPort[ports] = {{0x0000, 0x8234, 0x8064}, {0x8000, 0x8298, 0x8080}};
static constexpr uint32_t displayBus = 0x80b0;                  // the clock with which its registers are read

template<class Bus> struct Screen {
    using Usb = Phy<Bus>;
    static constexpr unsigned DpPlls = 0x2000, Dp = 0x2400;     // of the PHY
    static constexpr unsigned PowerOf = 0x18, AuxSet = 0x20, AuxMask = 0x54, Bias = 0xdc, Forward = 0x2f4;
    static constexpr uint8_t channelOnly = 0x7d;                // PowerOf: on, with the picture's lanes as they wait for it
    static constexpr uint8_t dpMode = 2, dpReset = 3;           // in the PHY's mode, and in its overrides
    static constexpr uint32_t none = UINT32_MAX;
    enum Why : int { Fine = 0, NoBus = -1, NotUsb3 = -2, NoClock = -3, NoAnswer = -4, NoPhy = -5 };

    Bus &b;
    const ScreenPort &p;
    x1e_typec_dp::MmioOps io{};
    uint8_t mode = 0, over = 0, toggle = 0;                     // of the PHY, as they were
    bool clocked = false, set = false;
    uint32_t version = 0, interrupt = 0;
    // What it says. The EDID has a serial number in it, which nobody is shown.
    uint8_t caps[16]{}, state[8]{}, branch[12]{}, repeaters[8]{}, power = 0, edid[256]{};
    int capsRc = -99, stateRc = -99, branchRc = -99, repeatersRc = -99, edidRc = -99;
    unsigned edidBytes = 0;
    x1e_typec_dp::ReceiverFeatures more{};

    Screen(Bus &bus, unsigned i) : b(bus), p(screenPort[i])
    {
        io.ctx = this;
        io.rd32 = [](void *c, uint32_t at) { auto &s = *static_cast<Screen *>(c); at = place(at); return at == none ? 0 : s.b.dpRd(s.p.controller + at); };
        io.wr32 = [](void *c, uint32_t at, uint32_t v) { auto &s = *static_cast<Screen *>(c); at = place(at); if (at != none) s.b.dpWr(s.p.controller + at, v); };
        io.delayUs = [](void *c, uint32_t us) { static_cast<Screen *>(c)->b.udelay(us); };
    }
    // Upstream's places in a controller are the X1's: the link from 0x400, the picture's timing from 0x1000. Here there are holes between the parts, and
    // whoever reads in one ends in a bus error.
    static constexpr uint32_t place(uint32_t at)
    {
        return at % 4 ? none : at < 0x400 ? at : at < 0x1000 ? at + 0xc00 : at < 0x1400 ? at + 0x1000 : none;
    }
    void bits(unsigned at, uint8_t mask, uint8_t v) { b.phyWr(at, (b.phyRd(at) & 255 & ~mask) | v); }

    // The side channel's part of the PHY: the order and the values of Linux's qmp_v8_dp_aux_init.
    static constexpr uint8_t aux[10] = {0x00, 0x13, 0x06, 0x00, 0x0a, 0x26, 0x0a, 0x03, 0xb7, 0x03};
    void channel()
    {
        b.phyWr(DpPlls + Forward, 0x3f);
        b.phyWr(Dp + PowerOf, channelOnly);
        b.phyWr(DpPlls + Bias, 0x17);
        for (unsigned i = 0; i < 10; ++i) b.phyWr(Dp + AuxSet + 4 * i, aux[i]);
        b.phyWr(Dp + AuxMask, 0x1f);
    }
    // The caller knows that the PHY has power, that its clocks run, and that nothing is on USB 3's fast side.
    int open()
    {
        const uint32_t bus = b.dispRd(displayBus);
        if (!(bus & 1) || bus >> 31) return NoBus;
        const uint32_t was = b.phyRd(Usb::Mode);
        if (was == none || was & (Usb::isUsb4 | Usb::tunnelClock)) return NotUsb3;

        b.mark("screen clock");
        // From the crystal, 19.2 MHz: source 0, not divided (0 and 1 mean the same).
        if ((b.dispRd(p.auxRoot + 4) & 0x73f) > 1) {
            b.dispWr(p.auxRoot + 4, 1);
            b.dispWr(p.auxRoot, b.dispRd(p.auxRoot) | 1);
            for (unsigned i = 0; b.dispRd(p.auxRoot) & 1; ++i) { if (i == 100) return NoClock; b.udelay(10); }
        }
        had = b.dispRd(p.auxClock) & 1;
        b.dispWr(p.auxClock, b.dispRd(p.auxClock) | 1);
        clocked = true;
        for (unsigned i = 0; b.dispRd(p.auxClock) >> 31; ++i) { if (i == 100) return NoClock; b.udelay(10); }

        b.mark("screen version");
        version = b.dpRd(p.controller);
        if (!version || version == none) return NoAnswer;

        b.mark("screen phy");
        mode = uint8_t(was);
        over = uint8_t(b.phyRd(Usb::Override));
        toggle = uint8_t(b.phyRd(Usb::ToggleDp));
        set = true;
        bits(Usb::ToggleDp, 1, 0);
        b.phyWr(Usb::Mode, mode | dpMode);
        bits(Usb::Override, dpReset, 0);
        channel();
        if ((b.phyRd(Dp + AuxSet + 4 * 8) & 255) != aux[8]) return NoPhy;       // it does not keep what is written: still in its reset
        b.mark("screen aux");
        x1e_typec_dp::dpAuxInit(io);
        return Fine;
    }
    bool native(uint32_t at, uint8_t *to, unsigned bytes, int &rc)
    {
        return !(rc = x1e_typec_dp::dpAuxTransfer(io, x1e_typec_dp::kAuxNativeRd, at, to, bytes, false, &interrupt));
    }
    // Everything is only read, but for one word: a display that sleeps is woken, for some have no description before that.
    bool read()
    {
        b.mark("screen asked");
        if (!native(0x000, caps, 16, capsRc)) return false;
        (void)native(0x200, state, 8, stateRc);
        if (caps[5] & 1) (void)native(0x500, branch, 12, branchRc);             // an adapter to something else: who made it
        (void)native(0xf0000, repeaters, 8, repeatersRc);
        more = x1e_typec_dp::readReceiverFeatures(io, caps);
        int rc = 0;
        if (native(0x600, &power, 1, rc) && (power & 7) != 1) {
            uint8_t on = 1;
            (void)x1e_typec_dp::dpAuxTransfer(io, x1e_typec_dp::kAuxNativeWr, 0x600, &on, 1, false);
            b.udelay(20000);
        }
        b.mark("screen edid");
        for (unsigned n = 0; n < 2; ++n) {
            edidRc = x1e_typec_dp::dpAuxReadEdidBlock(io, uint8_t(n), edid + 128 * n, &interrupt);
            if (edidRc) break;
            edidBytes += 128;
            if (!edid[126]) break;
        }
        return edidBytes;
    }
    // As it was before open().
    void close()
    {
        b.mark("screen off");
        if (set) {
            io.wr32(io.ctx, x1e_typec_dp::kDpAuxTransCtrl, 0);
            io.wr32(io.ctx, x1e_typec_dp::kDpAuxCtrl, io.rd32(io.ctx, x1e_typec_dp::kDpAuxCtrl) & ~3u);
            b.phyWr(Dp + PowerOf, 2);
            b.phyWr(Usb::Override, over);
            b.phyWr(Usb::Mode, mode);
            b.phyWr(Usb::ToggleDp, toggle);
        }
        if (clocked && !had) b.dispWr(p.auxClock, b.dispRd(p.auxClock) & ~1u);
        set = clocked = false;
    }
    bool had = false;                                           // the clock ran before

    // The most that this display and LANES of the socket can do. 0: it says nothing sensible.
    uint32_t rate() const { return x1e_typec_dp::validSinkCaps(caps) ? caps[1] * 270u : 0; }
    uint32_t lanes(unsigned most) const { const unsigned n = caps[2] & 31; return n < most ? n : most; }
};
} // namespace surface_usb4

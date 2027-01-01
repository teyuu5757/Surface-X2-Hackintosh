// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The second step of the external display (27.3-0.10.2): the picture's own link. On it goes either what the display engine sends (stream(), for the
// desktop: drivers/display/ScreenPipe.h) or a test picture that the DisplayPort controller draws by itself (show()).
//
// How both ends agree on the link, and what a mode is in the controller's registers, is Guoguang's X1ETypecDp.h (eaa3489, BSD-2-Clause-Patent) as it
// is. Ours is what the X2 has otherwise: the PHY's display part (its eighth version, on N3P) and the clocks' places. The values and their order are
// facts from Linux's phy-qcom-qmp-combo.c (qmp_v8_dp_*, qmp_v8_n3p_dp_tx_tbl, qmp_v8_configure_dp_phy) and dispcc-glymur.c. Qualcomm corrected nearly all of
// them in September 2026 (omarchy-pkgs 2306 to 2313, with 2347 to 2349): with the first ones no signal arrived at all, with these both ends agreed at the
// first try [measured, 27.3-0.10.31, by hand].
//
// The way back matters more than the way there. On this chip the machine restarts without a word if a controller is told to be idle that never sent
// anything, or loses its clock while its PHY runs (Linux's dp_display.c). So here: never "idle"; first the picture ends, then the link, then the clocks
// go back to the crystal while the PHY still gives them, and the PHY is the last.
#pragma once
#include "Screen.h"

namespace surface_usb4 {

struct LinkClocks { uint32_t linkRoot, link, half, pixelRoot, pixel; uint8_t linkFrom, pixelFrom; };
static constexpr LinkClocks linkClocks[ports] = {{0x81e8, 0x804c, 0x8054, 0x8204, 0x805c, 1, 2}, {0x827c, 0x8070, 0x8078, 0x824c, 0x8068, 2, 4}};

// The display's PLL: first what all rates have, then what one has.
static constexpr Value dpAll[] = {
    {0x064, 0x02}, {0x070, 0x06}, {0x074, 0x16}, {0x078, 0x36}, {0x07c, 0x0a}, {0x090, 0x00}, {0x0a0, 0x3f}, {0x0a4, 0x00}, {0x0bc, 0x0a}, {0x0c0, 0x00},
    {0x0c4, 0x00}, {0x0cc, 0x00}, {0x0d0, 0x00}, {0x0e0, 0x0c}, {0x0e4, 0x02}, {0x0e8, 0x06}, {0x0f4, 0x07}, {0x110, 0x3b}, {0x118, 0x20}, {0x120, 0x00},
    {0x13c, 0x00}, {0x140, 0x00}, {0x164, 0x30}, {0x170, 0x00}, {0x174, 0x16}, {0x180, 0x15}, {0x194, 0x24}, {0x2d8, 0x40}, {0x2e0, 0x60}, {0x2f0, 0x01},
};
static constexpr Value dp1620[] = {
    {0x03c, 0x05}, {0x058, 0x8d}, {0x05c, 0x27}, {0x060, 0x83}, {0x064, 0x02}, {0x080, 0x1c}, {0x084, 0x02}, {0x088, 0x54}, {0x094, 0x00}, {0x098, 0x06},
    {0x0a8, 0xfe}, {0x0ac, 0x00}, {0x1a0, 0x05}, {0x294, 0x07}, {0x2f4, 0x3f}, {0x2fc, 0xa7},
};
static constexpr Value dp2700[] = {
    {0x03c, 0x04}, {0x058, 0xf6}, {0x05c, 0x20}, {0x060, 0x18}, {0x064, 0x02}, {0x080, 0x08}, {0x084, 0x07}, {0x088, 0x46}, {0x094, 0x00}, {0x098, 0x05},
    {0x0a8, 0xae}, {0x0ac, 0x02}, {0x1a0, 0x04}, {0x294, 0x07}, {0x2f4, 0x3f}, {0x2fc, 0xa3},
};
static constexpr Value dp5400[] = {
    {0x03c, 0x03}, {0x058, 0xf6}, {0x05c, 0x20}, {0x060, 0x18}, {0x064, 0x02}, {0x074, 0x16}, {0x078, 0x36}, {0x080, 0x10}, {0x084, 0x0e}, {0x088, 0x46},
    {0x094, 0x00}, {0x098, 0x05}, {0x0a8, 0xae}, {0x0ac, 0x02}, {0x1a0, 0x03}, {0x2fc, 0xab}, {0x0dc, 0x17}, {0x118, 0x20}, {0x294, 0x03}, {0x2f4, 0x3f},
};
static constexpr Value dp8100[] = {
    {0x03c, 0x02}, {0x058, 0x14}, {0x05c, 0x25}, {0x060, 0x5b}, {0x064, 0x02}, {0x070, 0x06}, {0x074, 0x16}, {0x078, 0x36}, {0x07c, 0x0a}, {0x080, 0x18},
    {0x084, 0x15}, {0x088, 0x4f}, {0x090, 0x00}, {0x094, 0xa0}, {0x098, 0x01}, {0x0a0, 0x3f}, {0x0a4, 0x00}, {0x0a8, 0xa0}, {0x0ac, 0x01}, {0x0c4, 0x00},
    {0x0cc, 0x6b}, {0x0d0, 0x02}, {0x0e0, 0x0c}, {0x0e4, 0x02}, {0x0e8, 0x06}, {0x0f4, 0x07}, {0x110, 0x3b}, {0x13c, 0x00}, {0x140, 0x00}, {0x164, 0x30},
    {0x170, 0x00}, {0x174, 0x16}, {0x180, 0x15}, {0x2f4, 0x3f}, {0x0dc, 0x17}, {0x294, 0x05}, {0x194, 0x24}, {0x1a0, 0x02}, {0x2fc, 0x87},
};
// For a pair of lanes. The first five are from USB 3's table, which Linux writes to both pairs before this one: the supply of the transmitters and the lanes'
// mode. The firmware gives them only to the pair that USB 3 has [measured, 27.3-0.10.31].
static constexpr Value dpLane[] = {
    {0x0a0, 0x00}, {0x0a4, 0x00}, {0x0a8, 0x80}, {0x0ac, 0x8e}, {0x0d8, 0x01}, {0x0b0, 0x1a}, {0x114, 0x40}, {0x124, 0x07}, {0x128, 0x18}, {0x130, 0x50},
    {0x0cc, 0x0d}, {0x05c, 0x87}, {0x054, 0x0f}, {0x084, 0x0f}, {0x080, 0x5f}, {0x060, 0x2b}, {0x064, 0x2b}, {0x088, 0x20}, {0x08c, 0x20}, {0x070, 0x00},
    {0x078, 0x00}, {0x0b4, 0x3f}, {0x0d0, 0x50}, {0x0d4, 0x51}, {0x1d8, 0x0c}, {0x0ec, 0x20}, {0x100, 0x02}, {0x0f4, 0x10}, {0x108, 0x10},
};

template<class Bus> struct ScreenLink {
    using S = Screen<Bus>;
    static constexpr unsigned LaneA = 0x4000, LaneB = 0x5000, PllA = S::DpPlls, Dp = S::Dp;
    static constexpr unsigned Drive = 0x70, Emphasis = 0x60, Bias = 0xb0, Driver = 0xb4;                // of a lane
    static constexpr unsigned Config = 0x10, Config1 = 0x14, PowerOf = 0x18, ModeOf = 0x1c, State = 0x114;   // of the PHY's display part
    static constexpr unsigned Ready = 0x33c, Common = 0x314, Go = 0x118;                                // of its PLL
    enum Why : int { Fine = 0, NoRate = -20, NoPll = -21, NoLanes = -22, NoFinal = -23, NoLinkClock = -24, NoPixelClock = -25, NoRoom = -26, NoVideo = -27 };

    S &s;
    Bus &b;
    const LinkClocks &c;
    x1e_typec_dp::MmioOps swing{};                              // upstream writes the lanes' strength at the X1's places
    unsigned strange = 0;
    bool lit = false, linked = false, fed = false, shows = false;
    x1e_typec_dp::DpRate rate{};
    x1e_typec_dp::LinkTrainResult trained{};
    x1e_typec_dp::LttprInfo repeaters{};
    x1e_typec_dp::VideoMode mode{};
    unsigned lanes = 0, tries = 0;
    uint32_t m = 0, n = 0;
    uint8_t ready = 0, common = 0, state = 0;                   // the last words of the PHY
    uint32_t video = 0;                                         // and of the controller

    ScreenLink(S &screen, unsigned i) : s(screen), b(screen.b), c(linkClocks[i])
    {
        swing.ctx = this;
        swing.rd32 = [](void *, uint32_t) { return 0u; };
        swing.delayUs = [](void *x, uint32_t us) { static_cast<ScreenLink *>(x)->b.udelay(us); };
        swing.wr32 = [](void *x, uint32_t at, uint32_t v) {
            using namespace x1e_typec_dp;
            auto &l = *static_cast<ScreenLink *>(x);
            const unsigned lane = at >= kQmpTxbOff ? LaneB : LaneA, in = at - (at >= kQmpTxbOff ? kQmpTxbOff : kQmpTxaOff);
            if (!l.ours(lane)) return;
            // The strength is set in two places, which have to agree: without the bit that says so the second has the same number in all four tables.
            if (in == kQmpTxDrvLvl) { l.b.phyWr(lane + Drive, v); l.dp(0xe0, v & 0x1f); l.dp(0xe4, v & 0x1f); }
            else if (in == kQmpTxEmpPost1Lvl) l.b.phyWr(lane + Emphasis, v == 0x3a ? 0x3b : v);      // the one of them that is another on this version
            else ++l.strange;
        };
    }
    // For finding out by hand where the side channel stops to answer (debug.surface_usb4="picture N"). WAYS: what is done otherwise, one bit each.
    enum Way : unsigned { AuxAgain = 2, AuxReset = 4, NoRepeater = 8, Slow = 16 };
    unsigned ways = 0;
    void (*asks)(ScreenLink &, const char *) = nullptr;
    void ask(const char *after) { if (asks) asks(*this, after); }
    template<unsigned N> void put(unsigned base, const Value (&t)[N]) { for (const Value &v : t) b.phyWr(base + v.at, v.value); }
    // Of the PLL, all but the word that lets it go, which Linux's tables have in the middle.
    template<unsigned N> void clock(const Value (&t)[N]) { for (const Value &v : t) if (v.at != Go) b.phyWr(PllA + v.at, v.value); }
    unsigned starts = 0;                                        // how often it had to be let go
    int worst = 0;                                              // what was wrong at the first try, which is the one that should do
    x1e_typec_dp::LinkTrainResult first{};
    // Which pairs of lanes are the picture's: both, or the one that USB 3 has not. USB 3's stays as it is.
    bool other = false;
    bool ours(unsigned lane) const { return lanes == 4 || (lane == LaneA) == other; }
    void each(unsigned at, uint8_t v) { if (ours(LaneA)) b.phyWr(LaneA + at, v); if (ours(LaneB)) b.phyWr(LaneB + at, v); }
    void dp(unsigned at, uint8_t v) { b.phyWr(Dp + at, v); }
    bool until(unsigned at, uint8_t bit, uint8_t &last)
    {
        for (unsigned i = 0; i < 100; ++i) { last = uint8_t(b.phyRd(at)); if (last & bit) return true; b.udelay(100); }
        return false;
    }
    bool root(uint32_t at)
    {
        b.dispWr(at, b.dispRd(at) | 1);
        for (unsigned i = 0; i < 200; ++i) { if (!(b.dispRd(at) & 1)) return true; b.udelay(10); }
        return false;
    }
    bool branch(uint32_t at)
    {
        b.dispWr(at, b.dispRd(at) | 1);
        for (unsigned i = 0; i < 100; ++i) { if (!(b.dispRd(at) >> 31)) return true; b.udelay(10); }
        return false;
    }
    void unbranch(uint32_t at) { b.dispWr(at, b.dispRd(at) & ~1u); b.udelay(10); }

    // The PHY makes the link's clock and drives the lanes.
    int light(bool turned)
    {
        lit = true;
        other = turned;
        b.phyWr(PllA + Go, 0x28);                               // as after its reset: it waits
        clock(dpAll);
        if (rate.mbps == 1620) clock(dp1620);
        else if (rate.mbps == 2700) clock(dp2700);
        else if (rate.mbps == 5400) clock(dp5400);
        else clock(dp8100);
        b.udelay(1000);
        ask("pll");
        if (ours(LaneA)) put(LaneA, dpLane);
        if (ours(LaneB)) put(LaneB, dpLane);
        ask("lanes");
        each(Drive, 0x27);
        each(Emphasis, 0x2b);
        (void)x1e_typec_dp::qmpDpSetSwing(swing, rate.mbps, 0, 0);

        dp(Config1, 0x2f);
        dp(PowerOf, uint8_t(0x65 | (lanes == 4 || turned ? 8 : 0) | (lanes == 4 || !turned ? 0x10 : 0)));
        dp(ModeOf, turned ? 0x4c : 0x5c);
        ask("power");
        dp(0x24, 0x13);
        dp(0x28, 0x06);                                         // as the side channel has it already: with the 0xa4 of older versions that comes and goes
        ask("aux");
        dp(0x78, 5); dp(0x9c, 5);
        dp(Config, 9);
        const bool slow = rate.mbps == 1620, mid = rate.mbps == 2700, fast = rate.mbps == 5400;
        dp(0xd8, slow ? 0x03 : mid ? 0x04 : fast ? 0x09 : 0x0f);
        dp(0xd8, slow ? 0x06 : mid ? 0x08 : fast ? 0x11 : 0x1a);
        dp(0xd4, 0x08);
        dp(0xd0, slow ? 0x00 : mid ? 0x11 : fast ? 0x33 : 0x55);
        dp(0x74, 0x3e); dp(0xbc, 5); dp(0x78, 5); dp(0xc8, 1);
        b.udelay(1000);
        ask("setup");
        // The second time after a start of the machine it was not ready without the pauses above, and always with them [measured, 27.3-0.10.34].
        static constexpr uint8_t kicks[] = {1, 5, 1, 9};
        bool runs = false;
        for (starts = 1; starts <= 3 && !runs; ++starts) {
            if (starts > 1) { b.phyWr(PllA + Go, 0x28); b.udelay(5000); }
            for (const uint8_t v : kicks) dp(Config, v);
            b.phyWr(PllA + Go, 0x20);
            runs = until(PllA + Ready, 1, ready) && until(PllA + Common, 1, common) && until(PllA + Common, 2, common);
        }
        --starts;
        if (!runs) return NoPll;
        ask("start");

        const bool one = lanes == 1;
        const uint8_t used = one ? 0x3e : 0x3f, drive = one ? 0x13 : 0x30;
        each(0x5c, 0x87);
        each(Driver, drive);
        each(Bias, used);
        dp(0x74, 0x03); dp(0x74, 0x23); dp(0x74, 0x22);
        each(0x54, 0x0a);
        dp(0x74, 0x3e);
        dp(Config, 8);
        b.udelay(100);
        dp(Config, 9);
        b.udelay(500);
        if (!until(Dp + State, 1, state)) return NoLanes;
        if (!until(PllA + Common, 1, common) || !until(PllA + Common, 2, common)) return NoFinal;
        ask("bias");
        if (ways & AuxAgain) { s.channel(); ask("channel again"); }
        if (ways & AuxReset) { x1e_typec_dp::dpAuxInit(s.io); ask("channel reset"); }
        return Fine;
    }
    // The link's clock comes from the PHY, undivided.
    int feed()
    {
        b.dispWr(c.linkRoot + 4, uint32_t(c.linkFrom) << 8);
        fed = true;
        const bool good = root(c.linkRoot) && branch(c.link) && branch(c.half);
        ask("link clock");
        if (!good) return NoLinkClock;
        // Once it has sent a picture the controller goes on saying so, whatever it is told, and sends no pattern any more: the second time nothing came up.
        // Its reset ends that, but only while it has the link's clock [measured, 27.3-0.10.35].
        wr(0x10, rd(0x10) | 1);
        b.udelay(1100);
        wr(0x10, rd(0x10) & ~1u);
        b.udelay(100);
        return Fine;
    }
    // MOST: the lanes that the plug has for a picture. LIMIT: in Mbit/s for each lane; 8100 needs more from the supply than the firmware's panel asks for.
    // Slower, and at last with half the lanes, until both ends agree.
    int up(bool turned, unsigned most, unsigned limit)
    {
        using namespace x1e_typec_dp;
        b.mark("link repeaters");
        ask("nothing");
        if (ways & NoRepeater) repeaters = {}; else repeaters = dpLttprInit(s.io);
        ask("repeaters");
        int rc = 0;
        worst = 0;
        if (!s.native(0, s.caps, 16, s.capsRc) || !validSinkCaps(s.caps)) return NoRate;        // to be read again after that, says the standard
        lanes = s.lanes(most);
        if (repeaters.count && (repeaters.raw[4] & 31) && lanes > (repeaters.raw[4] & 31u)) lanes = repeaters.raw[4] & 31;
        if (lanes == 3) lanes = 2;
        static constexpr uint16_t rates[] = {8100, 5400, 2700, 1620};
        for (; lanes; lanes /= 2) for (const uint16_t r : rates) {
            if (r > limit || (ways & Slow && r > 2700) || r > s.rate() || !dpRateFor(r, rate)) continue;
            ++tries;
            b.mark("link phy");
            rc = light(turned);
            if (!rc) { b.mark("link clock"); rc = feed(); }
            if (!rc) {
                b.mark("link train");
                linked = true;
                trained = dpLinkTrain(s.io, swing, rate, uint8_t(lanes), s.caps, repeaters.count);
                if (trained.rc && repeaters.count) {
                    uint8_t passes = kLttprTransparent;
                    (void)dpcdW(s.io, kLttprMode, &passes, 1);
                    trained = dpLinkTrain(s.io, swing, rate, uint8_t(lanes), s.caps);
                }
                rc = trained.rc;
                ask("training");
            }
            if (!rc) return Fine;
            if (!worst) { worst = rc; first = trained; }
            unlink();
            b.b.pause(20000);
        }
        return rc ? rc : NoRate;
    }
    void wr(uint32_t at, uint32_t v) { s.io.wr32(s.io.ctx, at, v); }
    uint32_t rd(uint32_t at) { return s.io.rd32(s.io.ctx, at); }
    // The pixels' clock, and all that the link has to know of WANTED: the mode, and how its pixels are spread over the lanes. WIDE: the engine gives two
    // pixels with each clock, so that has half the rate; what the display is told is the whole one.
    int prepare(const x1e_typec_dp::VideoMode &wanted, bool wide)
    {
        using namespace x1e_typec_dp;
        mode = wanted;
        TuParams t{};
        uint32_t whole[2]{};
        if (!dpPixelMn(rate.vcoDivKhz, mode.pclkKhz, whole[0], whole[1]) || !dpPixelMn(rate.vcoDivKhz, wide ? mode.pclkKhz / 2 : mode.pclkKhz, m, n) ||
            !dpComputeTu(dpSpreadKhz(mode.pclkKhz), 24, lanes, rate.mbps, t)) return NoRoom;
        b.mark("link pixels");
        const uint32_t rest = n - m, d = n < m ? m : n > 2 * rest ? 2 * rest : n;
        b.dispWr(c.pixelRoot + 8, m & 0xffff);
        b.dispWr(c.pixelRoot + 0xc, ~rest & 0xffff);
        b.dispWr(c.pixelRoot + 0x10, ~d & 0xffff);
        b.dispWr(c.pixelRoot + 4, uint32_t(c.pixelFrom) << 8 | (m != n ? 2u << 12 : 0));
        shows = true;
        if (!root(c.pixelRoot) || !branch(c.pixel)) return NoPixelClock;

        b.mark("link picture");
        const MsaRegs msa = dpMsaRegs(mode, 24);
        uint32_t mvid = 0, nvid = 0;
        dpMvidNvid(rate.mbps, whole[0], whole[1], mvid, nvid);
        const uint32_t P = kDpP0Off;
        wr(kDpStateCtrl, 0);
        wr(P + kDpP0TimingEngineEn, 0);
        wr(P + kDpP0BistEnable, 0);
        wr(P + kDpP0TpgMainControl, 0);
        wr(kDpConfigurationCtrl, (rd(kDpConfigurationCtrl) & ~0x1b80u) | 1u << 8);
        const uint32_t link[][2] = {{kDpTotalHorVer, msa.total}, {kDpStartHorVer, msa.start}, {kDpSyncWidthPolarity, msa.syncPol}, {kDpActiveHorVer, msa.active}, {kDpMisc1Misc0, msa.misc},
                                    {kDpSoftwareMvid, mvid}, {kDpSoftwareNvid, nvid}, {kDpValidBoundary, t.regValid}, {kDpTu, t.regTu}, {kDpValidBoundary2, t.regValid2}};
        for (const auto &w : link) wr(w[0], w[1]);
        wr(P + kDpP0IntfConfig, (rd(P + kDpP0IntfConfig) & ~0x10u) | (wide ? 0x10u : 0));
        wr(P + 0x88, 0);                                        // the queue that only several displays on one link need
        // The brake for compressed pictures, which begins as 2 and then takes one word of every few: the engine could not get rid of its picture, each refresh
        // stood still after the first line, and the display was black or flickered. Linux puts it to nought before every picture (msm_dp_panel_clear_dsc_dto).
        wr(P + 0x7c, 0);                                        // [measured, 27.3-0.10.36]
        return Fine;
    }
    // From now on what the display engine gives goes out. It begins to give after this (upstream's order, kMirOptEarlySend).
    int stream(const x1e_typec_dp::VideoMode &wanted)
    {
        using namespace x1e_typec_dp;
        if (const int why = prepare(wanted, true)) return why;
        // What is said of the mode counts with the engine's own flush, and lines are sent whole: 0x03800001, as Linux runs the panel's.
        wr(kDpMainlinkCtrl, rd(kDpMainlinkCtrl) | 3u << 23 | kDpMainlinkFbBoundarySel);
        wr(kDpStateCtrl, kDpStateSendVideo);
        return Fine;
    }
    bool sends() { video = rd(x1e_typec_dp::kDpMainlinkReady); return video & 1; }
    // For another mode on the same link. The engine has stopped.
    void hush() { wr(x1e_typec_dp::kDpStateCtrl, 0); b.udelay(20000); }
    // The controller draws a chequered picture in MODE. Without the display engine: one pixel for each clock, so not above 300 MHz.
    int show(const x1e_typec_dp::VideoMode &wanted)
    {
        using namespace x1e_typec_dp;
        if (wanted.pclkKhz > 300000) return NoRoom;
        if (const int why = prepare(wanted, false)) return why;
        const TpgRegs p = dpTpgRegs(mode);
        const uint32_t P = kDpP0Off;
        const uint32_t picture[][2] = {{kDpP0HsyncCtl, p.hsyncCtl}, {kDpP0VsyncPeriodF0, p.vPeriod}, {kDpP0VsyncPwF0, p.vPw}, {kDpP0VsyncPeriodF1, 0}, {kDpP0VsyncPwF1, 0},
                                       {kDpP0DisplayHctl, p.displayHctl}, {kDpP0ActiveHctl, 0}, {kDpP0DispVStartF0, p.dispVStart}, {kDpP0DispVEndF0, p.dispVEnd}, {kDpP0DispVStartF1, 0},
                                       {kDpP0DispVEndF1, 0}, {kDpP0ActVStartF0, 0}, {kDpP0ActVEndF0, 0}, {kDpP0ActVStartF1, 0}, {kDpP0ActVEndF1, 0}, {kDpP0PolarityCtl, 0},
                                       {kDpP0TpgMainControl, 0x100}, {kDpP0TpgVideoConfig, 5}, {kDpP0BistEnable, 1}, {kDpP0TimingEngineEn, 1}};
        for (const auto &w : picture) wr(P + w[0], w[1]);
        wr(kDpStateCtrl, kDpStateSendVideo);
        for (unsigned i = 0; i < 100; ++i) { if (sends()) return Fine; b.udelay(2000); }
        return NoVideo;
    }
    // What the display says of its lanes: 0x202 to 0x204, and in bit 25 whether whole pictures arrive (0x205). 0: no answer.
    uint32_t lane()
    {
        uint8_t v[4]{};
        return x1e_typec_dp::dpcdR(s.io, 0x202, v, 4) ? v[0] | uint32_t(v[1]) << 8 | uint32_t(v[2]) << 16 | 1u << 24 | uint32_t(v[3] & 1) << 25 : 0;
    }
    // The sums that the display makes of a picture as it arrives, one for each colour. So it is known what it gets, without anybody who looks at it:
    // a black one has three noughts. False: it cannot do that.
    uint16_t sums[3]{};
    bool sum()
    {
        uint8_t can = 0, go = 1, stop = 0, v[7]{};
        if (!x1e_typec_dp::dpcdR(s.io, 0x246, &can, 1) || !(can & 0x20) || !x1e_typec_dp::dpcdW(s.io, 0x270, &go, 1)) return false;
        b.b.pause(150000);
        const bool good = x1e_typec_dp::dpcdR(s.io, 0x240, v, 7) && v[6] & 15;
        (void)x1e_typec_dp::dpcdW(s.io, 0x270, &stop, 1);
        for (unsigned i = 0; i < 3; ++i) sums[i] = uint16_t(v[2 * i] | v[2 * i + 1] << 8);
        return good;
    }
    void unlink()
    {
        using namespace x1e_typec_dp;
        if (shows) {
            b.mark("link picture off");
            // The timing's registers only live with the pixel clock.
            const bool runs = !(b.dispRd(c.pixel) >> 31);
            s.io.wr32(s.io.ctx, kDpStateCtrl, 0);
            if (runs) { s.io.wr32(s.io.ctx, kDpP0Off + kDpP0TimingEngineEn, 0); s.io.wr32(s.io.ctx, kDpP0Off + kDpP0BistEnable, 0); }
        }
        if (linked) {
            b.mark("link off");
            // As upstream's dpControllerOff, but for the side channel, which goes on.
            s.io.wr32(s.io.ctx, kDpStateCtrl, 0);
            s.io.wr32(s.io.ctx, kDpMainlinkCtrl, s.io.rd32(s.io.ctx, kDpMainlinkCtrl) & ~1u);
        }
        if (shows || fed) b.mark("link clocks off");
        if (shows) { unbranch(c.pixel); b.dispWr(c.pixelRoot + 4, 0); (void)root(c.pixelRoot); }
        if (fed) { unbranch(c.half); unbranch(c.link); b.dispWr(c.linkRoot + 4, 0); (void)root(c.linkRoot); }
        if (lit) { b.mark("link phy off"); dp(PowerOf, 0x65); }     // without the lanes
        shows = linked = fed = lit = false;
    }
    // And the repeaters are as they were before anybody asked them to take part.
    void down()
    {
        unlink();
        if (!repeaters.count) return;
        uint8_t passes = x1e_typec_dp::kLttprTransparent;
        (void)x1e_typec_dp::dpcdW(s.io, x1e_typec_dp::kLttprMode, &passes, 1);
        repeaters.count = 0;
    }
};
} // namespace surface_usb4

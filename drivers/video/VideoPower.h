// SPDX-License-Identifier: BSD-2-Clause-Patent
// 27.3-0.3.1. Power and clocks of the Snapdragon X2's video unit (Qualcomm Iris, VPU 3.6).
//
// The order is that of Guoguang's X1EVpu33Engine.h (eaa3489, BSD-2-Clause-Patent) and of Linux's iris driver, read as a specification. The
// numbers are the X2's own: videocc-glymur.c, gcc-glymur.c, iris_vpu3x.c, and mahua.dtsi, by which this chip has one of the two codecs only
// ("fused-off vcodec1"): nothing here touches the clocks and the switch of the second one. Different from the X1: another PLL, a clock that runs
// all the time beside each of the two ("freerun"), other places of nearly every register, and AXI0C where the X1 has AXI1.
//
// BOARD: get(Place, offset), set(Place, offset, value) for Gcc, VideoCc and Video; the names of the votes as in PowerVote.h, work() with
// WORKBYTES; pause(microseconds); say(format, ...).
#pragma once
#include "../../platform/PowerVote.h"

namespace surface9 {
template<class Board> struct VideoPower {
    enum Why : unsigned { Fine, Names, Votes, Ahb, Controller, Pll, Source, ControllerClock, Codec, CodecClock };
    // MHz of the PLL; a third of it is the codec's clock, and half the controller's (measured by what the dividers say, not taken for granted).
    static constexpr unsigned rates[] = {1965, 1600, 1332, 1098, 720};
    static constexpr unsigned gccAhb = 0x32004, gccXo = 0x32058, gccAxi = 0x3201c, gccAxiController = 0x32030;
    static constexpr unsigned gccQuality[] = {0x3200c, 0x32014};            // gcc_qmip_video_vcodec_ahb_clk and _v_cpu_
    static constexpr unsigned pll = 0, source = 0x8000, controllerSwitch = 0x8034, codecSwitch = 0x8068;
    static constexpr unsigned controllerClock = 0x804c, controllerFree = 0x805c, controllerShare = 0x8060, controllerShift = 0x811c;
    static constexpr unsigned codecClock = 0x807c, codecFree = 0x808c, codecShare = 0x809c, codecShift = 0x8114;
    static constexpr unsigned always[] = {0x80e0, 0x8110, 0x8138};          // VIDEO_CC's own AHB, XO and sleep clocks
    static constexpr uint32_t on = 1, reset = 1u << 2, off = 1u << 31, whole = 1u << 16, gone = 1u << 15;

    Board &b;
    unsigned mhz = 0, warnings = 0;
    bool up = false;
    explicit VideoPower(Board &board) : b(board) {}

    uint32_t cc(unsigned at) { return b.get(Board::VideoCc, at); }
    void cc(unsigned at, uint32_t v) { b.set(Board::VideoCc, at, v); }
    void change(typename Board::Place p, unsigned at, uint32_t mask, uint32_t v) { b.set(p, at, (b.get(p, at) & ~mask) | (v & mask)); }
    bool wait(typename Board::Place p, unsigned at, uint32_t mask, uint32_t want, unsigned us)
    {
        for (unsigned t = 0;; t += 2) {
            if ((b.get(p, at) & mask) == want) return true;
            if (t >= us) return false;
            b.pause(2);
        }
    }

    // The two rails, at their highest while there are films, and the way to the memory (MM1, which the display has too; a switch, on or off: its
    // enable_mask in interconnect/qcom/glymur.c). Until 27.3-0.9.32 the rails stayed there for good, as on Guoguang's Yoga (platform/RailVotes.h).
    bool vote(bool works = true)
    {
        const char *names[2] = {"mxc.lvl", "mmcx.lvl"};
        if (!voted) {                                                   // the names' table is 128 KiB past the caches: once is enough
            constexpr unsigned dbBytes = 0x20000;
            uint8_t *copy = b.work();
            for (unsigned i = 0; i < dbBytes; i += 4) { const uint32_t w = b.get(Board::CmdDb, i); __builtin_memcpy(copy + i, &w, 4); }
            for (unsigned i = 0; i < 2; ++i) if (qcom_cmd_db_find(copy, dbBytes, names[i], &rail[i]) || !rail[i].address) return false;
            if (qcom_cmd_db_find(copy, dbBytes, "MM1", &way) || !way.address) return false;
        }
        const uint32_t address[2] = {rail[0].address, rail[1].address};
        uint32_t level[2]{};
        const uint32_t open = 1u << 30 | 1u << 29 | 1;                  // bcm-voter.c: a commit, valid, on
        const bool first = !voted, done = surface8::powerVote(b, address, level, 2, [&](uint32_t *to) {
            using surface6::RailWishes;
            for (unsigned i = 0; i < 2; ++i)
                (void)qcom_rpmh_level_index(&rail[i], b.rails().ask(RailWishes::find(names[i]), RailWishes::Video, works ? RailWishes::most : 0), &to[i]);
        });
        if (first) voted = done && surface8::powerVote(b, &way.address, &open, 1);
        high = done ? works : high;
        return done && voted;
    }
    QcomRpmhResource rail[2]{}, way{};
    bool voted = false, high = false;           // HIGH: the rails are as films need them

    // VOTED clocks do not say reliably that they run; for the others it is awaited.
    bool clock(typename Board::Place p, unsigned at, bool sure)
    {
        change(p, at, on, on);
        return !sure || wait(p, at, off, 0, 1000);
    }
    void still(typename Board::Place p, unsigned at) { change(p, at, on, 0); (void)wait(p, at, off, off, 200); }
    // GDSC: bit 0 lets it collapse, 1 gives it to the hardware, 2 overrides; waiting times 2, 2 and 6 as in videocc-glymur.c.
    bool power(unsigned at)
    {
        change(Board::VideoCc, at, 0xfff007, 2u << 20 | 2u << 16 | 6u << 12);
        if (!wait(Board::VideoCc, at + 4, whole, whole, 4000)) return false;
        b.pause(2);
        change(Board::VideoCc, at, 1u << 11, 1u << 11);                 // its registers keep their contents
        return true;
    }
    bool collapse(unsigned at) { change(Board::VideoCc, at, 1, 1); return wait(Board::VideoCc, at + 4, gone, gone, 2000); }
    // A reset of a bus or a clock: bit 2 of its own register.
    void restart(typename Board::Place p, unsigned at) { change(p, at, reset, reset); b.pause(20); change(p, at, reset, 0); b.pause(20); }

    // clk_lucid_evo_pll_configure and alpha_pll_lucid_evo_enable, which serve this kind too (Taycan EKO-T). MHZ from 19.2 MHz: 16 bits behind the point.
    bool lock(unsigned mhzOf)
    {
        const uint64_t ratio = (uint64_t(mhzOf) << 16) * 10 / 192;
        change(Board::VideoCc, pll, 1, 0);                              // no output, standing by
        cc(pll + 0x04, 0);
        cc(pll + 0x10, uint32_t(ratio >> 16) | 0x44u << 16);
        cc(pll + 0x14, uint32_t(ratio) & 0xffff);
        cc(pll + 0x20, 0x25c400e7);
        cc(pll + 0x24, 0x0a8060e0);
        cc(pll + 0x28, 0xf51dea20);
        cc(pll + 0x18, 0x00000008);
        cc(pll + 0x1c, 0x00000002);
        change(Board::VideoCc, pll, 1u << 2, 1u << 2);                  // out of its reset
        cc(pll + 0x04, 1);
        if (!wait(Board::VideoCc, pll, 1u << 31, 1u << 31, 4000)) return false;
        change(Board::VideoCc, pll + 0x18, 7, 7);
        change(Board::VideoCc, pll, 1, 1);
        b.pause(100);
        return true;
    }
    // The root of all four clocks: the PLL (1) or the crystal (0), undivided.
    bool from(unsigned parent)
    {
        change(Board::VideoCc, source, 2, 2);
        if (!wait(Board::VideoCc, source, off, 0, 1000)) return false;
        cc(source + 4, parent << 8 | (parent ? 1 : 0));
        change(Board::VideoCc, source, 1, 1);
        const bool good = wait(Board::VideoCc, source, 1, 0, 1000);
        change(Board::VideoCc, source, 2, 0);
        return good;
    }

    // iris_vpu35_vpu4x_power_on_controller and iris_vpu36_power_on_hw, with what their clocks need before.
    unsigned start(unsigned pllMhz)
    {
        if (up) return Fine;
        warnings = 0;
        // Nothing of VIDEO_CC may be touched before its bus runs: an access to it would never end.
        if (!clock(Board::Gcc, gccAhb, true)) return Ahb;
        (void)clock(Board::Gcc, gccXo, false);
        for (const unsigned at : gccQuality) (void)clock(Board::Gcc, at, false);
        change(Board::VideoCc, 0x9f24, 1, 1);                           // clk_glymur_regs_configure
        for (const unsigned at : always) (void)clock(Board::VideoCc, at, false);
        // What was left on, by whoever: from the beginning.
        (void)stop();

        if (!power(controllerSwitch)) return fail(Controller);
        if (!lock(pllMhz)) return fail(Pll);
        if (!from(1)) return fail(Source);
        (void)clock(Board::Gcc, gccAxiController, false);
        if (!clock(Board::VideoCc, controllerFree, true) || !clock(Board::VideoCc, controllerClock, true)) return fail(ControllerClock);
        (void)clock(Board::VideoCc, controllerShift, false);

        if (!power(codecSwitch)) return fail(Codec);
        (void)clock(Board::Gcc, gccAxi, false);
        if (!clock(Board::VideoCc, codecFree, true)) return fail(CodecClock);
        (void)clock(Board::VideoCc, codecClock, false);
        (void)clock(Board::VideoCc, codecShift, false);
        // Before the firmware comes, as iris_vpu_power_on has it: the codec's clock is not held back, and nobody waits for the unit's interrupts, for
        // it is asked (iris_vpu_set_preset_registers, iris_vpu_interrupt_init).
        b.set(Board::Video, 0xb0088, 0);
        b.set(Board::Video, 0xb0010, b.get(Board::Video, 0xb0010) | 1u << 2 | 1u << 3);
        mhz = pllMhz / ((cc(codecShare) & 15) + 1);
        up = true;
        return Fine;
    }
    unsigned fail(unsigned why)
    {
        b.say("video power: stopped at %u, gcc %x, pll %x, source %x, switches %x/%x %x/%x\n", why, b.get(Board::Gcc, gccAhb), cc(pll), cc(source),
              cc(controllerSwitch), cc(controllerSwitch + 4), cc(codecSwitch), cc(codecSwitch + 4));
        (void)stop();
        return why;
    }

    // iris_vpu36_power_off_vcodec for the first codec, iris_vpu35_vpu4x_power_off_controller, then the clocks. True: both are off.
    bool stop()
    {
        using P = typename Board::Place;
        const P v = Board::Video;
        // Bit 31: it has power; bit 0 is 0: somebody asked for it, and it may still come.
        const auto wanted = [&](unsigned at) { return (cc(at) & (off | 1)) != 1; };
        const bool controller = wanted(controllerSwitch), codec = wanted(codecSwitch);
        // Its registers answer only while its clocks run as well; without them the access would never end.
        const bool answers = cc(controllerSwitch) & off && runs(controllerClock) && runs(controllerFree) && b.get(Board::Gcc, gccAxiController) & on && cc(source + 4) >> 8 & 7;
        if (codec) {
            change(Board::VideoCc, codecSwitch, 2, 0);                  // from the hardware back to us
            b.pause(4);
            if (answers && cc(codecSwitch) & off && b.get(v, 0xb0080) & 2) {
                if (b.get(v, 0xb0088)) b.set(v, 0xb0088, 0);
                for (unsigned i = 0; i < 4; ++i) warnings += !wait(v, 0x70 + 4 * i, 1u << 22, 1u << 22, 20000);
                handshake(0xe0000, 0xe0004);
                b.set(v, 0xa0160, 3); b.set(v, 0xa0160, 2); b.set(v, 0xa0160, 0);
            }
            still(Board::VideoCc, codecShift);
            still(Board::VideoCc, codecClock);
            still(Board::VideoCc, codecFree);
            still(Board::Gcc, gccAxi);
            warnings += !collapse(codecSwitch);
        }
        if (answers) {
            b.set(v, 0xa0168, 3);                                       // the firmware's wish for power counts no more
            b.set(v, 0xb005c, 1);
            warnings += !wait(v, 0xb0060, 1, 1, 2000);
            b.set(v, 0xb005c, 0);
            handshake(0xe002c, 0xe0030);
            b.set(v, 0xb0054, 0);
            warnings += !wait(v, 0xb0058, ~0u, 0, 2000);
        }
        if (controller) {
            still(Board::VideoCc, controllerShift);
            still(Board::VideoCc, controllerClock);
            still(Board::VideoCc, controllerFree);
            still(Board::Gcc, gccAxiController);
            warnings += !from(0);
            change(Board::VideoCc, pll, 1, 0);
            change(Board::VideoCc, pll + 0x18, 7, 0);
            cc(pll + 0x04, 0);
            warnings += !collapse(controllerSwitch);
            // The next start finds everything as after a reset (clk_rst_tbl of mahua).
            restart(Board::Gcc, gccAxiController);
            restart(Board::Gcc, gccAxi);
            restart(Board::VideoCc, controllerFree);
            restart(Board::VideoCc, codecFree);
        }
        up = false;
        mhz = 0;
        return !((cc(codecSwitch) | cc(controllerSwitch)) & off);
    }
    bool runs(unsigned at) { return (cc(at) & (on | off | reset)) == on; }
    // One side of a bus is asked to be quiet: bit 0 of the answer is yes, 1 and 2 say that it was refused or is busy, and then it is asked again.
    void handshake(unsigned ask, unsigned answer)
    {
        const auto v = Board::Video;
        for (unsigned i = 0; i < 1000; ++i) {
            b.set(v, ask, 1);
            b.pause(15);
            const uint32_t is = b.get(v, answer);
            if (is & 1 || !(is & 6)) break;
            b.set(v, ask, 0);
            b.pause(15);
        }
        warnings += !wait(v, answer, 1, 1, 2000);
        b.set(v, ask, 0);
    }
};
} // namespace surface9

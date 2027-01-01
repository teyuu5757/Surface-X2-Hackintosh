// SPDX-License-Identifier: BSD-2-Clause-Patent
// The way of a second picture through the X2's display engine (DPU 12.2), beside the panel's and without touching it: the readers VIG2 and VIG3 for its
// two halves, the mixers 2 and 3, the joint behind them, control block 1, and the interface to the DisplayPort controller of the socket. The pointer has
// a reader of its own, DMA2.
//
// After Guoguang's dpuMirrorEnable in X1ETypecDp.h (eaa3489, BSD-2-Clause-Patent), which does it for the X1E, and with the timing from there
// (dpuIntfRegsFor). What version 12 has otherwise is from Linux, as a specification (dpu_hw_lm.c, dpu_hw_ctl.c, dpu_12_2_glymur.h): a mixer chooses its
// readers itself, control blocks have a bit for each reader and mixer, and the mixer's stages lie elsewhere. The panel's part here has worked with
// these since rc23 (DisplayEngine.h, route12).
//
// IO: get, set (from the engine's first register on), busGet, busSet (its way to the memory), pause(us).
#pragma once
#include "../../platform/ScreenShare.h"
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-display/X1ETypecDp.h"

namespace m7 {
template<class IO> struct ScreenPipe {
    IO &io;
    explicit ScreenPipe(IO &i) : io(i) {}
    static constexpr unsigned panelCtl = 0x15000, ctl = 0x16000, vig0 = 0x4000, vig2 = 0x8000, vig3 = 0xa000, dma0 = 0x24000, dma2 = 0x28000;
    static constexpr unsigned lm2 = 0x46000, lm3 = 0x47000, joint = 0x4f000, scaler = 0xa00;
    static constexpr unsigned flush = 0x18, top = 0x14, fetched = 0xfc, shown = 0x12c, mixers = 0x130, joins = 0xe4, outputs = 0xf4, master = 0x134, joinFlush = 0x100, outFlush = 0x110, sideFlush = 0x128;
    static constexpr unsigned pictureBits = 1u << 2 | 1u << 18, pointerBit = 1u << 24, mixerBits = 3u << 8 | 1u << 17;                                // of FLUSH
    static constexpr unsigned pictures = 3u << 18, pointer = 1u << 2;                                                                               // of FETCHED and SHOWN
    static constexpr unsigned vacant = 0xc0c0, stages = 11, frames = 0xac, line = 0xb0;
    static constexpr unsigned glyphSide = 128, glyphRow = 512;
    static constexpr unsigned both[] = {lm2, lm3};
    static constexpr unsigned stage(unsigned n) { return 0x40 + 0x30 * n; }                             // of a mixer: how it is mixed; +4 which readers; +8 how strongly
    enum Why : int { Fine = 0, Taken = -1, NoFormat = -2, Stands = -3, NoRoom = -4 };

    unsigned intf = 0, bit = 0, width = 0, height = 0, total = 0, us = 0, format = 0, unpack = 0;
    bool runs = false, pointing = false, black = false;
    // The interface as the firmware has the panel's: no lines of its own for what is active, and bit 8 of its second word, whose name nobody has
    // written down. With upstream's values for the X1E it never asked for a picture: black went out, and nothing was late [measured, 27.3-0.10.34].
    unsigned config = 0, second = 0x101, active = 0;
    unsigned get(unsigned at) { return io.get(at); }
    void set(unsigned at, unsigned v) { io.set(at, v); }

    // The panel's part uses none of ours.
    bool free()
    {
        const unsigned all = get(panelCtl + fetched) | get(panelCtl + shown);
        return !(all & (pictures | pointer)) && !get(ctl + fetched) && !get(ctl + outputs) && !get(intf);
    }
    // The bus's limits and its brakes for readers that the firmware never used, from those of one that it did.
    void bus()
    {
        const unsigned limit = io.busGet(0xb0) & 255;
        static constexpr struct { unsigned at, shift; } mine[] = {{0xb8, 0}, {0xb8, 8}, {0xbc, 0}};     // VIG2 is 8, DMA2 is 9, VIG3 is 12
        for (const auto &m : mine) {
            const unsigned v = io.busGet(m.at);
            if (!(v >> m.shift & 255)) io.busSet(m.at, v | limit << m.shift);
        }
        io.busSet(0x200, io.busGet(0x200) & ~(1u << 8 | 1u << 9 | 1u << 12));
    }
    void reader(unsigned to, unsigned from)
    {
        static constexpr unsigned alike[] = {0x330, 0x60, 0x64, 0x68, 0x6c, 0x74, 0x78, 0x134, 0x38, 0x44, 0x48};    // its clock, its urgency, how it fetches
        for (const unsigned at : alike) set(to + at, get(from + at));
        static constexpr unsigned none[] = {0x18, 0x1c, 0x20, 0x28, 0x100, 0x104, 0x110, 0x114, 0x120, 0x124};
        for (const unsigned at : none) set(to + at, 0);
    }
    // AT: where the first picture is, ROW bytes for each of its lines.
    int begin(const surface6::ScreenMode &m, unsigned interface, unsigned at, unsigned row)
    {
        intf = 0x34000 + 0x1000 * interface;
        bit = 1u << interface;
        width = m.width; height = m.height; total = m.vTotal;
        if ((width & 3) || width > 5120 || !height || row < width * 4 || row > 65535) return NoRoom;
        if (!free()) return Taken;
        format = get(vig0 + 0x30);
        unpack = get(vig0 + 0x34);
        if ((format | 256) != 0x237ff || unpack != 0x03020001) return NoFormat;                         // the panel's picture is as ours will be: BGRA, line by line
        us = unsigned(1000000000ull / m.milliHz());
        bus();
        const unsigned half = width / 2, size = height << 16 | half;
        for (unsigned i = 0; i < 2; ++i) {
            const unsigned p = i ? vig3 : vig2;
            reader(p, vig0);
            set(p, size);
            set(p + 0x4, height << 16 | width);
            set(p + 0x8, i * half);
            set(p + 0xc, size);
            set(p + 0x10, i * half);
            set(p + 0x14, at);
            set(p + 0x24, row);
            set(p + 0x30, format & ~256u);
            set(p + 0x34, unpack);
            set(p + scaler + 4, 1u << 14);
            for (unsigned c = 0; c < 3; ++c) set(p + 0x108 + 0x10 * c, size);
        }
        reader(dma2, dma0);
        for (unsigned i = 0; i < 2; ++i) {
            const unsigned lm = i ? lm3 : lm2;
            set(lm, i << 31);
            set(lm + 4, size);
            set(lm + 0x14, vacant);
            set(lm + 0x1c, 0);
            set(lm + 0x20, 0);
            for (unsigned n = 0; n < stages; ++n) set(lm + stage(n) + 4, vacant);
            set(lm + stage(0), 1u << 30 | 0x100);
            set(lm + stage(0) + 8, 0x03ff0000);
            set(lm + stage(0) + 4, 0x4342);                                                             // both, as the panel's have it: each mixer takes its half
        }
        set(joint + 4, 3);
        timing(m);
        // Whether what goes out changes, for the journal.
        set(lm2 + 0x310, 0x400); set(intf + 0x180, 0x400);
        set(lm2 + 0x310, 0x80000101); set(intf + 0x180, 0x81000101);

        set(ctl + top, 0xfu << 28);
        set(ctl + shown, pictures);
        set(ctl + fetched, pictures);
        set(ctl + mixers, 3u << 2);
        set(ctl + joins, 1u << 1);
        static constexpr unsigned unused[] = {0xe8, 0xec, 0xf0, 0xf8};      // compression, writing back, other colours
        for (const unsigned at_ : unused) set(ctl + at_, 0);
        set(ctl + outputs, bit);
        set(ctl + master, get(panelCtl + master) ? bit : 0);
        set(ctl + joinFlush, 1u << 1);
        set(ctl + outFlush, bit);
        set(ctl + sideFlush, bit);
        set(0x18, under());
        set(ctl + flush, pictureBits | mixerBits | 1u << 23 | 1u << 30 | 1u << 31);
        set(intf, 1);
        runs = true;
        pointing = black = false;
        return Fine;
    }
    void timing(const surface6::ScreenMode &m)
    {
        x1e_typec_dp::VideoMode v{};
        v.pclkKhz = m.kHz; v.hdisplay = m.width; v.hsyncStart = m.hStart; v.hsyncEnd = m.hEnd; v.htotal = m.hTotal;
        v.vdisplay = m.height; v.vsyncStart = m.vStart; v.vsyncEnd = m.vEnd; v.vtotal = m.vTotal; v.hNeg = m.hLow; v.vNeg = m.vLow;
        const auto t = x1e_typec_dp::dpuIntfRegsFor(v, true);
        set(intf, 0);
        const unsigned words[][2] = {{0x8, t.hsync}, {0xc, t.vPeriod}, {0x10, 0}, {0x14, t.vPw}, {0x18, 0}, {0x1c, t.dispVStart}, {0x20, 0}, {0x24, t.dispVEnd}, {0x28, 0}, {0x2c, active ? t.actVStart : 0},
                                     {0x30, 0}, {0x34, active ? t.actVEnd : 0}, {0x38, 0}, {0x3c, t.dispHctl}, {0x40, active ? t.actHctl : 0}, {0x44, 0}, {0x48, 0}, {0x4c, 0}, {0x50, t.polarity}, {0xa8, 3},
                                     {0x90, 0x2100}, {0x60, second}, {0x64, t.dataHctl}, {0x68, 0}, {0x170, 0}, {0x25c, 0xfu << 16 | 2}};
        for (const auto &w : words) set(intf + w[0], w[1]);
        set(intf + 4, config);
    }
    // The bit in the engine's own word that says that a picture came too late.
    unsigned under() const { return intf == 0x38000 ? 1u << 20 : 1u << 24; }
    bool late() { return get(0x14) & under(); }
    void forgive() { set(0x18, under()); }
    bool pending(unsigned bits) { return get(ctl + flush) & bits; }
    // Whatever waits is asked for again: nobody has written down whether the register adds or replaces.
    void send(unsigned bits) { set(ctl + flush, get(ctl + flush) | bits); }

    // With the next refresh. The one before has to have been taken.
    void flip(unsigned at)
    {
        set(vig2 + 0x14, at);
        set(vig3 + 0x14, at);
        send(pictureBits);
    }
    // Microseconds until the next refresh begins, by the line that is being sent.
    unsigned left()
    {
        const unsigned at = get(intf + line);
        return at < total ? unsigned(uint64_t(us) * (total - at) / total) : us;
    }
    void readers(unsigned what) { set(ctl + shown, what); set(ctl + fetched, what); }
    // The pointer: W by H of a glyph at AT, whose corner is at X, Y of the picture. What is outside is not fetched.
    void place(bool show, int x, int y, unsigned w, unsigned h, unsigned at)
    {
        const int l = x < 0 ? 0 : x, t = y < 0 ? 0 : y;
        const int r = x + int(w) > int(width) ? int(width) : x + int(w), b = y + int(h) > int(height) ? int(height) : y + int(h);
        show = show && !black && w && h && w <= glyphSide && h <= glyphSide && l < r && t < b;
        if (show) {
            const unsigned size = unsigned(b - t) << 16 | unsigned(r - l);
            const unsigned words[][2] = {{0x0, size}, {0x4, glyphSide << 16 | glyphSide}, {0x8, unsigned(t - y) << 16 | unsigned(l - x)}, {0xc, size}, {0x10, unsigned(t) << 16 | unsigned(l)},
                                         {0x14, at}, {0x24, glyphRow}, {0x30, format | 256}, {0x34, unpack}};
            for (const auto &v : words) set(dma2 + v[0], v[1]);
        }
        unsigned bits = show ? pointerBit : 0;
        if (show != pointing) {
            for (const unsigned lm : both) {
                set(lm + stage(1), 0x600);                      // colours that are multiplied already, over what is below
                set(lm + stage(1) + 8, 0x03ff0000);
                set(lm + stage(1) + 4, show ? 0xc002 : vacant);
            }
            readers((black ? 0 : pictures) | (show ? pointer : 0));
            pointing = show;
            bits |= mixerBits | pointerBit;
        }
        if (bits) send(bits);
    }
    // Nothing is fetched, and black goes out.
    void blacken(bool on)
    {
        if (!runs || on == black) return;
        black = on;
        for (const unsigned lm : both) {
            set(lm + stage(0) + 4, on ? vacant : 0x4342);
            if (on) set(lm + stage(1) + 4, vacant);
        }
        if (on) pointing = false;
        readers(on ? 0 : pictures);
        send(pictureBits | pointerBit | mixerBits);
    }
    // First nothing is fetched any more, then the interface stands, and last it belongs to nobody again.
    void end()
    {
        if (!runs) return;
        blacken(true);
        for (unsigned i = 0; i < 60 && pending(pictureBits | mixerBits); ++i) io.pause(1000);
        io.pause(us + 1000);
        set(intf, 0);
        io.pause(us + 1000);
        set(lm2 + 0x310, 0); set(intf + 0x180, 0);
        set(intf + 0x25c, get(intf + 0x25c) | 0xf);
        set(joint + 4, 0);
        static constexpr unsigned ours[] = {shown, fetched, mixers, joins, outputs, master};
        for (const unsigned at : ours) set(ctl + at, 0);
        set(ctl + joinFlush, 1u << 1);
        set(ctl + outFlush, bit);
        set(ctl + flush, pictureBits | pointerBit | mixerBits | 1u << 23 | 1u << 31);
        runs = false;
    }
};
} // namespace m7

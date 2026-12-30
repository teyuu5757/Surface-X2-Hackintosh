// SPDX-License-Identifier: BSD-2-Clause-Patent
// 27.3-0.1.9. What the two colour cameras of the Surface Pro (2076) hang on: a power chip of their own on an I2C engine, the clocks of the camera
// block, its control bus (CCI), pins for the clock, the reset and the light. The numbers are this model's and this chip's, from the device tree
// that was made for it (omacom/omarchy-pkgs #5188), camcc-glymur.c, qcom-pm8008-regulator.c and i2c-qcom-cci.c, read as specifications; what was
// measured is said where it is. The commands of the control bus are as in Guoguang's X1ECameraLadder.h (eaa3489, BSD-2-Clause-Patent).
//
// THE LIGHT: power() puts it on before the camera gets anything, and off after the camera has lost everything. There is no other way to power.
#pragma once
#include <stdint.h>
extern "C" {
#include "../touch/i2c-hid/geni-i2c.h"
}

namespace surfacecam {
enum Lens : unsigned { Front, Rear };
using List = const uint32_t[];

// BOARD: get(Place, at), set(Place, at, value), pause(microseconds), clock() in microseconds, request(addresses, data, n) for power votes, and
// the places Gcc, Camera (0x0ac00000), Tlmm, I2c5.
template<class Board> struct CameraBoard {
    enum Why : int { Fine = 0, NoVote = -901, NoBus = -902, NoChip = -903, NoRail = -904, NoPower = -905, NoClock = -906, NoControl = -907, Refused = -908,
                     TooLate = -909 };
    struct Wiring {
        unsigned light, reset, ticks, sda, scl, master;     // pins, and which half of the second control bus
        uint32_t clock, source;                             // of the camera's own clock, in the clock controller
        struct { uint8_t rail; uint16_t millivolts; } rails[3];
        uint16_t idAt;
        uint8_t idBytes;
        uint32_t id;
    };
    static constexpr Wiring wiring[2] = {
        {113, 239, 100, 235, 236, 1, 0x15088, 0x15070, {{3, 1800}, {0, 0}, {0, 0}}, 0x0016, 2, 0x0681},            // Sony IMX681
        {85, 111, 99, 105, 106, 0, 0x1506c, 0x15054, {{1, 1200}, {6, 1800}, {5, 2800}}, 0x300a, 3, 0x00d855},      // OmniVision OV13858
    };
    static constexpr uint32_t cc = 0x1e0000, cci = 0x16000;     // in the camera block
    static constexpr uint8_t address = 0x10;                    // both cameras, each on its own half of the bus

    Board &b;
    geni_i2c bus{};
    bool busy = false, clocks = false, lit[2]{}, powered[2]{};
    int detail = 0;
    explicit CameraBoard(Board &board) : b(board) {}

    uint32_t get(uint32_t at) { return b.get(Board::Camera, at); }
    void set(uint32_t at, uint32_t v) { b.set(Board::Camera, at, v); }
    // Function 0 is the plain pin. PULL: 0 none, 1 down, 3 up. The last pins belong to somebody else until bit 12 is set.
    void pin(unsigned n, unsigned function, unsigned pull, unsigned strength, bool out)
    {
        const uint32_t before = b.get(Board::Tlmm, 0x1000 * n);
        b.set(Board::Tlmm, 0x1000 * n, (before & 0x800) | (before & 0x800 ? 0x1000 : 0) | pull | function << 2 | strength << 6 | (out ? 1u << 9 : 0));
    }
    void level(unsigned n, bool high) { b.set(Board::Tlmm, 0x1000 * n + 4, high ? 2 : 0); }

    // ---- the power chip ----
    int openBus()
    {
        if (busy) return Fine;
        const uint32_t way = 0x5003c, one = 1u << 30 | 1u << 29 | 1u << 14 | 1, boost[3] = {0x40000, 0x40008, 0x40004}, volts[3] = {3400, 6, 1};
        if (!b.request(&way, &one, 1) || !b.request(boost, volts, 3)) return NoVote;
        b.set(Board::Gcc, 0x62020, b.get(Board::Gcc, 0x62020) | 1u << 9 | 1u << 10 | 1u << 11 | 1u << 12 | 1u << 18);
        b.pause(200);
        if ((b.get(Board::Gcc, 0x283e0) | b.get(Board::Gcc, 0xc542c) | b.get(Board::Gcc, 0xc5430)) >> 31) return NoClock;
        level(76, false);               // the chip answers while this is low
        pin(76, 0, 0, 0, true);
        pin(20, 1, 3, 0, false);
        pin(21, 1, 3, 0, false);
        b.pause(5000);
        b.set(Board::I2c5, 0x48, 7 << 4 | 1);                       // 19.2 MHz / 7 and these counts: 100 kHz
        b.set(Board::I2c5, 0x278, 10 << 20 | 12 << 10 | 26);
        geni_i2c_io io{};
        io.ctx = &b;
        io.read32 = [](void *c, uint32_t at) { return static_cast<Board *>(c)->get(Board::I2c5, at); };
        io.write32 = [](void *c, uint32_t at, uint32_t v) { static_cast<Board *>(c)->set(Board::I2c5, at, v); };
        io.now_us = [](void *c) { return static_cast<Board *>(c)->clock(); };
        io.delay_us = [](void *c, uint32_t us) { static_cast<Board *>(c)->pause(us); };
        if ((detail = geni_i2c_start(&bus, &io, 100000, GENI_I2C_IRQ_MASKED))) return NoBus;
        uint8_t kind[2]{};
        if (chip(8, 0x104, kind, 2, false) || kind[0] != 0x51 || kind[1] != 0x41) { geni_i2c_stop(&bus); return NoChip; }       // PM8010, measured
        busy = true;
        return Fine;
    }
    int chip(uint8_t who, uint16_t at, uint8_t *v, unsigned n, bool write)
    {
        uint8_t a[8] = {uint8_t(at >> 8), uint8_t(at)};
        if (write) for (unsigned i = 0; i < n && i < 6; ++i) a[2 + i] = v[i];
        detail = geni_i2c_write(&bus, who, a, write ? n + 2 : 2, !write);
        if (!detail && !write) detail = geni_i2c_read(&bus, who, v, n);
        return detail ? NoBus : Fine;
    }
    int rail(unsigned n, unsigned millivolts, bool on)
    {
        const uint16_t at = uint16_t(0x4000 + 0x100 * (n - 1));
        uint8_t v[2] = {uint8_t(millivolts), uint8_t(millivolts >> 8)}, sw = on ? 0x80 : 0, state = 0;
        if ((on && chip(9, at + 0x40, v, 2, true)) || chip(9, at + 0x46, &sw, 1, true)) return NoRail;
        for (unsigned i = 0; i < 20; ++i) {
            b.pause(500);
            if (chip(9, at + 8, &state, 1, false)) return NoRail;
            if (bool(state & 0x80) == on) return Fine;
        }
        return on ? NoRail : Fine;
    }

    // ---- the camera block: its power, its slow clocks, the control bus ----
    bool runs(uint32_t at, bool on = true)      // a clock's switch, and whether it follows
    {
        set(cc + at, on ? get(cc + at) | 1 : get(cc + at) & ~1u);
        for (unsigned i = 0; i < 200; ++i) { if (bool(get(cc + at) >> 31) != on) return true; b.pause(10); }
        return !on;
    }
    // SOURCE by number, a divider in halves (2 * d - 1).
    bool feeds(uint32_t rcg, unsigned source, unsigned half)
    {
        set(cc + rcg + 4, source << 8 | half);
        set(cc + rcg, get(cc + rcg) | 1);
        for (unsigned i = 0; i < 500; ++i) { if (!(get(cc + rcg) & 1)) return true; b.pause(1); }
        return false;
    }
    int openBlock()
    {
        if (clocks) return Fine;
        // Two rails that the display hangs on as well. Raised to a middle level, never lowered or let go by us.
        const uint32_t rails[2] = {0x30080, 0x300a0}, levels[2] = {5, 6};
        if (!b.request(rails, levels, 2)) return NoVote;
        for (uint32_t at : List{0x26004u, 0x26040u}) b.set(Board::Gcc, at, b.get(Board::Gcc, at) | 1);
        b.pause(100);
        for (uint32_t at : List{0x13960u, 0x1397cu}) set(cc + at, get(cc + at) | 1);
        set(cc + 0x13930, get(cc + 0x13930) & ~1u);
        bool on = false;
        for (unsigned i = 0; i < 500 && !(on = get(cc + 0x13934) >> 16 & 1); ++i) b.pause(10);
        if (!on) { detail = int(get(cc + 0x13930)); return NoPower; }
        for (uint32_t at : List{0x13944u, 0x1376cu}) if (!runs(at)) { detail = int(at); return NoClock; }
        if (!feeds(0x1363c, 0, 1) || !runs(0x13768)) { detail = 0x13768; return NoClock; }       // the control bus from the crystal, 19.2 MHz
        clocks = true;
        return openControl();
    }
    int openControl()
    {
        set(cci + 4, 0x0f73f3f7);
        for (unsigned i = 0; !(get(cci + 0xc0c) >> 24 & 1); ++i) { if (i == 1000) return NoControl; b.pause(100); }
        set(cci + 0xc08, ~0u);
        set(cci + 0xc00, 1);
        set(cci + 0xc04, 0x7fffffff & (0x18000ee6 | 0x60ee6000 | 0x07111111));
        // 100 kHz at 19.2 MHz.
        for (unsigned m = 0; m < 2; ++m) {
            const uint32_t at = cci + 0x100 + 0x100 * m;
            set(at, 78 << 16 | 114);
            set(at + 4, 28 << 16 | 28);
            set(at + 8, 10 << 16 | 77);
            set(at + 12, 118);
            set(at + 16, 1 << 8 | 6 << 4 | 1);
        }
        return Fine;
    }
    int queue(unsigned m, unsigned q, const uint32_t *words, unsigned n)
    {
        const uint32_t at = cci + 0x300 + 0x200 * m + 0x100 * q, done = q ? 1u << 12 * m : 1u << (4 + 12 * m), bad = m ? 0x60ee6000 : 0x18000ee6;
        for (unsigned i = 0; i < n; ++i) set(at + 0x10, words[i]);
        set(at, get(at + 4));
        set(cci + 8, 1u << (2 * m + q));
        for (unsigned i = 0; i < 2000; ++i) {
            const uint32_t now = get(cci + 0xc0c);
            if (now & (done | bad)) {
                set(cci + 0xc08, now);
                set(cci + 0xc00, 1);
                detail = int(now);
                return now & bad ? Refused : Fine;
            }
            b.pause(50);
        }
        detail = int(get(cci + 0xc0c));
        return TooLate;
    }
    int write(Lens lens, uint16_t at, uint32_t value, unsigned bytes)
    {
        const unsigned n = 2 + bytes;
        uint8_t raw[8] = {uint8_t(9 | n << 4), uint8_t(at >> 8), uint8_t(at)};
        for (unsigned i = 0; i < bytes; ++i) raw[3 + i] = uint8_t(value >> 8 * (bytes - 1 - i));
        uint32_t w[4] = {1 | uint32_t(address) << 4, 0, 0, 0};
        for (unsigned i = 0; i <= n; ++i) w[1 + i / 4] |= uint32_t(raw[i]) << 8 * (i % 4);
        const unsigned last = 1 + n / 4 + 1;
        w[last] = 8 | 1u << 8;
        return queue(wiring[lens].master, 0, w, last + 1);
    }
    int read(Lens lens, uint16_t at, uint32_t &value, unsigned bytes)
    {
        const unsigned m = wiring[lens].master;
        int rc = write(lens, at, 0, 0);
        if (rc) return rc;
        const uint32_t w[2] = {1 | uint32_t(address) << 4, 10 | bytes << 4};
        if ((rc = queue(m, 1, w, 2))) return rc;
        value = 0;
        // One byte in front is the bus's own.
        uint32_t word = 0;
        for (unsigned i = 0; i <= bytes; ++i) {
            if (!(i % 4)) word = get(cci + 0x118 + 0x100 * m);
            if (i) value = value << 8 | (word >> 8 * (i % 4) & 255);
        }
        return Fine;
    }

    // ---- one camera ----
    void light(Lens lens, bool on) { level(wiring[lens].light, on); pin(wiring[lens].light, 0, 0, 0, true); lit[lens] = on; }
    int power(Lens lens, bool on)
    {
        const Wiring &w = wiring[lens];
        int rc = Fine;
        if (on) {
            if ((rc = openBus()) || (rc = openBlock())) return rc;
            light(lens, true);
            powered[lens] = true;       // so that whatever comes next is taken back
            level(w.reset, false);
            pin(w.reset, 0, 0, 0, true);
            for (const auto &r : w.rails) if (r.rail && (rc = rail(r.rail, r.millivolts, true))) return rc;
            pin(w.ticks, 1, 0, 2, false);
            pin(w.sda, 1, 3, 0, false);
            pin(w.scl, 1, 3, 0, false);
            if (!feeds(w.source, 0, 1) || !runs(w.clock)) return NoClock;
            b.pause(5000);
            level(w.reset, true);
            b.pause(20000);
            return Fine;
        }
        if (!powered[lens]) return Fine;
        level(w.reset, false);
        b.pause(1000);
        (void)runs(w.clock, false);
        for (unsigned i = 3; i-- > 0;) if (w.rails[i].rail && rail(w.rails[i].rail, 0, false)) rc = NoRail;
        pin(w.ticks, 0, 1, 0, false);
        powered[lens] = false;
        if (!rc) light(lens, false);    // a camera that may still have power keeps its light
        return rc;
    }
    int identify(Lens lens, uint32_t &id)
    {
        const int rc = read(lens, wiring[lens].idAt, id, wiring[lens].idBytes);
        return rc ? rc : id == wiring[lens].id ? int(Fine) : int(NoChip);
    }
};
} // namespace surfacecam

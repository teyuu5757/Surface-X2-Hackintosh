// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Surface 2076, QUP2 SE6 (SAM) and QUP1 SE6 (Bluetooth H4). Static board resources only. No DMA, IRQ routing,
// firmware downloads, USB register writes or changes to power policies.
// Hardware references and the host register model are listed in surface-m6.md.
#pragma once
#include <stdint.h>
#define M61_KERNEL
#include "../acpi/SamAcpi.h"
#include "../acpi/TabletAcpi.h"
#undef M61_KERNEL

namespace sam {

// rc28: the votes shared with other engines are not here but with the platform's
// driver (../ClockVotes.h): the bus takes and drops them.
enum Region { Ahb, Clock, Wrap, Pins, Serial, Regions };
struct Window { uint32_t address, bytes; };
static constexpr Window windows[] = {
    {0x1c5000, 0x1000}, {0x1b4000, 0x1000},
    {0x8c0000, 0x1000}, {0xf158000, 0x4000}, {0x898000, 0x4000}
};
static constexpr Window btWindows[] = {
    {0x1c5000, 0x1000}, {0x1b3000, 0x1000},
    {0xac0000, 0x1000}, {0xf138000, 0x4000}, {0xa98000, 0x4000}
};
enum Stage : unsigned {
    Evidence, Map, Gates, Wrapper, Engine, Busy, Pads, Baud, StartRx, Running
};

struct Survey {
    Stage stage;
    uint32_t wrapper, revision, before, mux, tx, rx, divider, cfg, dfs, rxErrors, txErrors;
};

template<class Bus, bool Bluetooth = false>
struct Uart {
    Bus &bus;
    Survey s{};
    uint32_t rxWord = 0, available = 0;
    uint32_t pads[4]{}, rcg[4]{};
    bool voted = false, changed = false, started = false;
    unsigned padMask = 0;

    explicit Uart(Bus &b) : bus(b) {}

    uint64_t us() { return bus.us(); }
    void wait(uint64_t elapsed) { bus.wait(elapsed); }
    uint32_t get(Region r, unsigned off) { return bus.get(r, off); }
    void set(Region r, unsigned off, uint32_t v) { bus.set(r, off, v); }
    void masked(Region r, unsigned off, uint32_t mask, uint32_t v)
    {
        set(r, off, (get(r, off) & ~mask) | (v & mask));
    }
    bool cleared(Region r, unsigned off, uint32_t bits)
    {
        for (unsigned i = 0; i < 500; ++i) {
            if (!(get(r, off) & bits)) return true;
            bus.delay();
        }
        return false;
    }

    // The votes are those of the selected QUP's AHB gates, its two core clocks,
    // the selected UART and GPLL0.
    bool gates()
    {
        s.stage = Gates;
        if (!bus.take()) return false;
        voted = true;
        constexpr unsigned branches[][4] = {{0x2d4,0x2d8,0x2dc,0x2f0}, {0x17c,0x180,0x184,0x198}};
        for (unsigned off : branches[Bluetooth ? 1 : 0]) {
            // A hardware-gated branch can idle with CLK_OFF asserted.
            uint32_t v = get(Ahb, off);
            if (v == UINT32_MAX || (!(v & 2) && !cleared(Ahb, off, 1u << 31))) return false;
        }
        return cleared(Clock, 0x51c, 1u << 31);
    }

    static constexpr unsigned root = 0x66c;
    bool updateClock()
    {
        masked(Clock, root, 1, 1);
        return cleared(Clock, root, 1);
    }

    bool baud()
    {
        s.stage = Baud;
        s.divider = (get(Clock, 0x52c) & 15) + 1;
        s.dfs = get(Clock, root + 20);
        for (unsigned i = 0; i < 4; ++i) rcg[i] = get(Clock, root + 4 + 4 * i);
        s.cfg = rcg[0];
        if (s.divider > 4 || !cleared(Clock, root, 1) || s.cfg == UINT32_MAX) return false;
        // 4 Mbaud, 16x oversampling. GPLL0 even = 300 MHz, M/N = 16/75
        // multiplied by the read-only divider on the SE6 branch.
        // The second UART instead uses 7.3728 MHz and a further /4 for 115200.
        const unsigned m = (Bluetooth ? 384 : 16) * s.divider, n = Bluetooth ? 15625 : 75;
        if ((s.dfs & 1) || (rcg[0] & 0x10371f) != 0x2601 ||
            (rcg[1] & 65535) != m || (rcg[2] & 65535) != (~(n - m) & 65535) ||
            (rcg[3] & 65535) != (~n & 65535)) {
            changed = true;
            if (s.dfs & 1) {
                masked(Clock, root + 20, 1, 0);
                if (!cleared(Clock, root + 20, 1)) return false;
            }
            return fraction(m, n);
        }
        return true;
    }
    bool fraction(unsigned m, unsigned n)
    {
        masked(Clock, root + 8, 65535, m);
        masked(Clock, root + 12, 65535, ~(n - m));
        masked(Clock, root + 16, 65535, ~n);
        masked(Clock, root + 4, 0x10371f, 0x2601);
        return updateClock() && (get(Clock, root + 4) & 0x10371f) == 0x2601;
    }

    // Bluetooth only, between two frames: 3.2 Mbaud, or back to 115200. As x1e_geni_uart_set_baud() of X1EGeniUart.c: 300 MHz x 64/375 =
    // 51.2 MHz, 16 samples a bit, no further divider. What has come in and was not read yet is lost. FALSE: the engine did not follow.
    bool speed(bool fast)
    {
        if (!Bluetooth || !started || !cleared(Serial, 0x40, 1)) return false;
        for (unsigned order = 4; order >= 2; order /= 2) {          // cancel, then abort
            if (!(get(Serial, 0x40) & 0x1000)) break;
            set(Serial, 0x634, order);
            (void)cleared(Serial, 0x40, 0x1000);
        }
        if (get(Serial, 0x40) & 0x1000) return false;
        for (unsigned i = 0; i < 256 && (get(Serial, 0x804) & 0x1ffffff); ++i) (void)get(Serial, 0x780);
        available = 0;
        changed = true;
        if (!fraction((fast ? 64 : 384) * s.divider, fast ? 375 : 15625)) return false;
        const unsigned divide = fast ? 0x11 : 0x41;
        set(Serial, 0x48, divide); set(Serial, 0x4c, divide);
        set(Serial, 0x7c, 0);
        set(Serial, 0x618, UINT32_MAX); set(Serial, 0x648, UINT32_MAX);
        set(Serial, 0x630, 1u << 27);
        for (unsigned i = 0; i < 500; ++i) {
            if (get(Serial, 0x40) & 0x1000) return true;
            bus.delay();
        }
        return false;
    }
    // While the speed changes: the other side is told to be silent, and is not asked whether it is ready.
    void flow(bool on)
    {
        if (!Bluetooth || !started) return;
        set(Serial, 0x25c, on ? 0 : 2);
        set(Serial, 0x2ac, on ? 0 : 0x80000002);
    }

    // On a rejected probe release only our votes. Never reset another SE.
    void release()
    {
        if (!voted) return;
        if (started) {
            if (!cleared(Serial, 0x40, 1)) return;
            set(Serial, 0x634, 4);
            if (!cleared(Serial, 0x40, 0x1000)) return;
            started = false;
        }
        for (unsigned i = 0; i < 4; ++i)
            if (padMask & (1u << i)) masked(Pins, i * 4096, 0x3ff, pads[i]);
        if (changed) {
            for (unsigned i = 0; i < 4; ++i) set(Clock, root + 4 + 4 * i, rcg[i]);
            updateClock();
            if (s.dfs & 1) masked(Clock, root + 20, 1, 1);
        }
        bus.drop();
        voted = false;
    }

    bool open(unsigned evidence)
    {
        if (Bluetooth ? !M6Has(evidence, M6_RADIO) : !M61_ALLOWED(evidence)) return false;
        s.stage = Map;
        if (!bus.map() || !gates()) return false;
        s.stage = Wrapper;
        s.wrapper = get(Wrap, 4);
        if (s.wrapper < 0x20050000 || s.wrapper == UINT32_MAX) return false;
        s.stage = Engine;
        s.revision = get(Serial, 0x68);
        s.before = get(Serial, 0x40);
        s.tx = (get(Serial, 0xe24) >> 16) & 255;
        s.rx = (get(Serial, 0xe28) >> 16) & 255;
        if (((s.revision >> 8) & 255) != 2 || (get(Serial, 0x64) & 1) ||
            s.tx < 5 || s.tx > 64 || s.rx < 8 || s.rx > 64) return false;
        s.stage = Busy;
        if ((s.before & 0x1001) || (get(Serial, 0x800) & 0xffffff) ||
            (get(Serial, 0x804) & 0x1ffffff)) return false;
        s.stage = Pads;
        const bool flow = Bluetooth || (evidence & M61_RTSCTS) != 0;
        const unsigned first = flow ? 0 : 2;
        for (unsigned i = first; i < 4; ++i) {
            pads[i] = get(Pins, i * 4096);
            unsigned mux = (pads[i] >> 2) & 15;
            s.mux |= mux << (i * 4);
            if (mux > 1 || (pads[i] & 0x1000) || (!mux && (pads[i] & 0x200))) return false;
        }
        if (!baud()) return false;
        s.stage = StartRx;
        for (unsigned i = first; i < 4; ++i) {
            if ((pads[i] & 0x3c) == 4) continue;
            padMask |= 1u << i;
            masked(Pins, i * 4096, 0x3ff, 4);
            if ((get(Pins, i * 4096) & 0x3c) != 4) return false;
        }
        set(Serial, 0xe18, 0); set(Serial, 0xe1c, 0); // polled, no GSI
        set(Serial, 0x614, 0); set(Serial, 0x644, 0);
        set(Serial, 0x618, UINT32_MAX); set(Serial, 0x648, UINT32_MAX);
        set(Serial, 0x258, 0); // FIFO only
        masked(Serial, 0x28, 0x7f, 0x7f);
        set(Serial, 0x24, 0x7f); set(Serial, 0x20, 1);
        set(Serial, 0x7c, 0);
        set(Serial, 0x48, Bluetooth ? 0x41 : 0x11); set(Serial, 0x4c, Bluetooth ? 0x41 : 0x11);
        // Pack four 8-bit characters per FIFO word, least significant first.
        set(Serial, 0x260, 0x4380e); set(Serial, 0x264, 0xc3e0e);
        set(Serial, 0x284, 0x4380e); set(Serial, 0x288, 0xc3e0e);
        set(Serial, 0x254, 0);
        set(Serial, 0x268, 8); set(Serial, 0x28c, 8);
        set(Serial, 0x26c, 0); set(Serial, 0x294, 160);
        set(Serial, 0x2a4, 0); set(Serial, 0x2a8, 0);
        set(Serial, 0x25c, flow ? 0 : 2); set(Serial, 0x280, 0);
        set(Serial, 0x2ac, 0);
        set(Serial, 0x80c, 2); set(Serial, 0x810, 1); set(Serial, 0x814, s.rx - 4);
        set(Serial, 0x630, 1u << 27);
        started = true;
        for (unsigned i = 0; i < 500; ++i) {
            if (get(Serial, 0x40) & 0x1000) { s.stage = Running; return true; }
            bus.delay();
        }
        return false;
    }

    // SIZE is 1 to room(). The bytes are on their way; sent() says when the last one has left, which can take long: the other side holds
    // them up while it is busy.
    unsigned room() const { return s.tx * 4; }
    bool begin(const uint8_t *p, unsigned size)
    {
        if (!started || size > room() || !cleared(Serial, 0x40, 1)) return false;
        set(Serial, 0x618, UINT32_MAX);
        set(Serial, 0x270, size);
        set(Serial, 0x600, 1u << 27);
        for (unsigned n = 0; n < size;) {
            uint32_t word = 0;
            for (unsigned j = 0; j < 4 && n < size; ++j) word |= uint32_t(p[n++]) << (8 * j);
            set(Serial, 0x700, word);
        }
        return true;
    }
    bool sent() { return !(get(Serial, 0x40) & 1); }
    bool sentWell()
    {
        const uint32_t err = get(Serial, 0x610) & 0x3000003e;
        s.txErrors |= err;
        return !err;
    }
    // Gives up what the other side does not take.
    void forget()
    {
        for (unsigned order = 4; order >= 2; order /= 2) {
            if (sent()) return;
            set(Serial, 0x604, order);
            (void)cleared(Serial, 0x40, 1);
        }
    }

    bool send(const uint8_t *p, unsigned size)
    {
        if (!begin(p, size)) return false;
        // 10 wire bits/byte at 115200; a full H4 chunk takes more than 500 us.
        if (Bluetooth && size > 4) {
            unsigned remaining = size * 90;
            while (remaining-- && (get(Serial,0x40) & 1)) bus.delay();
        }
        return cleared(Serial, 0x40, 1) && sentWell();
    }

    // Bluetooth only: whether the engine asks for an interrupt when something has come: a word is there, or the last one of what came. read() clears it.
    void interrupts(bool on)
    {
        if (!Bluetooth || !started) return;
        set(Serial, 0x644, on ? 3u << 26 : 0);
        set(Serial, 0xe1c, on ? 1u << 3 : 0);
    }

    int read(uint8_t &value)
    {
        if (!available) {
            uint32_t irq = get(Serial, 0x640);
            if (irq) set(Serial, 0x648, irq);
            s.rxErrors |= irq & 0x0300060e;
            uint32_t st = get(Serial, 0x804);
            unsigned words = st & 0x1ffffff;
            if (words > s.rx || (irq & 0x0e)) return -1;
            if (!words) return 0;
            available = (words == 1 && (st >> 31)) ? ((st >> 28) & 7) : 0;
            if (available > 4) { available = 0; return -1; }
            if (!available) available = 4;
            rxWord = get(Serial, 0x780);
        }
        value = uint8_t(rxWord);
        rxWord >>= 8;
        --available;
        return 1;
    }
};

} // namespace sam

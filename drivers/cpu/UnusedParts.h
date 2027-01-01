// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Parts of the chip that the firmware has left running and that nothing on this tablet uses: read on the machine, 27.3-0.9.37. Linux switches off at the
// end of its start whatever no driver has asked for (clk_disable_unused, genpd_power_off_unused), and so do we, with these alone:
//
//   the USB controller for several ports and its two fast PHYs      no driver of macOS's has it; both sockets are on the controllers 0 and 1
//   the controller for UFS                                          the disk is an NVMe
//   the clocks of the SD card, of a USB 2 controller and of the way to a third USB-C port, and that port's PHY
//
// The registers are those of the global clock controller in Linux's gcc-glymur.c (names there: gcc_..._clk, gcc_..._gdsc), the order is Linux's: first
// the clocks (bit 0 of each one's own register), then the power domain (its "collapse", bit 0, and the word that it is down, bit 15 of the next register).
// Nobody may read a register of such a part afterwards. After a restart the firmware has them all again.
#pragma once
#include <stdint.h>

namespace surface6 {
// IO: get(offset), set(offset, value), pause(microseconds).
template<class IO> struct UnusedParts {
    static constexpr uint64_t place = 0x00100000;
    static constexpr unsigned bytes = 0xf4000;
    struct Part { unsigned clocks[9], domains[3]; };
    static constexpr Part parts[] = {
        // master, mock_utmi, sleep, pipe 0 and 1, aux, com_aux, both ways to the memory and the registers
        {{0x9a024, 0x9a038, 0x9a034, 0x9a078, 0x9a080, 0x9a070, 0x9a074, 0x9a004, 0x9a000}, {0x9a010, 0x5400c, 0x5402c}},
        // axi, ice_core, phy_aux, unipro_core, ahb, the way to the memory
        {{0x7701c, 0x77080, 0x770c0, 0x77070, 0xba504, 0x77000}, {0x77008}},
        // sdcc2 apps and ahb, the ways of usb2_prim, and the registers' way of usb3_tert
        {{0xb0004, 0xb0014, 0xbc17c, 0xbc178, 0xe1000}, {0xbe024}},
    };
    static constexpr unsigned count = sizeof(parts) / sizeof(*parts);
    IO &io;
    unsigned ran = 0, off = 0, stuck = 0;           // bits of the parts; STUCK: a domain that did not say in time that it is down

    // The word of a domain: 1 << 16 up, 1 << 15 down.
    bool up(unsigned gdscr) const { const uint32_t v = io.get(gdscr + 4); return v != UINT32_MAX && v >> 16 & 1; }
    bool down(unsigned gdscr) const { const uint32_t v = io.get(gdscr + 4); return v != UINT32_MAX && v >> 15 & 1; }
    void clear()
    {
        for (unsigned i = 0; i < count; ++i) {
            bool any = false, bad = false;
            for (const unsigned d : parts[i].domains) any |= d && up(d);
            if (!any) continue;
            ran |= 1u << i;
            for (const unsigned c : parts[i].clocks)
                if (const uint32_t v = c ? io.get(c) : 0; v != UINT32_MAX && v & 1) io.set(c, v & ~1u);
            io.pause(10);
            for (const unsigned d : parts[i].domains) {
                if (!d || !up(d)) continue;
                io.set(d, io.get(d) | 1u);
                unsigned n = 0;
                while (!down(d) && n < 200) { io.pause(10); ++n; }
                bad |= n == 200;
            }
            (bad ? stuck : off) |= 1u << i;
        }
    }
};
} // namespace surface6

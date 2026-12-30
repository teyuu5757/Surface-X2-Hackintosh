// SPDX-License-Identifier: MIT
// The two USB4 host routers behind the Surface's two USB-C ports: where everything of each of them is.
//
// Sources, each number compared in at least two of them where two have it:
//   - this Surface's own ACPI tables: UBF0.PRT0 and PRT1 (register windows, interrupts), IORT (streams), UCSI (two connectors);
//   - Linux's gcc-glymur.c, tcsrcc-glymur.c and glymur.dtsi, and the description of this very model in arewearmyet (eb029a8), as specifications;
//   - Guoguang's native-usb4 for the X1E (eaa3489): the same block with the same registers inside, but every clock, reset and address is elsewhere.
// The chip has a third router (PRT2, 0x15700000). No connector of the Surface leads to it, so it is not here, and nothing may touch it.
//
// Not measured on the Surface yet: any of this. That is what diagnostics/lab/trials/usb4.cpp is for.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace surface_usb4 {

// The two routers have different microcontrollers. All of its places are relative to the router's window.
struct Micro {
    uint32_t ram, ramBytes;                             // its program and data
    uint32_t control;                                   // run; +0xc mailbox, +0x10 shared memory, +0x18 acknowledge, +0x1c interrupt enable
    uint32_t drom;                                      // the router's description of itself, in the RAM
    uint32_t lane0;                                     // the state of the first lane
    bool second;                                        // the newer kind, with a routine of its own before the start
};
static constexpr Micro first = {0x13000, 0xf000, 0x22000, 0xdf20, 0x2050, false};
static constexpr Micro newer = {0x1e000, 0x11000, 0x14000, 0xff20, 0x2058, true};

struct Port {
    const char *name;
    uint64_t router;                                    // 1 MiB; the host interface (NHI) is at +0x3f000
    uint64_t phy, aux, aux2;                            // the PHY that USB 3, DisplayPort and USB4 share, and the blocks beside it
    uint64_t usb;                                       // the USB 3 controller of the same connector
    unsigned irqRings, irqMicro, irqWake, stream;       // as in the ACPI tables (32 more than Linux counts); the SMMU's stream
    // GCC: resets
    uint32_t bcr, misc, usb4PhyBcr, dpPhyBcr, usb3PhyBcr, usb3PhyPhyBcr, tunnelBcr;
    // GCC: switches. The tunnel's is a vote that others have too.
    uint32_t gdscr, usb30Gdscr, phyGdscr, tunnelGdscr, tunnelVote;
    // GCC: roots of clocks (the command register, the setting is at +4)
    uint32_t masterRoot, tmuRoot, sidebandRoot, usb3AuxRoot;
    // GCC: branches
    uint32_t aggre, cfgAhb, master, sideband, tmu, sys, micro, dp0, dp1, usbPipe, pciePipeVote, rx0, rx1, p2rr2p, usb3Aux, usb3ComAux, usb3Pipe;
    // GCC: which source. 0 is the PHY's own clock and 2 the crystal, but for the system clock's, where 0 is the one that always runs.
    uint32_t rx0Mux, rx1Mux, p2rr2pMux, sysMux;
    uint32_t clkref;                                    // TCSR: the PHY's reference clock, 0 where it has the crystal's
    const Micro *mcu;
    uint32_t firmwareBytes;
    uint8_t firmwareSum[32];                            // SHA-256
};

static constexpr unsigned ports = 2;
static constexpr Port port[ports] = {
    {
        "port 0", 0x15600000, 0x00fd5000, 0x00fe6000, 0, 0x0a600000, 102, 153, 599, 0x1440,
        0x2b004, 0x600c0, 0xdb01c, 0xdb010, 0xdb000, 0xdb004, 0xc8000,
        0x2b008, 0x3f01c, 0xdb024, 0xc8004, 1u << 2,
        0x2b02c, 0x2b084, 0x2b0a0, 0x3f090,
        0x2b000, 0xba450, 0x2b01c, 0x2b048, 0x2b09c, 0x2b05c, 0x2b06c, 0x2b070, 0x2b124, 0x2b0bc, 1u << 11, 0x2b0c4, 0x2b0d8, 0x2b0f4, 0x3f080, 0x3f084, 0x3f088,
        0x2b0c0, 0x2b0d4, 0x2b0f0, 0x2b100,
        0, &first, 39152,
        {0x0f, 0x2e, 0xb9, 0x91, 0x49, 0x0c, 0xe2, 0x6b, 0x7d, 0x39, 0x32, 0xf2, 0xaf, 0x44, 0x98, 0x7f,
         0x61, 0xe0, 0x33, 0xf5, 0xb6, 0x89, 0xe5, 0xbf, 0x76, 0x42, 0xf4, 0x57, 0xa1, 0x3c, 0xbb, 0x1d},
    },
    {
        "port 1", 0x15800000, 0x00fde000, 0x00fe6000, 0x088f0000, 0x0a800000, 768, 973, 588, 0x1600,
        0x2d004, 0x600ac, 0x2c01c, 0x2c010, 0x2c000, 0x2c004, 0x2e000,
        0x2d008, 0xe2010, 0x2c024, 0x2e004, 1u << 1,
        0x2d02c, 0x2d090, 0x2d0ac, 0xe2080,
        0x2d000, 0xba454, 0x2d01c, 0x2d048, 0x2d0a8, 0x2d05c, 0x2d06c, 0x2d07c, 0x2d144, 0x2d0e0, 1u << 12, 0x2d0e8, 0x2d0fc, 0x2d118, 0xe2070, 0xe2074, 0xe2078,
        0x2d0e4, 0x2d0f8, 0x2d114, 0x2d124,
        0x44, &newer, 48268,
        {0x2f, 0xc5, 0x9d, 0x3d, 0xba, 0x38, 0x21, 0x35, 0xde, 0xfd, 0x85, 0xdc, 0x30, 0x30, 0x52, 0xc8,
         0x5a, 0xef, 0xb2, 0x20, 0x01, 0xf6, 0x75, 0xf3, 0x3a, 0xde, 0x0b, 0x7f, 0x6a, 0x52, 0x96, 0x3f},
    },
};

// Shared by both ports.
static constexpr uint64_t gccAt = 0x00100000, tcsrAt = 0x01fd5000;
static constexpr uint32_t gccBytes = 0x1f9000, tcsrBytes = 0x21000, routerBytes = 0x100000, phyBytes = 0x8000;
static constexpr uint32_t nhi = 0x3f000, hostCaps = nhi + 0x39640;
static constexpr uint32_t pllVotes = 0x62040, pll7 = 0x7000, pll8 = 0x8000;     // 500 and 710.667 MHz
static constexpr uint32_t busVotes = 0x62008, busBits = 3u << 17;               // the way from the processors to the USB blocks
static constexpr uint32_t pipeVotes = 0x62010, tunnelVotes = 0x6214c;
static constexpr uint32_t route = 0xb004;                                       // TCSR: bit 0, 1 for the port
static constexpr uint16_t preset = 0x4421;                                      // what Windows tells the microcontroller about this board
static constexpr uint8_t receiver = 0x6f;                                       // and the PHY about its receivers (_SB.UBF0.PRTn.RXEQ)

} // namespace surface_usb4

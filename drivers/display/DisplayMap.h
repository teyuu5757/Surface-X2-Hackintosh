// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Where the display hardware of X2 Elite (glymur) has registers at all. Reading
// a hole between the blocks ends in a bus error and a reset: rc26 did, with an
// offset that is right on X1 Elite only. Addresses and sizes are facts from
// Linux's glymur.dtsi and its table of DPU 12.2; no code is taken from there.
//
// Everything the drivers read or write here must lie in one of the ranges. The
// tests hold the drivers to it (tests/display/test_registers.py); add a block
// only from X2's own tables, never from X1E's.
#pragma once
namespace surface6 {
struct DisplayMap {
    struct Range { unsigned at, size; };
    static constexpr unsigned mdss = 0xae00000, dpu = 0xae01000, dispcc = 0xaf00000, dp3 = 0xaf6c000, vbif = 0xaeb0000;
    static constexpr Range ranges[] = {
        {mdss, 0x1000},
        {dpu, 0x494},                                       // top
        {dpu + 0x4000, 0x344}, {dpu + 0x6000, 0x344},       // VIG0, VIG1
        {dpu + 0x24000, 0x344}, {dpu + 0x26000, 0x344},     // DMA0, DMA1
        {dpu + 0x15000, 0x1000},                            // CTL0
        {dpu + 0x44000, 0x400}, {dpu + 0x45000, 0x400},     // LM0, LM1
        {dpu + 0x39000, 0x400},                             // INTF5
        {dpu + 0x54000, 0x1800}, {dpu + 0x56000, 0x1800},   // DSPP0, DSPP1
        // The second picture's (ScreenPipe.h): VIG2 and VIG3 with their scalers, DMA2, CTL1, LM2, LM3, INTF0, INTF4, MERGE_3D_1; and the engine's way to the
        // memory (VBIF)
        {dpu + 0x8000, 0x344}, {dpu + 0x8a00, 0xa0}, {dpu + 0xa000, 0x344}, {dpu + 0xaa00, 0xa0}, {dpu + 0x28000, 0x344}, {dpu + 0x16000, 0x1000},
        {dpu + 0x46000, 0x400}, {dpu + 0x47000, 0x400}, {dpu + 0x34000, 0x400}, {dpu + 0x38000, 0x400}, {dpu + 0x4f000, 0x1c}, {vbif, 0x3000},
        {dispcc, 0x20000},
        // DisplayPort 3. The link is at +0x1000; X1E has it at +0x400.
        {dp3, 0x200}, {dp3 + 0x200, 0x200}, {dp3 + 0x1000, 0xc00},
    };
    // End of the registers that go on without a hole from ADDRESS, 0 if there are none.
    static constexpr unsigned end(unsigned address)
    {
        unsigned at = address;
        for (bool more = true; more;) {
            more = false;
            for (auto &r : ranges) if (at >= r.at && at < r.at + r.size) { at = r.at + r.size; more = true; }
        }
        return at == address ? 0 : at;
    }
    static constexpr bool covers(unsigned address) { return !(address & 3) && end(address) >= address + 4; }
    template<unsigned N> static constexpr bool covers(unsigned base, const unsigned (&offsets)[N])
    {
        for (unsigned o : offsets) if (!covers(base + o)) return false;
        return true;
    }
};
static_assert(DisplayMap::covers(DisplayMap::dp3 + 0x3fc) && !DisplayMap::covers(DisplayMap::dp3 + 0x400) &&
              DisplayMap::covers(DisplayMap::dp3 + 0x1000));
} // namespace surface6

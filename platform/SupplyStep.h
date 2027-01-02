// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-1.1.8. CX, the supply of everything in the chip that has none of its own, one step below "nominal" and back. A vote, as RailVotes.h has them; no regulator is switched.
//
// Who needs how much of it, from Linux's description of the chip (glymur.dtsi: power-domains, required-opps):
//
//   USB 3 controllers 0 and 1       nominal, with their main clock at 200 MHz. Linux takes the wish back when it has switched that clock off, and its source then stands at the crystal's
//                                   19.2 MHz. So it is not enough that both controllers stand: their clocks have to be slow as well (drivers/usb/UsbSupply.h)
//   the SSD's link (PCIe 5)         SVS at 16 GT/s with four lanes, which it has; nominal only at 32 GT/s
//   the Wi-Fi card's link (PCIe 4)  low SVS at every speed
//   the GPU's clocks                low SVS; its own processor votes for what it works with
//   the NPU, the sound's processor, the one for the plugs: they vote for themselves once they run, and the power processor takes the highest. Until the NPU does, our wish for
//                                   it is the highest level (AdspStart.h), which counts here as well. The sound's has supplies of its own, LCX and LMX
//   video, cameras, the display     MXC and MMCX, not this one
//   touch, SAM, Bluetooth, cameras' I2C (the serial engines)
//                                   nothing is said. Linux asks for nothing for them, and with its USB controllers at rest CX is below nominal there while they work
//   USB4's routers, the PHY of an external display
//                                   nothing is said either: counted as nominal. They only run with something in a socket, and then its controller is awake and CX is back
//
// So nothing is known that needs more than SVS then. One step is taken, the one below nominal, and none if that would be below SVS.
#pragma once
#include "PowerVote.h"

namespace surface6 {
struct SupplyStep {
    static constexpr unsigned databaseBytes = 0x20000, enough = 128;        // ENOUGH: RPMH_REGULATOR_LEVEL_SVS
    // NAME: the power processor does not know it. FLAT: there is no step between what is enough and nominal. ANSWER: it did not say in time that it is done.
    enum Why : unsigned { Fine, NoBoard, Name, Flat, Answer };
    QcomRpmhResource cx{};
    unsigned lower = 0, level = RailWishes::rest;       // LEVEL: what was asked for last and answered

    // DATABASE: a copy of the names' table.
    unsigned find(const uint8_t *database)
    {
        uint32_t at = 0;
        lower = 0;
        if (qcom_cmd_db_find(database, databaseBytes, "cx.lvl", &cx) || !cx.address || qcom_rpmh_level_index(&cx, RailWishes::rest, &at)) return Name;
        if (!at || cx.levels[at] < RailWishes::rest || cx.levels[at - 1] < enough || cx.levels[at - 1] >= RailWishes::rest) return Flat;
        lower = cx.levels[at - 1];
        return Fine;
    }
    // Comes back when the supply is there: the power processor's answer is waited for. One that does not answer leaves the wish at nominal, and that has to be asked for again.
    template<class Board> unsigned set(Board &b, bool low)
    {
        if (!lower) return Flat;
        uint32_t address = cx.address, data = 0;
        unsigned to = 0;
        const auto vote = [&](bool down) {
            return surface8::powerVote(b, &address, &data, 1, [&](uint32_t *place) {
                b.rails().least[RailWishes::Cx] = down ? lower : 0;
                to = b.rails().now(RailWishes::Cx);
                (void)qcom_rpmh_level_index(&cx, to, place);
            });
        };
        if (!vote(low)) {
            if (low) (void)vote(false);
            return Answer;
        }
        level = to;
        return Fine;
    }
};
} // namespace surface6

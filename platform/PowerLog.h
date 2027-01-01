// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.1.1. Why the machine was reset the last times, as the power management chip has it. The PMK8850 keeps a record of every
// power-on, power-off and fault in memory of its own, which outlives a reset: a supply that collapsed, a rail that gave too much
// current, heat, a watchdog. Here it is copied to the journal as it is, and diagnostics/power_report.py says what it means.
//
// Read as a specification, nothing copied: Qualcomm's pmic-pon-log.c (the record: two of the chip's memory pages, 0x74 and 0x75 on the
// PMK8550). How a page is read is in PmicRead.h. Nothing is written to the chip.
#pragma once
#include "PmicRead.h"

namespace surface6 {
template<class IO> struct PowerLog : PmicRead<IO, 17> {
    static constexpr unsigned first = 0x70, last = 0x7f;
    // 27.3-0.1.7. The input that had the machine started again after each shutdown, by that record (0x1910): chip 1, block 0x91, which is pin 10
    // where such a chip has its pins (pinctrl-spmi-gpio.c). Its state is read as well, as one more page.
    static constexpr unsigned pin = 0x191, all = last - first + 2;
    explicit PowerLog(IO &bus) : PmicRead<IO, 17>(bus)
    {
        static_assert(all == 17, "a channel for each page");
        for (unsigned i = 0; i < all; ++i) this->pages[i] = uint16_t(i + 1 < all ? first + i : pin);
    }
};
} // namespace surface6

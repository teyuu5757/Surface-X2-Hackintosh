// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// What the firmware says about the chip and the board (item 137 of the shared memory; the serial number is left out).
#include "../Trial.h"
extern "C" int trial(Bench &b, int, char **)
{
    QcomSmemPartition all{};
    uint32_t at = 0, n = 0;
    if (qcom_smem_partition(&b.dsp.smem, QCOM_SMEM_HOST_GLOBAL, QCOM_SMEM_HOST_GLOBAL, &all) || qcom_smem_find(&b.dsp.smem, &all, 137, &at, &n)) return 1;
    auto *w = reinterpret_cast<volatile uint32_t *>(b.dsp.smem.base + at);
    // Linux, socinfo.c: format, id, version, build id [32], raw id, raw version, platform, its version, accessory, subtype, pmic, its revision,
    // foundry, serial number, chips, their place, how many, raw family, raw number.
    printf("format %#x, chip %u, version %u.%u; platform %u, version %#x, subtype %u, foundry %u, family %#x, number %#x\n", w[0], w[1], w[2] >> 16, w[2] & 0xffff,
           w[13], w[14], w[16], w[19], w[24], w[25]);
    return 0;
}

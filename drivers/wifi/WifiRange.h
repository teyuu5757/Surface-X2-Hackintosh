// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// PCI4 on Surface 2076. High ECAM occupies 0x780000000..0x78fffffff.
// Slot numbers are one-based. Do not accept an address from a boot argument.
#pragma once
static inline unsigned M6WifiSlot(unsigned lo, unsigned hi)
{
    if ((lo & 7) != 4 || (lo & 0x1ffff0)) return 0;
    if (!hi && lo >= 0x78000000 && lo < 0x7a000000) return 1 + ((lo-0x78000000)>>21);
    if (hi == 7 && lo >= 0x90000000 && lo < 0xa0000000) return 129 + ((lo-0x90000000)>>21);
    return 0;
}

static inline unsigned M6PoolSize(unsigned word)
{
    unsigned order = (word>>24)&15;
    unsigned base = (word>>16)&255;
    if (order<1 || order>3 || base<0x90 || (base & ((1u<<order)-1)) ||
        base+(1u<<order)>0xff || (word & 0xf0000000)) return 0;
    return 1u<<(order+24);
}

static inline unsigned M6DmaGate(unsigned sidBits, unsigned control, unsigned ack, unsigned policy)
{
    if (sidBits<19 || sidBits>32 || control==0xffffffff || ack!=control) return 1;
    if (control & 1) return 2;
    if (policy & 0x80100000) return 3;
    return 0;
}

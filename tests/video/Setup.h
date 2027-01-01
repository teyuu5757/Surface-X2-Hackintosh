// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// An image like the firmware's, the names of the votes, and a machine as after a reset (start.cpp, engine.cpp).
#pragma once
#include "Machine.h"

static std::vector<uint8_t> image()
{
    std::vector<uint8_t> f(52 + 5 * 32);
    memcpy(&f[0], "\x7f" "ELF\1\1\1", 7);
    Machine::put16(f, 16, 2); Machine::put16(f, 18, 94); Machine::put32(f, 28, 52); Machine::put16(f, 42, 32); Machine::put16(f, 44, 5);
    const uint32_t head = uint32_t(f.size());
    // Type, offset, place, in the file, in memory, flags: headers, the hashes, a program, data with zeros behind, only zeros.
    const uint32_t rows[5][6] = {{0, 0, 0, head, 0, 0x7000000}, {0, 0x40000, 0, 0x300, 0x300, 0x2000000}, {1, 0x1000, 0xf500000, 0x15d268, 0x15d268, 0x8000005},
                                 {1, 0x200000, 0xf660000, 0x3f70, 0x9000, 0x8000006}, {1, 0x204000, 0xf676000, 0, 0xa89000, 0x8000006}};
    f.resize(0x204000);
    for (size_t i = head; i < f.size(); ++i) f[i] = uint8_t(i * 31 + (i >> 9));
    for (unsigned i = 0; i < 5; ++i) {
        const unsigned p = 52 + 32 * i;
        const uint32_t v[8] = {rows[i][0], rows[i][1], rows[i][2], rows[i][2], rows[i][3], rows[i][4], rows[i][5], 4096};
        for (unsigned k = 0; k < 8; ++k) Machine::put32(f, p + 4 * k, v[k]);
    }
    // The hashes lie between the headers and the program, not over it.
    Machine::put32(f, 52 + 32 + 4, head); Machine::put32(f, 52 + 32 + 16, 0x300);
    return f;
}
static void names(Machine &m)
{
    const char *all[] = {"mxc.lvl", "mmcx.lvl", "MM1", "lcx.lvl"};
    Machine::put32(m.names, 4, 0x0c0330db);
    Machine::put16(m.names, 8, 1); Machine::put16(m.names, 10, 0); Machine::put16(m.names, 12, 24 * 4); Machine::put16(m.names, 14, 4);
    for (unsigned i = 0; i < 4; ++i) {
        const unsigned e = 144 + 24 * i;
        strncpy(reinterpret_cast<char *>(&m.names[e]), all[i], 8);
        Machine::put32(m.names, e + 16, 0x30000 + 0x10 * i);
        Machine::put16(m.names, e + 20, 8); Machine::put16(m.names, e + 22, uint16_t(8 * i));
        for (unsigned l = 0; l < 4; ++l) Machine::put16(m.names, 144 + 96 + 8 * i + 2 * l, uint16_t(l ? 128 * (l + 1) : 0));
    }
}
static bool dark(Machine &m) { return !m.powered(0x8034) && !m.powered(0x8068) && !m.locked && !m.runs(Machine::Gcc, 0x3201c) && !m.runs(Machine::Gcc, 0x32030); }
static void fresh(Machine &m)
{
    m.file = image();
    names(m);
    m.cold();
    for (unsigned o : {0x8034u, 0x8068u}) m.reg[Machine::VideoCc][o] = 1;       // as after a reset: off, and nobody asks for them
}

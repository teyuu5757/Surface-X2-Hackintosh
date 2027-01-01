// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The drivers' side of the exact windows (platform/handoff/ExactWindow.h): what it asks the kernel for, and that every window is closed again, whichever way a function ends.
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <map>
#include "../../platform/handoff/ExactWindow.h"

struct Asked { uint64_t pa; uint32_t bytes; bool write, combined; };
static std::map<vm_offset_t, Asked> open;
static vm_offset_t next = 0x10000;
static bool refuse;
extern "C" vm_offset_t ml_exact_window_open(uint64_t pa, uint32_t bytes, bool write, bool combined)
{
    assert(!(pa & 4095) && bytes && !(bytes & 4095) && bytes <= 65536);
    if (refuse) return 0;
    next += 0x20000;
    open[next] = {pa, bytes, write, combined};
    return next;
}
extern "C" void ml_exact_window_close(vm_offset_t va) { assert(open.erase(va) == 1); }
using surface6::ExactWindow;
struct Two { ExactWindow a, b; void close() { a.close(); b.close(); } };
static int look(Two &t, int way)
{
    const surface6::ExactClose<Two> closing(t);
    if (!t.a.open(0x81003000, 4096, false, false)) return 1;
    if (way == 2) return 2;
    if (!t.b.open(0x81007000, 8192, false, true) || way == 3) return 3;
    return 0;
}
int main()
{
    ExactWindow w;
    const auto asks = [&](uint64_t at, unsigned bytes, uint64_t from, uint32_t all) {
        auto *p = w.open(at, bytes, true, false);
        const auto &o = open.at(w.place);
        return uintptr_t(p) == w.place + (at - from) && o.pa == from && o.bytes == all && o.write && !o.combined && open.size() == 1 && ExactWindow::held == 1;
    };
    // One word of a directory, a table of 64 bytes at the end of a piece, one that lies on two pieces, a whole one, the largest.
    assert(asks(0x81003a28, 8, 0x81003000, 4096) && asks(0x81003fc0, 64, 0x81003000, 4096) && asks(0x81003fc0, 128, 0x81003000, 8192) && asks(0x81004000, 4096, 0x81004000, 4096) && asks(0x81010000, 65536, 0x81010000, 65536));
    // Too long, also because of where it begins; nothing; and refused by the kernel: null, and the one from before is closed.
    for (const auto &[at, bytes] : {std::pair<uint64_t, unsigned>{0x81010000, 65537}, {0x81010008, 65536}, {0x81010000, 0}}) { assert(w.open(0x81000000, 8, false, false) && !w.open(at, bytes, false, false) && !w.place && open.empty() && !ExactWindow::held); }
    refuse = true; assert(!w.open(0x81000000, 8, false, false) && !w.place && !ExactWindow::held); refuse = false;
    w.close(); w.close(); assert(open.empty());
    for (int way = 0; way < 4; ++way) { Two t; if (way == 1) refuse = true; assert(look(t, way) == way && open.empty() && !ExactWindow::held && !t.a.place && !t.b.place); refuse = false; }
    puts("windows of the drivers: ok");
}

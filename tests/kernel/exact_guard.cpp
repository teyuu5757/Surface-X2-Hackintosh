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
static unsigned made;                                   // how often the kernel was asked
constexpr uint64_t directoryAt = 0x82000000;            // memory of the firmware's that is really there: four pages with 2048 words
alignas(4096) static uint64_t directory[2048];
extern "C" vm_offset_t ml_exact_window_open(uint64_t pa, uint32_t bytes, bool write, bool combined)
{
    assert(!(pa & 4095) && bytes && !(bytes & 4095) && bytes <= 65536);
    ++made;
    if (refuse) return 0;
    next += 0x20000;
    // A window shows the memory itself, never a copy.
    const bool real = pa >= directoryAt && pa + bytes <= directoryAt + sizeof(directory);
    const vm_offset_t at = real ? reinterpret_cast<vm_offset_t>(directory) + (pa - directoryAt) : next;
    assert(!open.count(at));
    open[at] = {pa, bytes, write, combined};
    return at;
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
    // The same pieces in the same way: the window stays, and shows what has been written there since.
    {
        ExactWindow d;
        const auto word = [&](unsigned i) { auto *p = d.open(directoryAt + i / 512 * 4096, 4096, false, false); assert(p); return p[i % 512]; };
        for (unsigned i = 0; i < 2048; ++i) directory[i] = i * 3 + 1;
        made = 0;
        for (unsigned i = 0; i < 2048; ++i) assert(word(i) == i * 3 + 1);
        assert(made == 4 && open.size() == 1 && ExactWindow::held == 1);
        assert(word(1281 + 512) == (1281 + 512) * 3 + 1 && made == 4);
        // Somebody writes to the page between two looks, and one of the words is looked at again: once through the memory, once through a window of his own, as the disk's driver does.
        directory[1793] = 77;
        assert(word(1793) == 77 && made == 4);
        d.close();
        assert(open.empty() && word(5) == 16 && made == 5);
        {
            ExactWindow own;
            auto *p = d.open(directoryAt + 40, 8, false, false);                    // the same page, and the word in it
            assert(p && made == 5 && *p == 16);
            d.close();
            auto *q = own.open(directoryAt + 40, 8, true, false);
            *q = 99;
            own.close();
            assert(word(5) == 99 && made == 7);
        }
        // Another page, more of it, to be written, past the caches: each time a new window, and the one before is gone.
        made = 0;
        const auto asked = [&](uint64_t at, unsigned bytes, bool write, bool combined) {
            auto *p = d.open(at, bytes, write, combined);
            const auto &o = open.at(d.place);
            return p && open.size() == 1 && o.pa == (at & ~4095ull) && o.write == write && o.combined == combined ? made : 0;
        };
        assert(asked(directoryAt + 4096, 4096, false, false) == 1 && asked(directoryAt + 4096, 4097, false, false) == 2 && asked(directoryAt + 4096, 4096, false, false) == 3);
        assert(asked(directoryAt + 4096, 4096, true, false) == 4 && asked(directoryAt + 4096, 4096, false, true) == 5 && asked(directoryAt + 4096, 64, false, true) == 5);
        // Refused once, and asked for again: the kernel has to say it anew.
        refuse = true; assert(!d.open(directoryAt, 4096, false, false) && open.empty() && made == 6 && !d.open(directoryAt, 4096, false, false) && made == 7); refuse = false;
        assert(asked(directoryAt, 4096, false, false) == 8);
        d.close();
        assert(open.empty() && !ExactWindow::held);
    }
    puts("windows of the drivers: ok");
}

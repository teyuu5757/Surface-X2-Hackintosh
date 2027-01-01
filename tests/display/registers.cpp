// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The panel's driver against memory that ends where the registers of X2 do
// (drivers/display/DisplayMap.h): the first word of a hole is an unmapped page, so an
// offset taken from another chip stops the test, as it stops the machine.
// Test_registers.py sets up the tree with stand-ins for the kernel's headers.
#include <cassert>
#include <tuple>
#include <vector>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
#include "kernel.h"
#include "drivers/display/PanelDriver.h"
#include "drivers/display/DisplayMap.h"
using surface6::DisplayMap;

static unsigned maps, handled;
void *deviceMemory(uint64_t address, unsigned size)
{
    const unsigned end = DisplayMap::end(unsigned(address));
    assert(address < 0xffffffff && end && "a window that starts where no register is");
    const size_t page = size_t(getpagesize()), valid = end - unsigned(address) < size ? end - unsigned(address) : size;
    const size_t room = (valid + page - 1) / page * page;
    auto *p = static_cast<uint8_t *>(mmap(nullptr, room + page, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0));
    assert(p != MAP_FAILED && !mprotect(p + room, page, PROT_NONE));
    ++maps;
    return p + room - valid;
}
// Whether F is stopped by the hardware.
template<class F> static bool stops(F f)
{
    const pid_t child = fork();
    assert(child >= 0);
    if (!child) {
        signal(SIGSEGV, SIG_DFL); signal(SIGBUS, SIG_DFL);
        f();
        _exit(0);
    }
    int status = 0;
    assert(waitpid(child, &status, 0) == child);
    return WIFSIGNALED(status) && (WTERMSIG(status) == SIGBUS || WTERMSIG(status) == SIGSEGV);
}
int main()
{
    // A lit panel whose AUX channel answers every transfer at once.
    auto &oled = surface6::oled;
    assert(oled.cc.open(0xaf08000, 4096) && oled.aux.open(DisplayMap::dp3, 4096, true));
    auto aux = [&](unsigned off) -> volatile uint32_t & { return *reinterpret_cast<volatile uint32_t *>(oled.aux.data + off); };
    *reinterpret_cast<volatile uint32_t *>(oled.cc.data + 0xb0) = 1;
    *reinterpret_cast<volatile uint32_t *>(oled.cc.data + 0xa8) = 1;
    aux(x1e_edp_aux::kAuxCtrl) = 1;
    whileWaiting = [] {
        auto *base = surface6::oled.aux.data;
        if (x1e_edp_aux::rd32(base, x1e_edp_aux::kAuxTransCtrl) & x1e_edp_aux::kAuxTransGo) {
            x1e_edp_aux::wr32(base, x1e_edp_aux::kAhbIntrStatus, x1e_edp_aux::kIntrAuxDone);
            ++handled;
        }
    };
    assert(oled.live() && oled.idle());
    uint8_t raw[16]{};
    assert(oled.read(0, raw, 16) && handled == 1);
    aux(x1e_edp_aux::kAhbIntrStatus) = 0;
    oled.panel.bytes = 2;
    assert(oled.writeLevel(raw, 2) && handled == 2 && maps == 2);
    // The questions about refreshes that vary: five transfers and nothing written to the panel, answers in their places, and none is no answer.
    struct Questions {
        std::vector<unsigned> asked;
        unsigned refuse = ~0u;
        bool read(unsigned off, uint8_t *to, unsigned n)
        {
            asked.push_back(off);
            if (off == refuse) { for (unsigned i = 0; i < n; ++i) to[i] = 0xee; return false; }
            for (unsigned i = 0; i < n; ++i) to[i] = uint8_t(off + i == 0 ? 0x14 : off + i == 7 ? 0x41 : off + i == 0x107 ? 0x90 : off + i == 0x70 ? 4 : off + i == 0x71 ? 0x3b : off + i == 0xb0 ? 1 : 0);
            return true;
        }
    } bus;
    surface6::PanelVary v;
    v.ask(bus);
    assert((bus.asked == std::vector<unsigned>{0, 0x107, 0x70, 0x170, 0xb0}) && v.packed() == 0x8001003b04904114ull && !v.unread);
    for (auto [off, bit, left] : {std::tuple<unsigned, unsigned, uint64_t>{0, 1, 0x8101003b04900000ull}, {0x107, 2, 0x8201003b04004114ull}, {0x70, 4, 0x8401000000904114ull},
                                  {0x170, 8, 0x8801003b04904114ull}, {0xb0, 16, 0x9000003b04904114ull}}) {
        bus.refuse = off;
        v.ask(bus);
        assert(v.unread == bit && v.packed() == left);
    }
    const unsigned before = handled;
    aux(x1e_edp_aux::kAhbIntrStatus) = 0;
    oled.vary.ask(oled);
    assert(oled.vary.unread < 32 && handled > before);
    // 27.3-0.2.1. A panel that does not follow is not told to, and one that does is told in one byte of its own.
    const unsigned quiet = handled;
    oled.vary = {};
    assert(!oled.follows() && !oled.follow(true) && handled == quiet);
    oled.vary.ports = 0x40;
    assert(oled.follows());
    aux(x1e_edp_aux::kAhbIntrStatus) = 0;
    (void)oled.follow(true);
    aux(x1e_edp_aux::kAhbIntrStatus) = 0;
    (void)oled.sink();
    assert(handled > quiet && !oled.talking);
    // The last register of the AUX block is there. What rc26 read is not: that is
    // where X1E has its link.
    assert(!stops([&] { (void)oled.aux.get(0x3fc); }));
    assert(stops([&] { (void)oled.aux.get(0x400); }));
#ifdef WITH_TIMING
    unsigned regs[] = {0}, out[1], caps[5];
    oled.timing(regs, out, 1, caps);
#endif
    printf("PASS panel driver stays on the registers X2 has\n");
}

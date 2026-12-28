// SPDX-License-Identifier: MIT
// The panel's driver against memory that ends where the registers of X2 do
// (drivers/display/DisplayMap.h): the first word of a hole is an unmapped page, so an
// offset taken from another chip stops the test, as it stops the machine.
// Test_registers.py sets up the tree with stand-ins for the kernel's headers.
#include <cassert>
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

// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The existing native-display helpers own the slider and AUX protocol.
// X2 DP3, its clock checks and write/readback policy are local to this board.
#pragma once
#include "Panel.h"
#include "../../platform/Window.h"
#define M61_KERNEL
#include "../../platform/acpi/TabletAcpi.h"
#undef M61_KERNEL
#include "X1EEdpAux.h"
#include "X1EBacklight.h"
extern "C" {
#include <kern/thread.h>
}

namespace surface6 {
// What the panel says about refreshes that vary in length. Only read, once in a start, for the journal: whether it follows a picture that comes
// later than its timing says is the first question before anything of that kind can be tried. Registers of the DisplayPort standard, as Linux's
// drm_dp.h has them.
struct PanelVary {
    uint8_t revision = 0, ports = 0;    // 0x000; 0x007, bit 6: the timing in the stream may be ignored
    uint8_t spread = 0;                 // 0x107, bit 7: it is told to ignore it
    uint8_t psr[2] = {}, psrOn = 0;     // 0x070 and 0x071, 0x170: it can show a picture that stands by itself
    uint8_t replay = 0;                 // 0x0b0: and in the newer way
    uint8_t unread = 0;                 // a bit for each of the five questions that had no answer
    template<class Bus> void ask(Bus &bus)
    {
        *this = {};
        uint8_t first[8]{};
        if (bus.read(0x000, first, sizeof(first))) { revision = first[0]; ports = first[7]; } else unread |= 1;
        if (!bus.read(0x107, &spread, 1)) { spread = 0; unread |= 2; }
        if (!bus.read(0x070, psr, 2)) { psr[0] = psr[1] = 0; unread |= 4; }
        if (!bus.read(0x170, &psrOn, 1)) { psrOn = 0; unread |= 8; }
        if (!bus.read(0x0b0, &replay, 1)) { replay = 0; unread |= 16; }
    }
    uint64_t packed() const
    {
        return uint64_t(revision) | uint64_t(ports) << 8 | uint64_t(spread) << 16 | uint64_t(psr[0]) << 24 | uint64_t(psr[1]) << 32 |
            uint64_t(psrOn) << 40 | uint64_t(replay) << 48 | uint64_t(unread | 0x80) << 56;        // the highest bit: it was asked at all
    }
};
struct PanelDriver {
    Window cc, aux;
    Panel panel;
    PanelVary vary;
    unsigned clocks = 0, intr = 0;
    unsigned talking = 0;       // one message at a time: the backlight's thread, and that of the refresh rate
    X1EBacklight *control = nullptr;
    uint64_t pending = 0;

    static void delay(uint32_t us) { IODelay(us); }
    bool live()
    {
        const unsigned ahb = cc.get(0xb0), dp = cc.get(0xa8);
        clocks = (ahb & 1) | ((dp & 1) << 1) | ((ahb >> 31) << 2) | ((dp >> 31) << 3);
        return clocks == 3;
    }
    bool idle()
    {
        using namespace x1e_edp_aux;
        return live() && (rd32(aux.data, kAuxCtrl) & 3) == 1 &&
               !(rd32(aux.data, kAuxTransCtrl) & kAuxTransGo);
    }
    // A message takes at most some 20 ms, with every retry.
    struct Turn {
        unsigned &talking;
        explicit Turn(unsigned &t) : talking(t) { while (__atomic_exchange_n(&talking, 1u, __ATOMIC_ACQUIRE)) delay(20); }
        ~Turn() { __atomic_store_n(&talking, 0u, __ATOMIC_RELEASE); }
    };
    bool read(unsigned off, uint8_t *data, unsigned bytes)
    {
        Turn turn(talking);
        if (!idle()) return false;
        auto r = x1e_edp_aux::dpcdRead(aux.data, off, data, bytes, delay);
        intr = r.intrStatus;
        return r.rc == 0;
    }
    bool writeLevel(const uint8_t *data, unsigned bytes)
    {
        Turn turn(talking);
        if (!idle() || bytes != panel.bytes || (bytes != 1 && bytes != 2)) return false;
        auto r = x1e_edp_aux::dpcdWrite(aux.data, 0x722, data, bytes, delay);
        intr = r.intrStatus;
        return r.rc == 0;
    }
    // 27.3-0.2.1, PanelStill.h. The panel is told that a refresh may come later than its timing says, or that none will (0x107, bit 7; the other
    // bits stay). Only a panel that says it can (0x007, bit 6). True: it took it.
    bool follows() const { return !(vary.unread & 1) && vary.ports & 0x40; }
    bool follow(bool on)
    {
        uint8_t old = 0, now = 0;
        if (!follows() || !read(0x107, &old, 1)) return false;
        const uint8_t want = uint8_t(on ? old | 0x80 : old & 0x7f);
        if (want != old) {
            Turn turn(talking);
            if (!idle() || x1e_edp_aux::dpcdWrite(aux.data, 0x107, &want, 1, delay).rc) return false;
        }
        return read(0x107, &now, 1) && now == want;
    }
    // 0x202 to 0x205: the lanes, their alignment, and whether the picture is in step. 0: no answer.
    unsigned sink()
    {
        uint8_t b[4]{};
        return read(0x202, b, sizeof(b)) ? b[0] | unsigned(b[1]) << 8 | unsigned(b[2]) << 16 | unsigned(b[3]) << 24 : 0;
    }
    // 27.3-1.1.7, PanelRest.h: whether the panel sleeps, what it has to know of its link before it is trained again, and what it may have
    // forgotten meanwhile (how its light is set, as it was). Nothing else of it is written.
    bool write(unsigned off, const uint8_t *data, unsigned bytes)
    {
        const bool link = off >= 0x100 && off + bytes <= 0x109, one = bytes == 1 && (off == 0x600 || off == 0x10a || off == 0x115 || off == 0x720 || off == 0x721 || off == 0x724);
        Turn turn(talking);
        if (!bytes || !(link || one) || !idle()) return false;
        auto r = x1e_edp_aux::dpcdWrite(aux.data, off, data, bytes, delay);
        intr = r.intrStatus;
        return r.rc == 0;
    }
    bool probe()
    {
        panel.stage = ClockMap;
        if (!cc.open(0xaf08000, 4096)) return false;
        panel.stage = ClockOff;
        if (!live()) return false;
        panel.stage = AuxMap;
        if (!aux.open(0xaf6c000, 4096, true)) return false;
        panel.stage = AuxBusy;
        if (!idle()) return false;
        uint8_t cap[3]{}, cfg[5]{};
        panel.stage = Caps;
        return read(0x700, cap, sizeof(cap)) && read(0x720, cfg, sizeof(cfg)) && panel.accept(cap, cfg);
    }
    void snapshot()
    {
        auto *r = IOService::getResourceService();
        if (!r) return;
        r->setProperty("SurfacePanelFormat", panel.depth | (panel.bytes << 8), 32);
        r->setProperty("SurfacePanelInfo", uint64_t(clocks) | (uint64_t(panel.caps) << 8) |
                       (uint64_t(panel.mode) << 24) | (uint64_t(intr) << 32), 64);
        r->setProperty("SurfacePanelStatus", uint64_t(panel.stage) | (uint64_t(panel.level) << 8) |
                       (uint64_t(panel.maxRaw) << 24) | (uint64_t(panel.writes & 0xffffff) << 40), 64);
    }
    void close() { aux.close(); cc.close(); }
};
static PanelDriver oled;
} // namespace surface6

void x1eEdpEnsureInited(uint16_t *current, uint16_t *maximum)
{
    *current = surface6::oled.panel.level;
    *maximum = surface6::oled.panel.maxRaw;
}

int x1eEdpSetRaw(uint16_t raw, bool)
{
    auto &oled = surface6::oled;
    bool changed = oled.panel.change(oled, raw);
    oled.snapshot();
    return changed ? 0 : -1;
}

// SPDX-License-Identifier: MIT
// The existing native-display helpers own the slider and AUX protocol.
// X2 DP3, its clock checks and write/readback policy are local to this board.
#pragma once
#include "Panel.h"
#include "Window.h"
#define M61_KERNEL
#include "TabletAcpi.h"
#undef M61_KERNEL
#include "../stage1-kc/native-display/X1EEdpAux.h"
#include "../stage1-kc/native-display/X1EBacklight.h"
extern "C" {
#include <kern/thread.h>
}

namespace surface6 {
struct PanelDriver {
    Window cc, aux;
    Panel panel;
    unsigned clocks = 0, intr = 0;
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
    bool read(unsigned off, uint8_t *data, unsigned bytes)
    {
        if (!idle()) return false;
        auto r = x1e_edp_aux::dpcdRead(aux.data, off, data, bytes, delay);
        intr = r.intrStatus;
        return r.rc == 0;
    }
    bool writeLevel(const uint8_t *data, unsigned bytes)
    {
        if (!idle() || bytes != panel.bytes || (bytes != 1 && bytes != 2)) return false;
        auto r = x1e_edp_aux::dpcdWrite(aux.data, 0x722, data, bytes, delay);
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
